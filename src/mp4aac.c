/* Minimal MP4 -> ADTS AAC extractor for JioSaavn downloads.
 *
 * JioSaavn serves raw AAC-LC frames inside an MP4 container.  Some S30+
 * firmware accepts the .3GP/MP4 file through the native media player, but
 * others only expose the AAC decoder for ADTS .aac files.  This module
 * reads the sample tables from moov and rewrites the audio samples with
 * 7-byte ADTS headers, without decoding or re-encoding anything.
 *
 * v22 also supports incremental extraction: while the download is still
 * growing, complete AAC frames are emitted as soon as their bytes are in
 * the file.  The app plays those chunks through the native AAC memory
 * player, so it does not have to wait for a valid/complete MP4 container.
 */
#include <string.h>

#include "vmsys.h"
#include "vmio.h"
#include "vmchset.h"

#include "app.h"

#ifdef MP4_DEBUG
#include <stdio.h>
#define DBG(...) fprintf(stderr, __VA_ARGS__)
#else
#define DBG(...) do { } while (0)
#endif

#define MP4_MAX_STSC 4096
#define MP4_MAX_SAMPLES 200000
#define ADTS_MAX_FRAME 8191

typedef struct {
    unsigned int start;
    unsigned int payload;
    unsigned int end;
    char type[5];
} Mp4Box;

typedef struct {
    unsigned int first_chunk;
    unsigned int samples_per_chunk;
} Mp4Stsc;

typedef struct {
    VMFILE f;
    unsigned int size;
    int (*read_at)(unsigned int off, void *buf, unsigned int len);
} Mp4Reader;

typedef struct {
    VMFILE f;
    unsigned char buf[4096];
    int len;
    int ok;
} AacOut;

static int to_ucs2(const char *ascii, VMINT16 *out, int bytes)
{
    return vm_ascii_to_ucs2((VMWSTR)out, bytes, (VMSTR)ascii);
}

static unsigned int be32(const unsigned char *p)
{
    return ((unsigned int)p[0] << 24) | ((unsigned int)p[1] << 16) |
           ((unsigned int)p[2] << 8) | (unsigned int)p[3];
}

static int reader_read(Mp4Reader *r, unsigned int pos, void *buf,
                       unsigned int len)
{
    VMUINT nread = 0;

    if (!r || len == 0)
        return 1;
    if (pos > r->size || len > r->size - pos)
        return 0;
    if (r->read_at)
        return r->read_at(pos, buf, len);
    if (r->f < 0)
        return 0;
    if (vm_file_seek(r->f, (VMINT)pos, BASE_BEGIN) != 0)
        return 0;
    if (vm_file_read(r->f, buf, len, &nread) <= 0 || nread != len)
        return 0;
    return 1;
}

static int read_box(Mp4Reader *r, unsigned int pos, unsigned int limit,
                    Mp4Box *b)
{
    unsigned char h[16];
    unsigned int size;
    int hdr = 8;

    if (!b || pos + 8 > limit)
        return 0;
    if (!reader_read(r, pos, h, 8))
        return 0;
    size = be32(h);
    memcpy(b->type, h + 4, 4);
    b->type[4] = 0;

    if (size == 1) {
        unsigned char x[8];
        if (pos + 16 > limit)
            return 0;
        if (!reader_read(r, pos + 8, x, 8))
            return 0;
        if (be32(x) != 0)
            return 0;
        size = be32(x + 4);
        hdr = 16;
    } else if (size == 0) {
        size = limit - pos;
    }
    if (size < (unsigned int)hdr || size > limit - pos)
        return 0;
    b->start = pos;
    b->payload = pos + hdr;
    b->end = pos + size;
    return 1;
}

static int find_child(Mp4Reader *r, const Mp4Box *parent, const char *type,
                      Mp4Box *out)
{
    unsigned int pos = parent->payload;

    while (pos + 8 <= parent->end) {
        Mp4Box b;
        if (!read_box(r, pos, parent->end, &b))
            return 0;
        if (!strcmp(b.type, type)) {
            *out = b;
            return 1;
        }
        if (b.end <= pos)
            return 0;
        pos = b.end;
    }
    return 0;
}

