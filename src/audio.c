/* MRE playback adapter: native media player, no PCM bitstream dependency.
 *
 * The Nokia 3310 2G firmware used for testing does not expose the
 * vm_bitstream_audio_open_pcm path (it returns failure code 1).  The working
 * ABookPlayer VXP uses vm_audio_play_file_ex()/vm_audio_play_bytes() with
 * ordinary MP3/AAC files instead.  Demo clips are therefore embedded as
 * 44.1 kHz MP3 and played through the native memory player; downloaded
 * JioSaavn files are played through the native file player.
 */
#include <string.h>

#include "vmsys.h"
#include "vmio.h"
#include "vmchset.h"
#include "vmmm.h"

#include "app.h"

#define AUDIO_RAM_MAX (2u * 1024u * 1024u)

static const VMUINT s_devices[] = {
    VM_DEVICE_SPEAKER2,      /* Earphone / carkit (default for file playback) */
    VM_DEVICE_LOUDSPEAKER    /* Loudspeaker fallback */
};

static int s_playing;
static int s_paused;
static int s_duration_ms;
static int s_time_ms;
static char s_path[40];
static void *s_ram_audio;
static VMUINT s_ram_audio_len;
static int s_demo_index = -1;
static int s_last_error;
static int s_last_rc;
static int s_end_flag;
static void *s_chunk_audio;
static int s_chunk_mode;
static int s_chunk_base_ms;
static int s_chunk_len_ms;

static int to_ucs2(const char *ascii, VMINT16 *out, int bytes)
{
    return vm_ascii_to_ucs2((VMWSTR)out, bytes, (VMSTR)ascii);
}

static void audio_free_ram(void)
{
    if (s_ram_audio) {
        vm_free(s_ram_audio);
        s_ram_audio = 0;
        s_ram_audio_len = 0;
    }
}

static void audio_free_chunk(void)
{
    if (s_chunk_audio) {
        vm_free(s_chunk_audio);
        s_chunk_audio = 0;
    }
}

static void audio_result(VMINT result)
{
    if (result == VM_AUDIO_RESULT_END_OF_FILE) {
        if (s_chunk_mode)
            s_time_ms = s_chunk_base_ms + s_chunk_len_ms;
        else
            s_time_ms = 0;
        s_playing = 0;
        s_paused = 0;
        audio_free_ram();
        audio_free_chunk();
        s_end_flag = 1;
    } else if (result == VM_AUDIO_RESULT_STOP ||
               result == VM_AUDIO_RESULT_DEMO_END) {
        s_playing = 0;
        s_paused = 0;
        s_time_ms = 0;
        audio_free_ram();
        audio_free_chunk();
    } else if (result == VM_AUDIO_RESULT_PAUSE ||
               result == VM_AUDIO_RESULT_INTERRUPT) {
        s_paused = 1;
    } else if (result == VM_AUDIO_RESULT_RESUME ||
               result == VM_AUDIO_RESULT_INTERRUPT_RESUME) {
        s_paused = 0;
        s_playing = 1;
    }
}

void audio_init(void)
{
    s_playing = 0;
    s_paused = 0;
    s_duration_ms = 0;
    s_time_ms = 0;
    s_path[0] = 0;
    s_ram_audio = 0;
    s_ram_audio_len = 0;
    s_demo_index = -1;
    s_last_error = 0;
    s_last_rc = 0;
    s_end_flag = 0;
    s_chunk_audio = 0;
    s_chunk_mode = 0;
    s_chunk_base_ms = 0;
    s_chunk_len_ms = 0;
}

int audio_take_ended(void)
{
    int f = s_end_flag;
    s_end_flag = 0;
    return f;
}

int audio_last_error(void)
{
    return s_last_error;
}

int audio_last_rc(void)
{
    return s_last_rc;
}