static int find_path(Mp4Reader *r, const Mp4Box *start,
                     const char *const *types, int count, Mp4Box *out)
{
    Mp4Box cur = *start;
    int i;

    for (i = 0; i < count; i++) {
        if (!find_child(r, &cur, types[i], &cur))
            return 0;
    }
    *out = cur;
    return 1;
}

static int find_audio_stbl(Mp4Reader *r, unsigned int file_size, Mp4Box *stbl)
{
    static const char *const hdlr_path[] = { "mdia", "hdlr" };
    static const char *const stbl_path[] = { "mdia", "minf", "stbl" };
    Mp4Box root;
    Mp4Box moov;
    unsigned int pos;

    root.start = 0;
    root.payload = 0;
    root.end = file_size;
    root.type[0] = 0;
    if (!find_child(r, &root, "moov", &moov)) {
        DBG("no moov\n");
        return 0;
    }
    DBG("moov %u..%u\n", moov.payload, moov.end);

    pos = moov.payload;
    while (pos + 8 <= moov.end) {
        Mp4Box trak;
        if (!read_box(r, pos, moov.end, &trak)) {
            DBG("trak box fail at %u\n", pos);
            return 0;
        }
        DBG("trak box %s %u..%u\n", trak.type, trak.start, trak.end);
        if (!strcmp(trak.type, "trak")) {
            Mp4Box hdlr;
            if (find_path(r, &trak, hdlr_path, 2, &hdlr)) {
                unsigned char h[12];
                DBG("hdlr %u..%u\n", hdlr.payload, hdlr.end);
                if (hdlr.payload + 12 <= hdlr.end &&
                    reader_read(r, hdlr.payload, h, 12) &&
                    !memcmp(h + 8, "soun", 4)) {
                    if (find_path(r, &trak, stbl_path, 3, stbl)) {
                        DBG("stbl %u..%u\n", stbl->payload, stbl->end);
                        return 1;
                    }
                    DBG("no stbl path\n");
                }
            }
        }
        if (trak.end <= pos)
            return 0;
        pos = trak.end;
    }
    return 0;
}

/* Find a DecoderSpecificInfo descriptor (tag 0x05) in an esds payload.
 * The ASC is validated against AAC-LC profiles before accepting it. */
static int find_asc(Mp4Reader *r, const Mp4Box *esds, unsigned char *asc,
                    int *asc_len)
{
    unsigned char buf[256];
    unsigned int size = esds->end - esds->payload;
    int n;
    int i;

    if (size < 6)
        return 0;
    if (size > sizeof(buf))
        size = sizeof(buf);
    DBG("esds size %u\n", size);
    if (!reader_read(r, esds->payload, buf, size))
        return 0;
    n = (int)size;

    for (i = 0; i + 3 < n; i++) {
        int j;
        int l = 0;
        int k = 0;
        int aot;
        int sfi;
        int ch;

        if (buf[i] != 0x05)
            continue;
        j = i + 1;
        do {
            unsigned char b;
            if (j >= n)
                break;
            b = buf[j++];
            l = (l << 7) | (b & 0x7f);
            k++;
        } while ((buf[j - 1] & 0x80) && k < 4);

        if (l < 2 || l > 5 || j + l > n)
            continue;
        DBG("candidate 05 at %d len %d asc %02x %02x\n", i, l, buf[j],
            buf[j + 1]);
        aot = (buf[j] >> 3) & 0x1f;
        sfi = ((buf[j] & 7) << 1) | ((buf[j + 1] >> 7) & 1);
        ch = (buf[j + 1] >> 3) & 0x0f;
        if (aot < 1 || aot > 4 || sfi > 12 || ch < 1 || ch > 7)
            continue;
        asc[0] = buf[j];
        asc[1] = buf[j + 1];
        *asc_len = 2;
        return 1;
    }
    return 0;
}