void audio_cleanup(void)
{
    if (s_playing)
        vm_audio_stop(audio_result);
    audio_free_ram();
    audio_free_chunk();
    s_chunk_mode = 0;
    s_playing = 0;
    s_paused = 0;
}

void audio_delete_temp_files(void)
{
    static const char *demo_roots[] = { "E:\\SPOTD0.mp3", "C:\\SPOTD0.mp3" };
    static const char *other_roots[] = {
        "E:\\SPOTTMP.aac", "C:\\SPOTTMP.aac",
        "E:\\SPOTTMP.3gp", "C:\\SPOTTMP.3gp"
    };
    int r, i;

    for (r = 0; r < 2; r++) {
        for (i = 0; i < 10; i++) {
            char ascii[32];
            VMINT16 wpath[64];

            strcpy(ascii, demo_roots[r]);
            ascii[8] = (char)('0' + i);
            if (to_ucs2(ascii, wpath, (int)sizeof(wpath)) == 0)
                vm_file_delete((VMWSTR)wpath);
        }
    }
    for (i = 0; i < (int)(sizeof(other_roots) / sizeof(other_roots[0])); i++) {
        VMINT16 wpath[64];
        if (to_ucs2(other_roots[i], wpath, (int)sizeof(wpath)) == 0)
            vm_file_delete((VMWSTR)wpath);
    }
}

/* Write an embedded demo clip to a temporary MP3.  This is only a fallback
 * for phones whose vm_audio_play_bytes() implementation rejects memory
 * buffers; the primary demo path never touches the filesystem. */
int audio_write_demo(int index, char *path, int path_size)
{
    static const char *roots[] = { "E:\\SPOTD0.mp3", "C:\\SPOTD0.mp3" };
    const unsigned char *data = 0;
    unsigned int len = 0;
    int r;

    if (index < 0 || index > 9)
        return 0;
    if (!demo_mp3_data(index, &data, &len) || !data || !len)
        return 0;

    for (r = 0; r < 2; r++) {
        char ascii[32];
        VMINT16 wpath[64];
        VMFILE h;
        unsigned int off = 0;
        int ok = 1;

        strcpy(ascii, roots[r]);
        ascii[8] = (char)('0' + index);
        if (to_ucs2(ascii, wpath, (int)sizeof(wpath)) != 0)
            continue;

        h = vm_file_open((VMWSTR)wpath, MODE_CREATE_ALWAYS_WRITE, 1);
        if (h < 0)
            continue;
        while (off < len) {
            VMUINT chunk = len - off;
            VMUINT written = 0;

            if (chunk > 4096)
                chunk = 4096;
            if (vm_file_write(h, (void *)(data + off), chunk, &written) <= 0 ||
                written != chunk) {
                ok = 0;
                break;
            }
            off += chunk;
        }
        vm_file_commit(h);
        vm_file_close(h);
        if (ok && off == len) {
            strncpy(path, ascii, (size_t)path_size - 1);
            path[path_size - 1] = 0;
            return 1;
        }
        {
            VMINT16 bad[64];
            if (to_ucs2(ascii, bad, (int)sizeof(bad)) == 0)
                vm_file_delete((VMWSTR)bad);
        }
    }
    return 0;
}

static int audio_load_ram(const char *path, unsigned int max_size)
{
    VMINT16 wpath[96];
    VMFILE h;
    VMUINT size = 0;
    VMUINT nread = 0;

    if (!path || !path[0])
        return 0;
    if (to_ucs2(path, wpath, (int)sizeof(wpath)) != 0)
        return 0;

    h = vm_file_open((VMWSTR)wpath, MODE_READ, 1);
    if (h < 0)
        return 0;
    if (vm_file_getfilesize(h, &size) != 0 || size == 0 || size > max_size) {
        vm_file_close(h);
        return 0;
    }

    audio_free_ram();
    s_ram_audio = vm_malloc((int)size);
    if (!s_ram_audio) {
        vm_file_close(h);
        return 0;
    }
    if (vm_file_read(h, s_ram_audio, size, &nread) <= 0 || nread != size) {
        vm_file_close(h);
        audio_free_ram();
        return 0;
    }
    vm_file_close(h);
    s_ram_audio_len = size;
    return 1;
}