static int get_stsd_asc(Mp4Reader *r, const Mp4Box *stbl, unsigned char *asc,
                        int *asc_len)
{
    static const char *const stsd_path[] = { "stsd" };
    Mp4Box stsd;
    unsigned char h[8];
    unsigned int count;
    unsigned int pos;
    unsigned int i;

    if (!find_path(r, stbl, stsd_path, 1, &stsd)) {
        DBG("no stsd\n");
        return 0;
    }
    DBG("stsd %u..%u\n", stsd.payload, stsd.end);
    if (stsd.payload + 8 > stsd.end)
        return 0;
    if (!reader_read(r, stsd.payload, h, 8))
        return 0;
    count = be32(h + 4);
    pos = stsd.payload + 8;
    for (i = 0; i < count && pos + 8 <= stsd.end; i++) {
        Mp4Box entry;
        if (!read_box(r, pos, stsd.end, &entry)) {
            DBG("stsd entry fail\n");
            return 0;
        }
        DBG("stsd entry %s %u..%u\n", entry.type, entry.start, entry.end);
        if (!strcmp(entry.type, "mp4a")) {
            Mp4Box child;
            int ok;
            child.start = entry.payload + 28;
            child.payload = entry.payload + 28;
            child.end = entry.end;
            child.type[0] = 0;
            if (!find_child(r, &child, "esds", &child)) {
                DBG("no esds\n");
                return 0;
            }
            DBG("esds %u..%u\n", child.payload, child.end);
            ok = find_asc(r, &child, asc, asc_len);
            DBG("asc=%d len=%d %02x %02x\n", ok, *asc_len, asc[0],
                asc[1]);
            return ok;
        }
        if (entry.end <= pos)
            return 0;
        pos = entry.end;
    }
    return 0;
}

static int read_sample_sizes(Mp4Reader *r, const Mp4Box *stsz,
                             unsigned int **out, unsigned int *count)
{
    unsigned char h[12];
    unsigned int sample_size;
    unsigned int n;
    unsigned int *sizes;
    unsigned int i;

    if (stsz->payload + 12 > stsz->end)
        return 0;
    if (!reader_read(r, stsz->payload, h, 12))
        return 0;
    sample_size = be32(h + 4);
    n = be32(h + 8);
    if (n == 0 || n > MP4_MAX_SAMPLES)
        return 0;
    sizes = (unsigned int *)vm_malloc((int)(n * 4));
    if (!sizes)
        return 0;
    if (sample_size) {
        for (i = 0; i < n; i++)
            sizes[i] = sample_size;
    } else {
        if (stsz->payload + 12 + n * 4 > stsz->end) {
            vm_free(sizes);
            return 0;
        }
        if (!reader_read(r, stsz->payload + 12, sizes, n * 4)) {
            vm_free(sizes);
            return 0;
        }
        for (i = 0; i < n; i++)
            sizes[i] = be32((unsigned char *)sizes + i * 4);
    }
    *out = sizes;
    *count = n;
    return 1;
}

static int read_stsc(Mp4Reader *r, const Mp4Box *stsc, Mp4Stsc **out,
                     unsigned int *count)
{
    unsigned char h[8];
    unsigned int n;
    Mp4Stsc *entries;
    unsigned int i;

    if (stsc->payload + 8 > stsc->end)
        return 0;
    if (!reader_read(r, stsc->payload, h, 8))
        return 0;
    n = be32(h + 4);
    if (n == 0 || n > MP4_MAX_STSC)
        return 0;
    entries = (Mp4Stsc *)vm_malloc((int)(n * sizeof(Mp4Stsc)));
    if (!entries)
        return 0;
    for (i = 0; i < n; i++) {
        unsigned char e[12];
        unsigned int off = stsc->payload + 8 + i * 12;
        if (off + 12 > stsc->end || !reader_read(r, off, e, 12)) {
            vm_free(entries);
            return 0;
        }
        entries[i].first_chunk = be32(e);
        entries[i].samples_per_chunk = be32(e + 4);
    }
    *out = entries;
    *count = n;
    return 1;
}

static int read_chunk_offsets(Mp4Reader *r, const Mp4Box *stbl,
                              unsigned int **out, unsigned int *count)
{
    Mp4Box stco;
    unsigned int *offsets;
    unsigned char h[8];
    unsigned int n;
    unsigned int i;
    int is64 = 0;

    if (!find_child(r, stbl, "stco", &stco)) {
        if (!find_child(r, stbl, "co64", &stco))
            return 0;
        is64 = 1;
    }
    if (stco.payload + 8 > stco.end)
        return 0;
    if (!reader_read(r, stco.payload, h, 8))
        return 0;
    n = be32(h + 4);
    if (n == 0 || n > MP4_MAX_SAMPLES)
        return 0;
    offsets = (unsigned int *)vm_malloc((int)(n * 4));
    if (!offsets)
        return 0;
    for (i = 0; i < n; i++) {
        unsigned char e[8];
        unsigned int need = is64 ? 8 : 4;
        unsigned int off = stco.payload + 8 + i * need;
        if (off + need > stco.end || !reader_read(r, off, e, need)) {
            vm_free(offsets);
            return 0;
        }
        if (is64 && be32(e) != 0) {
            vm_free(offsets);
            return 0;
        }
        offsets[i] = be32(e + (is64 ? 4 : 0));
    }
    *out = offsets;
    *count = n;
    return 1;
}

static int out_flush(AacOut *o)
{
    VMUINT written = 0;

    if (!o->ok || o->len == 0)
        return o->ok;
    if (vm_file_write(o->f, o->buf, (VMUINT)o->len, &written) <= 0 ||
        written != (VMUINT)o->len) {
        o->ok = 0;
        return 0;
    }
    o->len = 0;
    return 1;
}

static int out_put(AacOut *o, const unsigned char *data, VMUINT n)
{
    while (n > 0) {
        VMUINT room = (VMUINT)sizeof(o->buf) - (VMUINT)o->len;
        VMUINT take = n < room ? n : room;

        memcpy(o->buf + o->len, data, take);
        o->len += (int)take;
        data += take;
        n -= take;
        if (o->len == (int)sizeof(o->buf) && !out_flush(o))
            return 0;
    }
    return 1;
}

static void fill_adts_header(unsigned char h[7], unsigned int profile,
                             unsigned int sfi, unsigned int ch,
                             unsigned int frame_len)
{
    h[0] = 0xff;
    h[1] = 0xf1; /* MPEG-4, layer 0, no CRC */
    h[2] = (unsigned char)(((profile & 3) << 6) |
                           ((sfi & 0x0f) << 2) |
                           ((ch >> 2) & 1));
    h[3] = (unsigned char)(((ch & 3) << 6) |
                           ((frame_len >> 11) & 3));
    h[4] = (unsigned char)((frame_len >> 3) & 0xff);
    h[5] = (unsigned char)(((frame_len & 7) << 5) | 0x1f);
    h[6] = 0xfc;
}

static int write_adts_header(AacOut *o, unsigned int profile,
                             unsigned int sfi, unsigned int ch,
                             unsigned int frame_len)
{
    unsigned char h[7];

    if (frame_len > ADTS_MAX_FRAME)
        return 0;
    fill_adts_header(h, profile, sfi, ch, frame_len);
    return out_put(o, h, 7);
}

static int extract_samples(Mp4Reader *r, VMFILE g, unsigned int *sizes,
                           unsigned int sample_count, Mp4Stsc *stsc,
                           unsigned int stsc_count, unsigned int *offsets,
                           unsigned int chunk_count, const unsigned char *asc)
{
    AacOut out;
    unsigned char sbuf[2048];
    unsigned int sample_idx = 0;
    unsigned int stsc_idx = 0;
    unsigned int chunk;
    int aot = (asc[0] >> 3) & 0x1f;
    int sfi = ((asc[0] & 7) << 1) | ((asc[1] >> 7) & 1);
    int ch = (asc[1] >> 3) & 0x0f;
    unsigned int profile = (unsigned int)((aot - 1) & 3);

    memset(&out, 0, sizeof(out));
    out.f = g;
    out.ok = 1;

    for (chunk = 0; chunk < chunk_count && sample_idx < sample_count; chunk++) {
        unsigned int offset;
        unsigned int spc;
        unsigned int j;

        while (stsc_idx + 1 < stsc_count &&
               stsc[stsc_idx + 1].first_chunk <= chunk + 1)
            stsc_idx++;
        spc = stsc[stsc_idx].samples_per_chunk;
        offset = offsets[chunk];

        for (j = 0; j < spc && sample_idx < sample_count; j++) {
            unsigned int size = sizes[sample_idx];
            unsigned int left = size;

            if (size == 0 || size > 65535)
                return 0;
            if (!write_adts_header(&out, profile, (unsigned int)sfi,
                                   (unsigned int)ch, size + 7))
                return 0;
            while (left > 0) {
                VMUINT take = left < sizeof(sbuf) ? left : sizeof(sbuf);
                if (!reader_read(r, offset, sbuf, take))
                    return 0;
                if (!out_put(&out, sbuf, take))
                    return 0;
                offset += take;
                left -= take;
            }
            sample_idx++;
        }
    }

    if (!out_flush(&out))
        return 0;
    return sample_idx == sample_count;
}