/* Try all speaker paths and both the blocking and non-blocking memory
 * players.  ABookPlayer uses this same sequence on the target phone. */
static int audio_play_memory(VMUINT8 fmt)
{
    VMINT rc = VM_AUDIO_FAILED;
    unsigned int i;

    if (!s_ram_audio || !s_ram_audio_len)
        return 0;
    audio_free_chunk();
    s_chunk_mode = 0;

    for (i = 0; i < sizeof(s_devices) / sizeof(s_devices[0]); i++) {
        rc = vm_audio_play_bytes(s_ram_audio, s_ram_audio_len, fmt, 0,
                                 s_devices[i], audio_result);
        if (rc == VM_AUDIO_SUCCEED)
            break;
    }
    if (rc != VM_AUDIO_SUCCEED) {
        for (i = 0; i < sizeof(s_devices) / sizeof(s_devices[0]); i++) {
            rc = vm_audio_play_bytes_no_block(s_ram_audio, s_ram_audio_len,
                                              fmt, s_devices[i],
                                              audio_result);
            if (rc == VM_AUDIO_SUCCEED)
                break;
        }
    }

    s_last_rc = (int)rc;
    if (rc != VM_AUDIO_SUCCEED)
        return 0;
    s_playing = 1;
    s_paused = 0;
    s_time_ms = 0;
    return 1;
}

static int audio_play_ram(const char *path, int format)
{
    VMUINT8 fmt;

    if (!audio_load_ram(path, AUDIO_RAM_MAX))
        return 0;

    if (format == 1)
        fmt = VM_FORMAT_WAV;
    else if (format == 2 || format == 3)
        fmt = VM_FORMAT_AAC;
    else
        fmt = VM_FORMAT_MP3;

    if (!audio_play_memory(fmt)) {
        audio_free_ram();
        return 0;
    }
    return 1;
}

static unsigned int audio_drive_free(char drive)
{
    VMINT16 wdrv[4];
    char ascii[2];

    ascii[0] = drive;
    ascii[1] = 0;
    if (to_ucs2(ascii, wdrv, (int)sizeof(wdrv)) != 0)
        return 0;
    return (unsigned int)vm_get_disk_free_space((VMWSTR)wdrv);
}

static int audio_temp_aac_path(const char *src, char *out, int out_size)
{
    unsigned int free_e;
    unsigned int free_c;
    int use_c;

    if (!out || out_size < 16)
        return 0;

    /* The ADTS copy is almost as large as the downloaded MP4.  Put it on
     * whichever drive has more free space, otherwise a nearly-full card can
     * download the song successfully and then fail during extraction. */
    free_e = audio_drive_free('E');
    free_c = audio_drive_free('C');
    if (free_c > free_e)
        use_c = 1;
    else if (free_e > free_c)
        use_c = 0;
    else
        use_c = src && (src[0] == 'C' || src[0] == 'c');

    strncpy(out, use_c ? "C:\\SPOTTMP.aac" : "E:\\SPOTTMP.aac",
            (size_t)out_size - 1);
    out[out_size - 1] = 0;
    return 1;
}

/* JioSaavn serves AAC in an MP4 container.  The phone accepts the .3GP
 * extension, but some media players inspect the ftyp major brand and reject
 * "isom"/"mp41".  Rewriting the same-size ftyp box to 3gp4 keeps all sample
 * offsets intact and makes the file a real 3GPP file. */
static void audio_patch_3gp(const char *path)
{
    VMINT16 wpath[96];
    unsigned char hdr[32];
    VMUINT nread = 0;
    VMUINT written = 0;
    unsigned int box;
    VMFILE f;

    if (!path || !path[0])
        return;
    if (to_ucs2(path, wpath, (int)sizeof(wpath)) != 0)
        return;
    f = vm_file_open((VMWSTR)wpath, MODE_WRITE, 1);
    if (f < 0)
        return;
    if (vm_file_read(f, hdr, sizeof(hdr), &nread) <= 0 || nread < 28) {
        vm_file_close(f);
        return;
    }
    if (!(hdr[4] == 'f' && hdr[5] == 't' && hdr[6] == 'y' && hdr[7] == 'p')) {
        vm_file_close(f);
        return;
    }
    box = ((unsigned int)hdr[0] << 24) | ((unsigned int)hdr[1] << 16) |
          ((unsigned int)hdr[2] << 8) | (unsigned int)hdr[3];
    if (box < 28 || box > sizeof(hdr)) {
        vm_file_close(f);
        return;
    }
    if (hdr[8] == '3' && hdr[9] == 'g' && hdr[10] == 'p') {
        vm_file_close(f);
        return;
    }
    hdr[8] = '3'; hdr[9] = 'g'; hdr[10] = 'p'; hdr[11] = '4';
    hdr[12] = hdr[13] = hdr[14] = hdr[15] = 0;
    hdr[16] = '3'; hdr[17] = 'g'; hdr[18] = 'p'; hdr[19] = '4';
    if (box >= 24) {
        hdr[20] = '3'; hdr[21] = 'g'; hdr[22] = 'p'; hdr[23] = '5';
    }
    if (box >= 28) {
        hdr[24] = 'i'; hdr[25] = 's'; hdr[26] = 'o'; hdr[27] = 'm';
    }
    if (vm_file_seek(f, 0, BASE_BEGIN) != 0) {
        vm_file_close(f);
        return;
    }
    if (vm_file_write(f, hdr, box, &written) <= 0 || written != box) {
        vm_file_close(f);
        return;
    }
    vm_file_commit(f);
    vm_file_close(f);
}

int audio_play_file(const char *path, int format)
{
    VMINT16 wpath[96];
    VMINT rc = VM_AUDIO_FAILED;
    unsigned int i;

    s_last_error = 0;
    s_last_rc = 0;
    s_end_flag = 0;
    s_chunk_mode = 0;
    audio_free_chunk();
    if (!path || !path[0])
        return 0;
    if (format == 2)
        audio_patch_3gp(path);
    if (to_ucs2(path, wpath, (int)sizeof(wpath)) != 0) {
        s_last_error = 2;
        return 0;
    }

    {
        VMINT file_ms = vm_audio_duration((VMWSTR)wpath);
        if (file_ms > 0)
            s_duration_ms = (int)file_ms;
    }

    if (s_playing)
        vm_audio_stop(audio_result);
    audio_free_ram();

    for (i = 0; i < sizeof(s_devices) / sizeof(s_devices[0]); i++) {
        rc = vm_audio_play_file_ex((VMWSTR)wpath, 0, s_devices[i],
                                   audio_result);
        if (rc == VM_AUDIO_SUCCEED)
            break;
    }
    if (rc != VM_AUDIO_SUCCEED)
        rc = vm_audio_play_file((VMWSTR)wpath, audio_result);

    /* If the media layer rejects the MP4/3GP container, extract the raw
     * AAC-LC frames into an ADTS .aac file and let the native AAC decoder
     * play that.  JioSaavn's 96 kbps stream is AAC-LC 44.1 kHz stereo. */
    if (rc != VM_AUDIO_SUCCEED && format == 2) {
        char aac_path[40];
        VMINT first_rc = rc;

        if (audio_temp_aac_path(path, aac_path, (int)sizeof(aac_path)) &&
            mp4_extract_aac(path, aac_path)) {
            if (audio_play_file(aac_path, 3))
                return 1;
            /* Keep the AAC player's E50/R code if it set one. */
            if (!s_last_error)
                s_last_error = 50;
            return 0;
        }
        s_last_error = 63;
        s_last_rc = (int)first_rc;
        return 0;
    }

    /* Some S30+ builds refuse AAC-in-3GP by path but accept the same bytes
     * through the memory player.  Keep this as a final fallback. */
    if (rc != VM_AUDIO_SUCCEED && audio_play_ram(path, format))
        rc = VM_AUDIO_SUCCEED;

    if (rc != VM_AUDIO_SUCCEED) {
        s_last_error = 50;
        s_last_rc = (int)rc;
        return 0;
    }

    strncpy(s_path, path, sizeof(s_path) - 1);
    s_path[sizeof(s_path) - 1] = 0;
    s_playing = 1;
    s_paused = 0;
    s_time_ms = 0;
    return 1;
}