int mp4_extract_aac(const char *src, const char *dst)
{
    VMINT16 wsrc[128];
    VMINT16 wdst[128];
    Mp4Reader r;
    VMFILE f = -1;
    VMFILE g = -1;
    VMUINT file_size = 0;
    Mp4Box stbl;
    Mp4Box stsz;
    Mp4Box stsc_box;
    unsigned char asc[2];
    int asc_len = 0;
    unsigned int *sizes = 0;
    unsigned int sample_count = 0;
    Mp4Stsc *stsc = 0;
    unsigned int stsc_count = 0;
    unsigned int *offsets = 0;
    unsigned int chunk_count = 0;
    int ok = 0;

    if (!src || !dst)
        return 0;
    if (to_ucs2(src, wsrc, (int)sizeof(wsrc)) != 0 ||
        to_ucs2(dst, wdst, (int)sizeof(wdst)) != 0)
        return 0;

    f = vm_file_open((VMWSTR)wsrc, MODE_READ, 1);
    if (f < 0)
        return 0;
    if (vm_file_getfilesize(f, &file_size) != 0 || file_size < 32)
        goto done;
    memset(&r, 0, sizeof(r));
    r.f = f;
    r.size = file_size;
    if (!find_audio_stbl(&r, file_size, &stbl))
        goto done;
    if (!get_stsd_asc(&r, &stbl, asc, &asc_len) || asc_len != 2)
        goto done;
    if (!find_child(&r, &stbl, "stsz", &stsz) ||
        !read_sample_sizes(&r, &stsz, &sizes, &sample_count)) {
        DBG("stsz fail\n");
        goto done;
    }
    DBG("samples %u\n", sample_count);
    if (!find_child(&r, &stbl, "stsc", &stsc_box) ||
        !read_stsc(&r, &stsc_box, &stsc, &stsc_count)) {
        DBG("stsc fail\n");
        goto done;
    }
    DBG("stsc %u\n", stsc_count);
    if (!read_chunk_offsets(&r, &stbl, &offsets, &chunk_count)) {
        DBG("stco fail\n");
        goto done;
    }
    DBG("chunks %u\n", chunk_count);

    g = vm_file_open((VMWSTR)wdst, MODE_CREATE_ALWAYS_WRITE, 1);
    if (g < 0)
        goto done;
    DBG("extract start\n");
    ok = extract_samples(&r, g, sizes, sample_count, stsc, stsc_count,
                         offsets, chunk_count, asc);
    vm_file_commit(g);

done:
    if (sizes)
        vm_free(sizes);
    if (stsc)
        vm_free(stsc);
    if (offsets)
        vm_free(offsets);
    if (g >= 0)
        vm_file_close(g);
    if (f >= 0)
        vm_file_close(f);
    DBG("extract result %d\n", ok);
    if (!ok)
        vm_file_delete((VMWSTR)wdst);
    return ok;
}

/* ------------------------------------------------------------------------- */
/* incremental streaming extractor                                            */
/* ------------------------------------------------------------------------- */

static const unsigned int s_aac_rates[13] = {
    96000, 88200, 64000, 48000, 44100, 32000, 24000,
    22050, 16000, 12000, 11025, 8000, 7350
};

static int s_st_open;
static char s_st_src[64];
static unsigned int *s_st_sizes;
static unsigned int *s_st_offsets;
static unsigned int s_st_count;
static unsigned int s_st_next;
static unsigned int s_st_rate;
static unsigned int s_st_profile;
static unsigned int s_st_sfi;
static unsigned int s_st_ch;

static int live_read_at(unsigned int off, void *buf, unsigned int len)
{
    return api_audio_read_at(off, buf, len);
}

static void st_clear_arrays(void)
{
    if (s_st_sizes) {
        vm_free(s_st_sizes);
        s_st_sizes = 0;
    }
    if (s_st_offsets) {
        vm_free(s_st_offsets);
        s_st_offsets = 0;
    }
    s_st_count = 0;
    s_st_next = 0;
}