/* Write one extracted ADTS AAC chunk to a temporary file.  Used only when
 * the firmware's memory AAC player rejects the buffer. */
static int audio_write_temp_aac(const unsigned char *data, unsigned int len,
                                char *path, int path_size)
{
    VMINT16 wpath[128];
    VMFILE f;
    unsigned int off = 0;

    if (!data || len == 0 || !path || path_size < 16)
        return 0;
    if (!audio_temp_aac_path("E:\\SPOTTMP.3gp", path, path_size))
        return 0;
    if (to_ucs2(path, wpath, (int)sizeof(wpath)) != 0)
        return 0;
    f = vm_file_open((VMWSTR)wpath, MODE_CREATE_ALWAYS_WRITE, 1);
    if (f < 0)
        return 0;
    while (off < len) {
        VMUINT chunk = len - off;
        VMUINT written = 0;

        if (chunk > 4096)
            chunk = 4096;
        if (vm_file_write(f, (void *)(data + off), chunk, &written) <= 0 ||
            written != chunk) {
            vm_file_close(f);
            vm_file_delete((VMWSTR)wpath);
            return 0;
        }
        off += chunk;
    }
    vm_file_commit(f);
    vm_file_close(f);
    return 1;
}

/* Play an extracted ADTS AAC chunk through the native memory AAC player.
 * If that API rejects it, fall back to the native AAC file player.
 * Ownership of `data` always transfers to this function (freed on failure
 * or when the chunk finishes/stops). */
int audio_play_aac_chunk(void *data, unsigned int len, int base_ms,
                         int dur_ms)
{
    VMINT rc = VM_AUDIO_FAILED;
    unsigned int i;

    if (!data || len < 7) {
        if (data)
            vm_free(data);
        return 0;
    }
    if (s_playing)
        vm_audio_stop(audio_result);
    audio_free_ram();
    audio_free_chunk();
    s_chunk_mode = 0;
    s_end_flag = 0;
    s_last_error = 0;
    s_last_rc = 0;
    s_paused = 0;

    for (i = 0; i < sizeof(s_devices) / sizeof(s_devices[0]); i++) {
        rc = vm_audio_play_bytes(data, len, VM_FORMAT_AAC, 0, s_devices[i],
                                 audio_result);
        if (rc == VM_AUDIO_SUCCEED)
            break;
    }
    if (rc != VM_AUDIO_SUCCEED) {
        for (i = 0; i < sizeof(s_devices) / sizeof(s_devices[0]); i++) {
            rc = vm_audio_play_bytes_no_block(data, len, VM_FORMAT_AAC,
                                              s_devices[i], audio_result);
            if (rc == VM_AUDIO_SUCCEED)
                break;
        }
    }
    if (rc == VM_AUDIO_SUCCEED) {
        s_chunk_audio = data;
        s_chunk_mode = 1;
        s_chunk_base_ms = base_ms;
        s_chunk_len_ms = dur_ms;
        s_time_ms = base_ms;
        s_playing = 1;
        s_paused = 0;
        s_path[0] = 0;
        return 1;
    }

    /* The memory AAC path was rejected.  Save the same ADTS bytes and let
     * the native file player try them. */
    {
        char path[40];
        int saved_dur = s_duration_ms;
        int wrote = audio_write_temp_aac((const unsigned char *)data, len,
                                         path, (int)sizeof(path));
        vm_free(data);
        if (wrote && audio_play_file(path, 3)) {
            s_duration_ms = saved_dur;
            s_chunk_mode = 1;
            s_chunk_base_ms = base_ms;
            s_chunk_len_ms = dur_ms;
            s_time_ms = base_ms;
            return 1;
        }
    }
    s_last_error = 71;
    s_last_rc = (int)rc;
    return 0;
}

/* Play an embedded demo through the native MP3 memory player.  This avoids
 * both the unavailable PCM bitstream API and any file-write permission. */
static int audio_play_demo_mp3(int index)
{
    const unsigned char *mp3 = 0;
    unsigned int len = 0;

    if (!demo_mp3_data(index, &mp3, &len) || !mp3 || !len) {
        s_last_error = 10;
        return 0;
    }

    audio_free_ram();
    s_ram_audio = vm_malloc((int)len);
    if (!s_ram_audio) {
        s_last_error = 62;
        return 0;
    }
    memcpy(s_ram_audio, mp3, len);
    s_ram_audio_len = len;

    if (!audio_play_memory(VM_FORMAT_MP3)) {
        audio_free_ram();
        s_last_error = 61;
        return 0;
    }
    s_demo_index = index;
    s_path[0] = 0;
    s_duration_ms = 2000;
    return 1;
}

int audio_play_track(const Track *t)
{
    char path[40];

    if (!t)
        return 0;
    s_last_error = 0;
    s_last_rc = 0;
    if (t->demo) {
        s_duration_ms = t->duration * 1000;
        if (audio_play_demo_mp3(t->audio))
            return 1;
        if (!audio_write_demo(t->audio, path, (int)sizeof(path))) {
            if (!s_last_error)
                s_last_error = 60;
            return 0;
        }
        s_demo_index = t->audio;
        if (audio_play_file(path, 0))
            return 1;
        return 0;
    }
    s_duration_ms = t->duration * 1000;
    return 0; /* server tracks are downloaded first, then played by app */
}

int audio_toggle_pause(void)
{
    if (!s_playing)
        return 0;
    if (s_paused) {
        if (vm_audio_resume(audio_result) == VM_AUDIO_FAILED)
            return 0;
        s_paused = 0;
        s_playing = 1;
    } else {
        VMINT t = vm_audio_get_time();
        if (t >= 0)
            s_time_ms = s_chunk_mode ? s_chunk_base_ms + (int)t : (int)t;
        if (vm_audio_pause(audio_result) == VM_AUDIO_FAILED)
            return 0;
        s_paused = 1;
    }
    return 1;
}

void audio_stop(void)
{
    if (s_playing)
        vm_audio_stop(audio_result);
    audio_free_ram();
    audio_free_chunk();
    s_chunk_mode = 0;
    s_playing = 0;
    s_paused = 0;
    s_time_ms = 0;
    s_end_flag = 0;
}

int audio_is_playing(void) { return s_playing; }
int audio_is_paused(void) { return s_paused; }

int audio_time_ms(void)
{
    VMINT t;

    if (!s_playing)
        return s_time_ms;
    if (s_paused)
        return s_time_ms;
    t = vm_audio_get_time();
    if (t >= 0)
        s_time_ms = s_chunk_mode ? s_chunk_base_ms + (int)t : (int)t;
    return s_time_ms;
}

int audio_duration_ms(void)
{
    return s_duration_ms;
}

void audio_set_duration_ms(int ms)
{
    s_duration_ms = ms;
}

const char *audio_last_path(void)
{
    return s_path;
}