static int open_reader(Mp4Reader *r, const char *src)
{
    VMINT16 wpath[128];
    VMUINT file_size = 0;
    VMFILE f;

    memset(r, 0, sizeof(*r));
    r->f = -1;

    /* While the download is active, read through the downloader's own
     * read-write handle.  This sees every written byte immediately and
     * does not depend on a second open or on a commit. */
    if (api_audio_live()) {
        unsigned char probe[8];
        if (api_bytes() >= 8 && api_audio_read_at(0, probe, 8)) {
            r->read_at = live_read_at;
            r->size = (unsigned int)api_bytes();
            return 1;
        }
        /* Some firmware does not permit reads on the write handle; try a
         * committed read-only handle instead. */
        api_audio_sync();
    }

    if (!src || !src[0])
        return 0;
    if (to_ucs2(src, wpath, (int)sizeof(wpath)) != 0)
        return 0;
    f = vm_file_open((VMWSTR)wpath, MODE_READ, 1);
    if (f < 0)
        return 0;
    if (vm_file_getfilesize(f, &file_size) != 0 || file_size < 32) {
        vm_file_close(f);
        return 0;
    }
    r->f = f;
    r->size = file_size;
    return 1;
}

static void close_reader(Mp4Reader *r)
{
    if (r && r->f >= 0) {
        vm_file_close(r->f);
        r->f = -1;
    }
}

static unsigned int frames_to_ms(unsigned int frames)
{
    unsigned int samples;
    unsigned int rate = s_st_rate;

    if (!rate)
        return 0;
    samples = frames * 1024u;
    return (samples / rate) * 1000u +
           ((samples % rate) * 1000u) / rate;
}

int mp4_stream_open(const char *src)
{
    Mp4Reader r;
    Mp4Box stbl;
    Mp4Box stsz;
    Mp4Box stsc_box;
    unsigned char asc[2];
    int asc_len = 0;
    unsigned int *sizes = 0;
    unsigned int sample_count = 0;
    Mp4Stsc *stsc = 0;
    unsigned int stsc_count = 0;
    unsigned int *chunk_offsets = 0;
    unsigned int chunk_count = 0;
    unsigned int *offsets = 0;
    unsigned int chunk, sample = 0, stsc_idx = 0;
    int aot, sfi, ch, ok = 0;

    mp4_stream_close();
    if (!src || !src[0])
        return 0;
    if (!open_reader(&r, src))
        return 0;
    if (!find_audio_stbl(&r, r.size, &stbl))
        goto done;
    if (!get_stsd_asc(&r, &stbl, asc, &asc_len) || asc_len != 2)
        goto done;
    if (!find_child(&r, &stbl, "stsz", &stsz) ||
        !read_sample_sizes(&r, &stsz, &sizes, &sample_count))
        goto done;
    if (!find_child(&r, &stbl, "stsc", &stsc_box) ||
        !read_stsc(&r, &stsc_box, &stsc, &stsc_count))
        goto done;
    if (!read_chunk_offsets(&r, &stbl, &chunk_offsets, &chunk_count))
        goto done;

    offsets = (unsigned int *)vm_malloc((int)(sample_count * 4));
    if (!offsets)
        goto done;
    for (chunk = 0; chunk < chunk_count && sample < sample_count; chunk++) {
        unsigned int off;
        unsigned int spc;
        unsigned int j;

        while (stsc_idx + 1 < stsc_count &&
               stsc[stsc_idx + 1].first_chunk <= chunk + 1)
            stsc_idx++;
        spc = stsc[stsc_idx].samples_per_chunk;
        off = chunk_offsets[chunk];
        for (j = 0; j < spc && sample < sample_count; j++) {
            offsets[sample] = off;
            off += sizes[sample];
            sample++;
        }
    }
    if (sample != sample_count)
        goto done;

    aot = (asc[0] >> 3) & 0x1f;
    sfi = ((asc[0] & 7) << 1) | ((asc[1] >> 7) & 1);
    ch = (asc[1] >> 3) & 0x0f;
    if (aot < 1 || aot > 4 || sfi > 12 || ch < 1 || ch > 7)
        goto done;

    s_st_sizes = sizes;
    sizes = 0;
    s_st_offsets = offsets;
    offsets = 0;
    s_st_count = sample_count;
    s_st_next = 0;
    s_st_rate = s_aac_rates[sfi];
    s_st_profile = (unsigned int)((aot - 1) & 3);
    s_st_sfi = (unsigned int)sfi;
    s_st_ch = (unsigned int)ch;
    strncpy(s_st_src, src, sizeof(s_st_src) - 1);
    s_st_src[sizeof(s_st_src) - 1] = 0;
    s_st_open = 1;
    ok = 1;

done:
    close_reader(&r);
    if (sizes)
        vm_free(sizes);
    if (stsc)
        vm_free(stsc);
    if (chunk_offsets)
        vm_free(chunk_offsets);
    if (offsets)
        vm_free(offsets);
    if (!ok) {
        st_clear_arrays();
        s_st_open = 0;
    }
    return ok;
}

void mp4_stream_close(void)
{
    st_clear_arrays();
    s_st_open = 0;
    s_st_rate = 0;
    s_st_src[0] = 0;
}

int mp4_stream_is_open(void)
{
    return s_st_open;
}

int mp4_stream_done(void)
{
    return s_st_open && s_st_next >= s_st_count;
}

unsigned int mp4_stream_frames_ms(unsigned int frames)
{
    return frames_to_ms(frames);
}

unsigned int mp4_stream_available_ms(void)
{
    Mp4Reader r;
    unsigned int frames = 0;
    unsigned int idx;
    unsigned int avail;

    if (!s_st_open)
        return 0;
    if (!open_reader(&r, s_st_src))
        return 0;
    avail = r.size;
    idx = s_st_next;
    while (idx < s_st_count) {
        unsigned int off = s_st_offsets[idx];
        unsigned int sz = s_st_sizes[idx];
        if (sz == 0 || off > avail || sz > avail - off)
            break;
        frames++;
        idx++;
    }
    close_reader(&r);
    return frames_to_ms(frames);
}

int mp4_stream_extract(unsigned char *dst, unsigned int max_bytes,
                       unsigned int *out_bytes, unsigned int *out_frames)
{
    Mp4Reader r;
    unsigned char cache[2048];
    unsigned int cache_off = 0;
    unsigned int cache_len = 0;
    unsigned int used = 0;
    unsigned int frames = 0;
    int status = 0;

    if (out_bytes)
        *out_bytes = 0;
    if (out_frames)
        *out_frames = 0;
    if (!s_st_open || !dst || max_bytes < 16)
        return 0;
    if (!open_reader(&r, s_st_src))
        return 0;

    while (s_st_next < s_st_count) {
        unsigned char h[7];
        unsigned int idx = s_st_next;
        unsigned int off = s_st_offsets[idx];
        unsigned int size = s_st_sizes[idx];
        unsigned int need = size + 7;

        if (size == 0 || size > ADTS_MAX_FRAME) {
            status = -1;
            break;
        }
        if (off > r.size || size > r.size - off)
            break; /* sample not downloaded yet */
        if (used + need > max_bytes)
            break;
        fill_adts_header(h, s_st_profile, s_st_sfi, s_st_ch, need);
        memcpy(dst + used, h, 7);
        if (size <= sizeof(cache)) {
            if (!(cache_len && off >= cache_off &&
                  off + size <= cache_off + cache_len)) {
                unsigned int want = r.size - off;
                if (want > sizeof(cache))
                    want = sizeof(cache);
                if (!reader_read(&r, off, cache, want)) {
                    cache_len = 0;
                    break;
                }
                cache_off = off;
                cache_len = want;
            }
            memcpy(dst + used + 7, cache + (off - cache_off), size);
        } else if (!reader_read(&r, off, dst + used + 7, size)) {
            break;
        }
        used += need;
        frames++;
        s_st_next++;
    }

    close_reader(&r);
    if (out_bytes)
        *out_bytes = used;
    if (out_frames)
        *out_frames = frames;
    if (status < 0)
        return -1;
    return used > 0 ? 1 : 0;
}

void mp4_stream_rewind(unsigned int frames)
{
    if (!s_st_open)
        return;
    if (frames > s_st_next)
        frames = s_st_next;
    s_st_next -= frames;
}
