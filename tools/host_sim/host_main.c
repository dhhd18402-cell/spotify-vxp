#include <stdio.h>
#include <sys/stat.h>
#include <stdlib.h>
#include <string.h>

#include "vmsys.h"
#include "vmio.h"
#include "host_api.h"
#include "lyrics_fixture.h"

static const char *HOME_JSON =
    "{\"items\":["
    "{\"id\":\"srv01\",\"title\":\"Server Sunrise\",\"artist\":\"API Artist\",\"duration_s\":180,\"format\":\"mp3\"},"
    "{\"id\":\"srv02\",\"title\":\"Packet Rain\",\"artist\":\"API Artist\",\"duration_s\":150,\"format\":\"mp3\"}"
    "],\"next_page\":-1}";

static const char *SEARCH_JSON =
    "{\"items\":[{\"id\":\"srv03\",\"title\":\"Neon Server\",\"artist\":\"API Artist\",\"duration_s\":200,\"format\":\"mp3\"}],\"next_page\":-1}";

static const char *ITUNES_JSON =
    "{\"resultCount\":1,\"results\":[{\"trackName\":\"Kesariya\","
    "\"artistName\":\"Test Artist\",\"collectionName\":\"Test Album\"}]}";

static const char *DIRECT_JSON =
    "{\"success\":true,\"data\":{\"total\":2,\"start\":0,\"results\":["
    "{\"id\":\"test01\",\"name\":\"Kesariya &quot;Test&quot;\",\"duration\":180,"
    "\"artists\":{\"primary\":[{\"id\":\"a1\",\"name\":\"Test Artist\"}],"
    "\"featured\":[]},"
    "\"downloadUrl\":["
    "{\"quality\":\"12kbps\",\"url\":\"https://cdn.example/test01_12.mp4\"},"
    "{\"quality\":\"48kbps\",\"url\":\"https://cdn.example/test01_48.mp4\"},"
    "{\"quality\":\"96kbps\",\"url\":\"https://cdn.example/test01_96.mp4\"}]},"
    "{\"id\":\"test02\",\"name\":\"Second Song\",\"duration\":300,"
    "\"artists\":{\"primary\":[{\"name\":\"Other Artist\"}]},"
    "\"downloadUrl\":["
    "{\"quality\":\"48kbps\",\"url\":\"https://cdn.example/test02_48.mp4\"}]}"
    "]}}";

/* Classic official api.php search reply with only an encrypted_media_url
 * (no downloadUrl array).  Exercises the self-contained DES-ECB decrypt. */
static const char *DES_JSON =
    "{\"total\":1,\"results\":["
    "{\"id\":\"pizXlfUB\",\"song\":\"Blinding Lights\","
    "\"primary_artists\":\"The Weeknd\",\"duration\":204,"
    "\"play_count\":39185747,\"language\":\"english\","
    "\"album\":\"The Highlights\","
    "\"encrypted_media_url\":\"ID2ieOjCrwfgWvL5sXl4B1ImC5QfbsDy8IXxuTNJ1oLbvDGDneZj5h25kdaKPCof228ruhJnw7PIr7uKBnaPmxw7tS9a8Gtq\"}"
    "]}";

static void write_cfg(const char *server)
{
    remove("out/fs/SPOTIFY.CFG");
    if (server) {
        FILE *f = fopen("out/fs/SPOTIFY.CFG", "wb");
        if (f) {
            fprintf(f, "server=%s\nquality=24\n", server);
            fclose(f);
        }
    }
}

static char real_json[98304];
static char official_json[65536];
static char itunes_json[16384];

/* Type a lowercase query with the phone keypad's multi-tap behaviour. */
static void sim_type_text(const char *text)
{
    int i;

    for (i = 0; text[i]; i++) {
        char c = text[i];
        int key = 0, presses = 0, k;

        if (c == ' ') {
            sim_key(VM_KEY_EVENT_DOWN, VM_KEY_NUM0);
            sim_tick_ms(1100);
            continue;
        }
        if (c >= 'a' && c <= 'c') { key = VM_KEY_NUM2; presses = c - 'a' + 1; }
        else if (c >= 'd' && c <= 'f') { key = VM_KEY_NUM3; presses = c - 'd' + 1; }
        else if (c >= 'g' && c <= 'i') { key = VM_KEY_NUM4; presses = c - 'g' + 1; }
        else if (c >= 'j' && c <= 'l') { key = VM_KEY_NUM5; presses = c - 'j' + 1; }
        else if (c >= 'm' && c <= 'o') { key = VM_KEY_NUM6; presses = c - 'm' + 1; }
        else if (c >= 'p' && c <= 's') { key = VM_KEY_NUM7; presses = c - 'p' + 1; }
        else if (c >= 't' && c <= 'v') { key = VM_KEY_NUM8; presses = c - 't' + 1; }
        else if (c >= 'w' && c <= 'z') { key = VM_KEY_NUM9; presses = c - 'w' + 1; }
        if (!key)
            continue;
        for (k = 0; k < presses; k++)
            sim_key(VM_KEY_EVENT_DOWN, key);
        sim_tick_ms(1100);
    }
}

static const char *read_json_file(const char *path, char *buf, size_t size,
                                  const char *fallback)
{
    FILE *f = fopen(path, "rb");
    size_t n;

    if (!f)
        return fallback;
    n = fread(buf, 1, size - 1, f);
    fclose(f);
    buf[n] = 0;
    return buf;
}

static const char *read_real_json(void)
{
    return read_json_file("out/direct.json", real_json, sizeof(real_json),
                          DIRECT_JSON);
}

static const char *read_official_json(void)
{
    return read_json_file("out/jiosaavn.json", official_json,
                          sizeof(official_json), "");
}

static char official_p2_json[65536];
static const char *read_official_p2_json(void)
{
    return read_json_file("out/jiosaavn_p2.json", official_p2_json,
                          sizeof(official_p2_json), "");
}

static char autocomplete_json[65536];
static const char *read_autocomplete_json(void)
{
    return read_json_file("out/autocomplete.json", autocomplete_json,
                          sizeof(autocomplete_json), "");
}

static char junk_json[65536];
static const char *read_junk_json(void)
{
    return read_json_file("out/jiosaavn_junk.json", junk_json,
                          sizeof(junk_json), "");
}

static char autocomplete_junk_json[65536];
static const char *read_autocomplete_junk_json(void)
{
    return read_json_file("out/autocomplete_junk.json", autocomplete_junk_json,
                          sizeof(autocomplete_junk_json), "");
}

static char album_verify_json[65536];
static const char *read_album_verify_json(void)
{
    return read_json_file("out/jiosaavn.json", album_verify_json,
                          sizeof(album_verify_json), "");
}


static const char *read_itunes_json(void)
{
    return read_json_file("out/itunes.json", itunes_json, sizeof(itunes_json),
                          ITUNES_JSON);
}

/* Pagination fixtures: full official pages (10 raw rows) and full Worker
 * pages (8 raw rows).  Each row has a unique title so page-local dedupe
 * keeps it; page 2 intentionally repeats the previous page's last id to
 * exercise cross-page dedupe. */
static void neon_add_result(char *buf, size_t cap, int *used, int idx)
{
    int n = snprintf(buf + *used, cap - (size_t)*used,
        "%s{\"id\":\"neon%02d\",\"song\":\"Neon Track %d\","
        "\"duration\":180,\"primary_artists\":\"Neon Artist\","
        "\"playCount\":%d,\"downloadUrl\":[{\"quality\":\"96kbps\","
        "\"url\":\"https://cdn.example/neon%02d_96.mp4\"}]}",
        *used > 20 ? "," : "", idx, idx, 200000 - idx, idx);
    if (n > 0)
        *used += n;
}

static const char *neon_page(int first, int last, int dup)
{
    static char buf[16384];
    int used = 0;
    int i;

    used = snprintf(buf, sizeof(buf), "{\"total\":30,\"start\":%d,"
                    "\"results\":[", first);
    if (dup > 0) {
        neon_add_result(buf, sizeof(buf), &used, dup);
    }
    for (i = first; i <= last; i++)
        neon_add_result(buf, sizeof(buf), &used, i);
    snprintf(buf + used, sizeof(buf) - (size_t)used, "]}");
    return buf;
}

static const char *cover_json =
    "{\"results\":["
    "{\"id\":\"x1\",\"name\":\"Midnight City\",\"duration\":180,"
    "\"playCount\":152,\"language\":\"instrumental\","
    "\"album\":{\"name\":\"Midnight City\"},"
    "\"artists\":{\"primary\":[{\"name\":\"Revelries\"}]},"
    "\"downloadUrl\":[{\"quality\":\"96kbps\",\"url\":\"https://cdn.example/x1_96.mp4\"}]},"
    "{\"id\":\"x2\",\"name\":\"Midnight City\",\"duration\":180,"
    "\"language\":\"english\",\"album\":{\"name\":\"Night Fairy\"},"
    "\"artists\":{\"primary\":[{\"name\":\"Jackey Mishra\"}]},"
    "\"downloadUrl\":[{\"quality\":\"96kbps\",\"url\":\"https://cdn.example/x2_96.mp4\"}]}"
    "]}";

static unsigned char stream_fixture[4000000];

static int load_stream_fixture(void)
{
    FILE *f = fopen("out/stream_fixture.3gp", "rb");
    size_t n;

    if (!f)
        return 0;
    n = fread(stream_fixture, 1, sizeof(stream_fixture), f);
    fclose(f);
    return (int)n;
}

int main(int argc, char **argv)
{
    int server = argc > 1 && !strcmp(argv[1], "server");
    int real = argc > 1 && !strcmp(argv[1], "real");
    int fail = argc > 1 && !strcmp(argv[1], "fail");
    int download_test = argc > 1 && !strcmp(argv[1], "download");
    int search_test = argc > 1 && !strcmp(argv[1], "search");
    int search_real = argc > 1 && !strcmp(argv[1], "searchreal");
    int search_https = argc > 1 && !strcmp(argv[1], "searchhttps");
    int search_des = argc > 1 && !strcmp(argv[1], "searchdes");
    int search_fallback = argc > 1 && !strcmp(argv[1], "searchfallback");
    int search_known = argc > 1 && !strcmp(argv[1], "searchknown");
    int search_diag = argc > 1 && !strcmp(argv[1], "searchdiag");
    int search_more = argc > 1 && !strcmp(argv[1], "searchmore");
    int search_more_worker = argc > 1 &&
                             !strcmp(argv[1], "searchmoreworker");
    int search_live = argc > 1 && !strcmp(argv[1], "searchlive");
    int search_cover = argc > 1 && !strcmp(argv[1], "searchcover");
    int search_auto = argc > 1 && !strcmp(argv[1], "searchauto");
    int search_junk = argc > 1 && !strcmp(argv[1], "searchjunk");
    int search_album = argc > 1 && !strcmp(argv[1], "searchalbum");
    int stream_test = argc > 1 && !strcmp(argv[1], "stream");
    int lyrics_test = argc > 1 && !strcmp(argv[1], "lyrics");
    int direct = (argc > 1 && !strcmp(argv[1], "direct")) || real || fail ||
                 download_test || search_test || search_real || search_https ||
                 search_des || search_fallback || search_known || search_diag ||
                 search_more || search_more_worker || search_live ||
                 search_cover || search_auto || search_junk || search_album ||
                 stream_test || lyrics_test;
    int demo = !server && !direct;

    mkdir("out", 0755);
    mkdir("out/fs", 0755);

    if (server)
        write_cfg("http://127.0.0.1:8000");
    else if (demo)
        write_cfg("demo");
    else
        write_cfg(0);
    vm_main();
    sim_sysevt(VM_MSG_CREATE, 0);
    sim_sysevt(VM_MSG_PAINT, 0);
    sim_write_bmp("out/01_home.bmp");

    /* Home -> Discover.  v29 immediately pins Shape of You and Believer,
     * then appends the fast plain-HTTP Worker picks. */
    sim_key(VM_KEY_EVENT_DOWN, VM_KEY_OK);
    if (direct) {
        if (fail) {
            int k;
            for (k = 0; k < 6 && sim_http_pending(); k++) {
                sim_http_status(500, "");
                sim_tick();
            }
            sim_write_bmp("out/02_discover_error.bmp");
            if (sim_http_pending()) {
                printf("host sim Discover failure did not settle\n");
                return 1;
            }
            printf("host sim Discover pinned official picks survive failure OK\n");
            return 0;
        }
        if (!sim_request_has("Host: jiosaavn-api.uranophilelab.workers.dev") ||
            !sim_request_has("query=arijit+singh")) {
            printf("host sim Discover Worker request FAILED\n");
            return 1;
        }
        sim_http_json(real ? read_real_json() : DIRECT_JSON);
        sim_tick();
        sim_write_bmp("out/02_discover.bmp");
    } else if (server) {
        sim_http_json(HOME_JSON);
        sim_tick();
        sim_write_bmp("out/02_discover.bmp");
    } else {
        sim_write_bmp("out/02_discover.bmp");
    }

    /* Open first track.  In direct mode this is the pinned official
     * "Shape of You - Ed Sheeran" entry at the top of Discover. */
    sim_key(VM_KEY_EVENT_DOWN, VM_KEY_OK);
    sim_write_bmp("out/03_track.bmp");

    if (direct && lyrics_test) {
        int r;
        r = sim_app_lyrics_parse_test(
            "{\"lyrics\":\"First &amp; line<br><br>Second &quot;quoted&quot;"
            "<br>Third &lt;tag&gt; &#233;\"}");
        if (r != 1 || sim_app_lyrics_count() != 3 ||
            strcmp(sim_app_lyrics_line(0), "First & line") ||
            strcmp(sim_app_lyrics_line(1), "Second \"quoted\"") ||
            strcmp(sim_app_lyrics_line(2), "Third <tag> e") ||
            !sim_app_lyrics_gap(1) || sim_app_lyrics_gap(2)) {
            printf("host sim lyrics entity parser FAILED r=%d count=%d line0=%s line1=%s line2=%s\n",
                   r, sim_app_lyrics_count(), sim_app_lyrics_line(0),
                   sim_app_lyrics_line(1), sim_app_lyrics_line(2));
            return 1;
        }
        r = sim_app_lyrics_parse_test(
            "{\"lyrics\":\"A\\u003cbr\\u003eB\\u003cbr\\u003e\\u003cbr\\u003eC\"}");
        if (r != 1 || sim_app_lyrics_count() != 3 ||
            strcmp(sim_app_lyrics_line(0), "A") ||
            strcmp(sim_app_lyrics_line(1), "B") ||
            strcmp(sim_app_lyrics_line(2), "C") ||
            !sim_app_lyrics_gap(2)) {
            printf("host sim lyrics escaped-tag parser FAILED r=%d count=%d\n",
                   r, sim_app_lyrics_count());
            return 1;
        }
        r = sim_app_lyrics_parse_test(
            "{\"lyrics\":\"\\u0924\\u0942 \\u092a\\u093e\\u0938 \\u0939\\u0948 "
            "\\u092e\\u0947\\u0930\\u0947 \\u092a\\u093e\\u0938 \\u0939\\u0948 "
            "\\u0910\\u0938\\u0947 \\u0924\\u0942 \\u092a\\u093e\\u0938 \\u0939\\u0948\"}");
        if (r != 2 || sim_app_lyrics_count() != 0) {
            printf("host sim lyrics non-Latin guard FAILED r=%d count=%d\n",
                   r, sim_app_lyrics_count());
            return 1;
        }
        if (sim_app_lyrics_parse_test(LYRICS_OFFICIAL_FAILURE_JSON) != 0) {
            printf("host sim lyrics failure parser FAILED\n");
            return 1;
        }
        /* Shape of You is on the Track screen and has no official lyrics. */
        sim_key(VM_KEY_EVENT_DOWN, VM_KEY_NUM3);
        if (!sim_request_has("GET /api.php?__call=lyrics.getLyrics") ||
            !sim_request_has("lyrics_id=wwSCc15h") ||
            !sim_request_has("Host: www.jiosaavn.com") ||
            !sim_request_has("Accept-Encoding: gzip")) {
            printf("host sim lyrics official request FAILED\n");
            return 1;
        }
        sim_http_json(LYRICS_OFFICIAL_FAILURE_JSON);
        sim_tick();
        if (sim_app_lyrics_state() != 4 ||
            strcmp(sim_app_lyrics_title(), "NO LYRICS FOUND") ||
            strcmp(sim_app_lyrics_error(), "Official lyrics missing")) {
            printf("host sim lyrics missing response FAILED state=%d title=%s error=%s\n",
                   sim_app_lyrics_state(), sim_app_lyrics_title(),
                   sim_app_lyrics_error());
            return 1;
        }
        sim_write_bmp("out/30_lyrics_missing.bmp");
        sim_key(VM_KEY_EVENT_DOWN, VM_KEY_RIGHT_SOFTKEY);
    }

    if (direct && (search_test || search_real || search_https ||
                   search_des || search_fallback || search_known ||
                   search_diag || search_more || search_more_worker ||
                   search_live || search_cover || search_auto ||
                   search_junk || search_album || lyrics_test)) {
        /* Track -> list -> home, then Search.  User song searches try the
         * official HTTPS global catalogue first (no iTunes preflight). */
        sim_key(VM_KEY_EVENT_DOWN, VM_KEY_RIGHT_SOFTKEY);
        sim_key(VM_KEY_EVENT_DOWN, VM_KEY_RIGHT_SOFTKEY);
        sim_key(VM_KEY_EVENT_DOWN, VM_KEY_DOWN);
        sim_key(VM_KEY_EVENT_DOWN, VM_KEY_OK);
        sim_type_text(argc > 2 ? argv[2] :
                      (lyrics_test ? "tum hi ho" : "shape of you"));
        sim_key(VM_KEY_EVENT_DOWN, VM_KEY_LEFT_SOFTKEY);

        if (!sim_request_has("GET /api.php?__call=search.getResults") ||
            !sim_request_has("Host: www.jiosaavn.com") ||
            !sim_request_has("Accept-Encoding: gzip")) {
            printf("host sim official-first request headers FAILED\n");
            return 1;
        }
        if (lyrics_test) {
            static const unsigned char m4a[] = {
                'I','D','3',4,0,0,0,0,0,0,0,0,0,0,0,0,
                0xFF,0xFB,0x90,0x64,0,0,0,0,0,0,0,0,0,0,0,0
            };
            int i, count, rows, active_mid, active_late, paused_active;

            if (!sim_request_has("q=tum+hi+ho")) {
                printf("host sim lyrics search query FAILED\n");
                return 1;
            }
            sim_http_json(LYRICS_TUM_HI_HO_SEARCH_JSON);
            sim_tick();
            if (sim_app_list_count() != 1 ||
                strcmp(sim_app_track_title(0), "Tum Hi Ho") ||
                !strstr(sim_app_track_artist(0), "Arijit Singh")) {
                printf("host sim lyrics search result FAILED count=%d title=%s artist=%s\n",
                       sim_app_list_count(), sim_app_track_title(0),
                       sim_app_track_artist(0));
                return 1;
            }
            sim_write_bmp("out/31_lyrics_results.bmp");
            sim_key(VM_KEY_EVENT_DOWN, VM_KEY_OK);
            sim_write_bmp("out/32_lyrics_track.bmp");

            /* Play first: the audio download occupies the single API context. */
            sim_key(VM_KEY_EVENT_DOWN, VM_KEY_LEFT_SOFTKEY);
            if (!sim_http_pending() ||
                !sim_request_has("aac.saavncdn.com") ||
                !sim_request_has("_96.mp4")) {
                printf("host sim lyrics audio request FAILED pending=%d\n",
                       sim_http_pending());
                return 1;
            }
            sim_key(VM_KEY_EVENT_DOWN, VM_KEY_NUM3);
            if (sim_app_lyrics_state() != 1 || !sim_http_pending() ||
                sim_request_has("lyrics.getLyrics")) {
                printf("host sim lyrics queue state FAILED state=%d pending=%d\n",
                       sim_app_lyrics_state(), sim_http_pending());
                return 1;
            }
            sim_write_bmp("out/33_lyrics_waiting.bmp");

            /* Leaving lyrics must not cancel the audio download. */
            sim_key(VM_KEY_EVENT_DOWN, VM_KEY_RIGHT_SOFTKEY);
            if (!sim_http_pending() || sim_request_has("lyrics.getLyrics")) {
                printf("host sim lyrics back cancelled audio FAILED\n");
                return 1;
            }
            sim_key(VM_KEY_EVENT_DOWN, VM_KEY_NUM3);
            if (sim_app_lyrics_state() != 1 || !sim_http_pending() ||
                sim_request_has("lyrics.getLyrics")) {
                printf("host sim lyrics requeue FAILED state=%d\n",
                       sim_app_lyrics_state());
                return 1;
            }

            /* Finish the audio download; on_audio then starts the queued fetch. */
            sim_http_stream(m4a, (int)sizeof(m4a));
            for (i = 0; i < 24 && !sim_request_has("lyrics.getLyrics"); i++)
                sim_tick();
            if (!sim_audio_playing_now() ||
                !sim_request_has("GET /api.php?__call=lyrics.getLyrics") ||
                !sim_request_has("lyrics_id=aRZbUYD7") ||
                !sim_request_has("Host: www.jiosaavn.com") ||
                !sim_request_has("Accept-Encoding: gzip") ||
                sim_app_lyrics_state() != 2) {
                printf("host sim lyrics queued fetch FAILED playing=%d state=%d pending=%d\n",
                       sim_audio_playing_now(), sim_app_lyrics_state(),
                       sim_http_pending());
                return 1;
            }
            sim_write_bmp("out/34_lyrics_loading.bmp");

            sim_http_json(LYRICS_OFFICIAL_TUM_HI_HO_JSON);
            sim_tick();
            count = sim_app_lyrics_count();
            rows = sim_app_lyrics_rows();
            if (sim_app_lyrics_state() != 3 || count < 30 || rows <= count ||
                sim_app_lyrics_active() != 0 ||
                strcmp(sim_app_lyrics_line(0),
                       "Hum Tere Bin Ab Reh Nahi Sakte")) {
                printf("host sim lyrics parse FAILED state=%d count=%d rows=%d active=%d line0=%s\n",
                       sim_app_lyrics_state(), count, rows,
                       sim_app_lyrics_active(), sim_app_lyrics_line(0));
                return 1;
            }
            sim_write_bmp("out/35_lyrics_highlight0.bmp");

            sim_audio_advance(6000);
            sim_tick();
            active_mid = sim_app_lyrics_active();
            if (active_mid <= 0 || active_mid >= count) {
                printf("host sim lyrics mid highlight FAILED active=%d count=%d\n",
                       active_mid, count);
                return 1;
            }
            sim_write_bmp("out/36_lyrics_highlight1.bmp");

            sim_audio_advance(5000);
            sim_tick();
            active_late = sim_app_lyrics_active();
            if (active_late <= active_mid || active_late >= count) {
                printf("host sim lyrics late highlight FAILED mid=%d late=%d count=%d\n",
                       active_mid, active_late, count);
                return 1;
            }
            sim_write_bmp("out/37_lyrics_highlight2.bmp");

            sim_key(VM_KEY_EVENT_DOWN, VM_KEY_NUM5);
            sim_tick();
            paused_active = sim_app_lyrics_active();
            sim_audio_advance(2000);
            sim_tick();
            if (paused_active != active_late ||
                sim_app_lyrics_active() != paused_active) {
                printf("host sim lyrics pause highlight FAILED before=%d paused=%d after=%d\n",
                       active_late, paused_active, sim_app_lyrics_active());
                return 1;
            }
            sim_write_bmp("out/38_lyrics_paused.bmp");
            sim_key(VM_KEY_EVENT_DOWN, VM_KEY_NUM5);
            sim_tick();

            /* Back to Now keeps playback and the cached lyrics. */
            sim_key(VM_KEY_EVENT_DOWN, VM_KEY_RIGHT_SOFTKEY);
            if (!sim_audio_playing_now() || sim_http_pending()) {
                printf("host sim lyrics leave playback FAILED\n");
                return 1;
            }
            sim_key(VM_KEY_EVENT_DOWN, VM_KEY_NUM3);
            if (sim_app_lyrics_state() != 3 || sim_http_pending()) {
                printf("host sim lyrics cached reopen FAILED state=%d pending=%d\n",
                       sim_app_lyrics_state(), sim_http_pending());
                return 1;
            }
            sim_key(VM_KEY_EVENT_DOWN, VM_KEY_NUM0);
            sim_tick();
            if (sim_audio_playing_now()) {
                printf("host sim lyrics stop FAILED\n");
                return 1;
            }
            sim_write_bmp("out/39_lyrics_stopped.bmp");
            printf("host sim lyrics mode OK lines=%d rows=%d highlight=%d/%d\n",
                   count, rows, active_mid, active_late);
            return 0;
        }
        if (search_cover) {
            /* Official fails -> Worker 1 returns the real-looking mixed
             * response: instrumental row plus a zero-play Jackey Mishra
             * cover for a non-known title.  The Worker cover must not survive
             * as the only result. */
            sim_http_status(500, "");
            sim_tick();
            if (!sim_request_has("Host: jiosaavn-api.uranophilelab.workers.dev")) {
                printf("host sim cover worker1 request FAILED\n");
                return 1;
            }
            sim_http_json(cover_json);
            sim_tick();
            if (!sim_request_has("Host: unofficial-jiosaavn-api.shreejaybhay26.workers.dev")) {
                printf("host sim cover worker2 retry FAILED\n");
                return 1;
            }
            sim_http_status(500, "");
            sim_tick();
            if (!sim_request_has("Host: saavn.sumit.co")) {
                printf("host sim cover sumit retry FAILED\n");
                return 1;
            }
            sim_http_status(500, "");
            sim_tick();
            if (sim_app_list_count() != 0 || sim_app_list_more()) {
                printf("host sim cover leak FAILED count=%d more=%d status=%s\n",
                       sim_app_list_count(), sim_app_list_more(),
                       sim_app_status());
                return 1;
            }
            printf("host sim Worker zero-play cover rejected OK\n");
            return 0;
        }
        if (search_album || search_auto) {
            int k, count, has_lno = 0, has_kyrie = 0, has_geek = 0;
            const char *fixture = read_album_verify_json();
            if (!fixture[0]) {
                printf("host sim album verify fixture missing\n");
                return 1;
            }
            if (search_auto) {
                const char *auto_body = read_autocomplete_json();
                if (!auto_body[0]) {
                    printf("host sim autocomplete fixture missing\n");
                    return 1;
                }
                sim_http_json("{\"total\":0,\"start\":0,\"results\":[]}");
                sim_tick();
                if (!sim_request_has("__call=autocomplete.get") ||
                    !sim_request_has("Host: www.jiosaavn.com") ||
                    !sim_request_has("query=deathnote")) {
                    printf("host sim autocomplete request FAILED\n");
                    return 1;
                }
                sim_http_json(auto_body);
                sim_tick();
                if (!sim_request_has("__call=search.getResults") ||
                    !sim_request_has("Host: www.jiosaavn.com") ||
                    !sim_request_has("q=DEATH+NOTE")) {
                    printf("host sim corrected official search FAILED\n");
                    return 1;
                }
            }
            sim_http_json(fixture);
            sim_tick();
            count = sim_app_list_count();
            for (k = 0; k < count; k++) {
                const char *title = sim_app_track_title(k);
                if (!strcmp(title, "L no Theme"))
                    has_lno = 1;
                if (!strcmp(title, "Kyrie"))
                    has_kyrie = 1;
                if (!strcmp(sim_app_track_artist(k), "Geek Music"))
                    has_geek = 1;
                printf("host sim album row %d: %s / %s\n", k, title,
                       sim_app_track_artist(k));
            }
            if (count < 4 || strcmp(sim_app_track_title(0), "Death Note") ||
                strcmp(sim_app_track_artist(0), "Hideki Taniuchi") ||
                !has_lno || !has_kyrie || has_geek ||
                strcmp(sim_app_status(), "LOADED")) {
                printf("host sim album relevance/anchor FAILED count=%d status=%s\n",
                       count, sim_app_status());
                return 1;
            }
            printf("host sim %s OK count=%d\n",
                   search_auto ? "autocomplete official recovery" :
                                 "soundtrack relevance", count);
            return 0;
        }
        if (search_junk) {
            const char *junk = read_junk_json();
            const char *aj = read_autocomplete_junk_json();
            if (!junk[0] || !aj[0]) {
                printf("host sim junk fixtures missing\n");
                return 1;
            }
            sim_http_json(junk);
            sim_tick();
            if (!sim_request_has("__call=autocomplete.get") ||
                !sim_request_has("Host: www.jiosaavn.com") ||
                !sim_request_has("query=deathote")) {
                printf("host sim junk autocomplete request FAILED\n");
                return 1;
            }
            sim_http_json(aj);
            sim_tick();
            if (sim_app_list_count() != 0 || sim_http_pending() ||
                strcmp(sim_app_status(), "NO OFFICIAL MATCH") != 0) {
                printf("host sim junk rejection FAILED count=%d status=%s pending=%d\n",
                       sim_app_list_count(), sim_app_status(),
                       sim_http_pending());
                return 1;
            }
            printf("host sim unrelated typo rejection OK\n");
            return 0;
        }
        if (search_live) {
            int k;
            const char *p1 = read_official_json();
            const char *p2 = read_official_p2_json();
            if (!p1[0] || !p2[0]) {
                printf("host sim live pagination fixtures missing\n");
                return 1;
            }
            sim_http_json(p1);
            sim_tick();
            printf("host sim live page1 count=%d more=%d page=%d status=%s\n",
                   sim_app_list_count(), sim_app_list_more(),
                   sim_app_direct_page(), sim_app_status());
            sim_write_bmp("out/03b_search_results.bmp");
            if (sim_app_list_count() <= 0 || !sim_app_list_more() ||
                sim_app_direct_page() != 1) {
                printf("host sim live page1 check FAILED\n");
                return 1;
            }
            for (k = 0; k < 60; k++)
                sim_key(VM_KEY_EVENT_DOWN, VM_KEY_DOWN);
            sim_key(VM_KEY_EVENT_DOWN, VM_KEY_OK);
            if (!sim_request_has("Host: www.jiosaavn.com") ||
                !sim_request_has("&p=2")) {
                printf("host sim live page2 request FAILED\n");
                return 1;
            }
            sim_http_json(p2);
            sim_tick();
            printf("host sim live page2 count=%d more=%d page=%d status=%s\n",
                   sim_app_list_count(), sim_app_list_more(),
                   sim_app_direct_page(), sim_app_status());
            sim_write_bmp("out/03e_search_page2.bmp");
            printf("host sim live pagination OK\n");
            return 0;
        }
        if (search_more) {
            int k;
            if (!sim_request_has("Host: www.jiosaavn.com") ||
                !sim_request_has("q=neon")) {
                printf("host sim pagination official request FAILED\n");
                return 1;
            }
            sim_http_json(neon_page(1, 10, 0));
            sim_tick();
            if (sim_app_list_count() != 10 || !sim_app_list_more() ||
                sim_app_direct_page() != 1) {
                printf("host sim pagination page1 FAILED count=%d more=%d page=%d status=%s\n",
                       sim_app_list_count(), sim_app_list_more(),
                       sim_app_direct_page(), sim_app_status());
                return 1;
            }
            sim_write_bmp("out/03b_search_results.bmp");
            for (k = 0; k < 10; k++)
                sim_key(VM_KEY_EVENT_DOWN, VM_KEY_DOWN);
            sim_key(VM_KEY_EVENT_DOWN, VM_KEY_OK);
            if (!sim_request_has("Host: www.jiosaavn.com") ||
                !sim_request_has("&p=2")) {
                printf("host sim pagination page2 request FAILED\n");
                return 1;
            }
            /* A failed More request must keep page 1 and the selected row so
             * tapping OK again retries page 2 instead of skipping to 3. */
            sim_http_status(500, "");
            sim_tick();
            if (sim_app_list_count() != 10 || !sim_app_list_more() ||
                sim_app_direct_page() != 1) {
                printf("host sim pagination page2 error handling FAILED count=%d more=%d page=%d status=%s\n",
                       sim_app_list_count(), sim_app_list_more(),
                       sim_app_direct_page(), sim_app_status());
                return 1;
            }
            sim_key(VM_KEY_EVENT_DOWN, VM_KEY_OK);
            if (!sim_request_has("Host: www.jiosaavn.com") ||
                !sim_request_has("&p=2")) {
                printf("host sim pagination page2 retry request FAILED\n");
                return 1;
            }
            sim_http_json(neon_page(11, 19, 10));
            sim_tick();
            if (sim_app_list_count() != 19 || !sim_app_list_more() ||
                sim_app_direct_page() != 2) {
                printf("host sim pagination page2 FAILED count=%d more=%d page=%d status=%s\n",
                       sim_app_list_count(), sim_app_list_more(),
                       sim_app_direct_page(), sim_app_status());
                return 1;
            }
            sim_write_bmp("out/03e_search_page2.bmp");
            for (k = 0; k < 9; k++)
                sim_key(VM_KEY_EVENT_DOWN, VM_KEY_DOWN);
            sim_key(VM_KEY_EVENT_DOWN, VM_KEY_OK);
            if (!sim_request_has("Host: www.jiosaavn.com") ||
                !sim_request_has("&p=3")) {
                printf("host sim pagination page3 request FAILED\n");
                return 1;
            }
            sim_http_json(neon_page(20, 21, 0));
            sim_tick();
            if (sim_app_list_count() != 21 || sim_app_list_more() ||
                sim_app_direct_page() != 3) {
                printf("host sim pagination page3 FAILED count=%d more=%d page=%d status=%s\n",
                       sim_app_list_count(), sim_app_list_more(),
                       sim_app_direct_page(), sim_app_status());
                return 1;
            }
            sim_write_bmp("out/03f_search_page3.bmp");
            printf("host sim official pagination OK (21 rows, dedupe, end)\n");
            return 0;
        }
        if (search_more_worker) {
            int k;
            sim_http_status(500, "");
            sim_tick();
            if (!sim_request_has("Host: jiosaavn-api.uranophilelab.workers.dev") ||
                !sim_request_has("query=neon")) {
                printf("host sim worker pagination fallback request FAILED\n");
                return 1;
            }
            sim_http_json(neon_page(1, 8, 0));
            sim_tick();
            if (sim_app_list_count() != 8 || !sim_app_list_more() ||
                sim_app_direct_page() != 1) {
                printf("host sim worker pagination page1 FAILED count=%d more=%d page=%d status=%s\n",
                       sim_app_list_count(), sim_app_list_more(),
                       sim_app_direct_page(), sim_app_status());
                return 1;
            }
            sim_write_bmp("out/03b_search_results.bmp");
            for (k = 0; k < 8; k++)
                sim_key(VM_KEY_EVENT_DOWN, VM_KEY_DOWN);
            sim_key(VM_KEY_EVENT_DOWN, VM_KEY_OK);
            if (!sim_request_has("Host: jiosaavn-api.uranophilelab.workers.dev") ||
                !sim_request_has("page=2")) {
                printf("host sim worker pagination page2 request FAILED\n");
                return 1;
            }
            sim_http_json(neon_page(9, 15, 8));
            sim_tick();
            if (sim_app_list_count() != 15 || !sim_app_list_more() ||
                sim_app_direct_page() != 2) {
                printf("host sim worker pagination page2 FAILED count=%d more=%d page=%d status=%s\n",
                       sim_app_list_count(), sim_app_list_more(),
                       sim_app_direct_page(), sim_app_status());
                return 1;
            }
            sim_write_bmp("out/03e_search_queue_page2.bmp");
            printf("host sim Worker pagination OK (15 rows, dedupe)\n");
            return 0;
        }
        if (search_fallback) {
            /* Generic title: official transport fails, so the plain-HTTP
             * Worker fallback still supplies the list. */
            sim_http_status(500, "");
            sim_tick();
            if (!sim_request_has("Host: jiosaavn-api.uranophilelab.workers.dev")) {
                printf("host sim official-host fallback to Worker FAILED\n");
                return 1;
            }
            sim_http_json(DIRECT_JSON);
            sim_tick();
        } else if (search_des) {
            sim_http_json(DES_JSON);
            sim_tick();
            if (sim_app_list_count() != 1 ||
                strcmp(sim_app_track_title(0), "Blinding Lights") ||
                strcmp(sim_app_track_artist(0), "The Weeknd") ||
                !strstr(sim_app_track_url(0),
                        "aac.saavncdn.com/396/eca27e31e93211051fa0de18160ea825_") ||
                strcmp(sim_app_status(), "LOADED") != 0) {
                printf("host sim official DES decrypt FAILED count=%d status=%s url=%s\n",
                       sim_app_list_count(), sim_app_status(),
                       sim_app_track_url(0));
                return 1;
            }
            printf("host sim official DES media URL decrypt OK\n");
            return 0;
        } else if (search_known) {
            /* Known global title: if official HTTPS fails, never replace the
             * official recording with a Worker cover; show the embedded
             * official catalogue entry instead. */
            sim_http_status(500, "");
            sim_tick();
            if (sim_http_pending() ||
                sim_request_has("Host: jiosaavn-api.uranophilelab.workers.dev")) {
                printf("host sim cached official fallback FAILED\n");
                return 1;
            }
            if (strcmp(sim_app_status(), "OFFICIAL CACHE") != 0) {
                printf("host sim cached official status FAILED (%s)\n",
                       sim_app_status());
                return 1;
            }
            if (!strcmp(argc > 2 ? argv[2] : "shape of you", "blinding lights")) {
                if (sim_app_list_count() != 1 ||
                    strcmp(sim_app_track_title(0), "Blinding Lights") ||
                    strcmp(sim_app_track_artist(0), "The Weeknd") ||
                    sim_app_list_more()) {
                    printf("host sim Blinding Lights cache FAILED count=%d title=%s artist=%s\n",
                           sim_app_list_count(), sim_app_track_title(0),
                           sim_app_track_artist(0));
                    return 1;
                }
                printf("host sim Blinding Lights official cache OK\n");
            } else if (!strcmp(argc > 2 ? argv[2] : "", "the end of the world") ||
                       !strcmp(argc > 2 ? argv[2] : "", "end of the world")) {
                if (sim_app_list_count() != 2 ||
                    strcmp(sim_app_track_title(0), "The End of the World") ||
                    strcmp(sim_app_track_artist(0), "Sienna Spiro") ||
                    strcmp(sim_app_track_title(1), "The End of the World") ||
                    strcmp(sim_app_track_artist(1), "Skeeter Davis") ||
                    sim_app_list_more()) {
                    printf("host sim End of the World cache FAILED count=%d artists=%s/%s\n",
                           sim_app_list_count(), sim_app_track_artist(0),
                           sim_app_track_artist(1));
                    return 1;
                }
                printf("host sim End of the World official cache OK (2 versions)\n");
            } else if (!strcmp(argc > 2 ? argv[2] : "shape of you", "shape of you")) {
                if (sim_app_list_count() != 1 ||
                    strcmp(sim_app_track_title(0), "Shape of You") ||
                    strcmp(sim_app_track_artist(0), "Ed Sheeran")) {
                    printf("host sim Shape of You cache FAILED count=%d title=%s artist=%s\n",
                           sim_app_list_count(), sim_app_track_title(0),
                           sim_app_track_artist(0));
                    return 1;
                }
                printf("host sim Shape of You official cache OK\n");
            } else if (!strcmp(argc > 2 ? argv[2] : "", "believer")) {
                if (sim_app_list_count() != 1 ||
                    strcmp(sim_app_track_title(0), "Believer") ||
                    strcmp(sim_app_track_artist(0), "Imagine Dragons")) {
                    printf("host sim Believer cache FAILED count=%d title=%s artist=%s\n",
                           sim_app_list_count(), sim_app_track_title(0),
                           sim_app_track_artist(0));
                    return 1;
                }
                printf("host sim Believer official cache OK\n");
            } else if (!strcmp(argc > 2 ? argv[2] : "", "in the end") ||
                       !strcmp(argc > 2 ? argv[2] : "", "intheend")) {
                if (sim_app_list_count() != 1 ||
                    strcmp(sim_app_track_title(0), "In the End") ||
                    strcmp(sim_app_track_artist(0), "Linkin Park") ||
                    sim_app_list_more()) {
                    printf("host sim In the End cache FAILED count=%d title=%s artist=%s\n",
                           sim_app_list_count(), sim_app_track_title(0),
                           sim_app_track_artist(0));
                    return 1;
                }
                printf("host sim In the End official cache OK\n");
            } else if (!strcmp(argc > 2 ? argv[2] : "", "billie jean") ||
                       !strcmp(argc > 2 ? argv[2] : "", "billiejean")) {
                if (sim_app_list_count() != 1 ||
                    strcmp(sim_app_track_title(0), "Billie Jean") ||
                    strcmp(sim_app_track_artist(0), "Michael Jackson") ||
                    sim_app_list_more()) {
                    printf("host sim Billie Jean cache FAILED count=%d title=%s artist=%s\n",
                           sim_app_list_count(), sim_app_track_title(0),
                           sim_app_track_artist(0));
                    return 1;
                }
                printf("host sim Billie Jean official cache OK\n");
            } else {
                printf("host sim unknown searchknown query FAILED: %s\n",
                       argc > 2 ? argv[2] : "");
                return 1;
            }
        } else {
            sim_http_json(search_real ? read_real_json() :
                          read_official_json());
            sim_tick();
        }
        sim_write_bmp("out/03b_search_results.bmp");
        if (search_https || search_test) {
            if (!sim_request_has("Host: www.jiosaavn.com")) {
                printf("host sim official response request lost\n");
                return 1;
            }
        }
        sim_key(VM_KEY_EVENT_DOWN, VM_KEY_OK);
        sim_write_bmp("out/03c_search_track.bmp");
        if (search_diag) {
            int k;
            /* Track -> results -> Search -> Home; Home selection is Search
             * (1), so four Downs reach Settings (5). */
            const char *q = argc > 2 ? argv[2] : "shape of you";
            sim_key(VM_KEY_EVENT_DOWN, VM_KEY_RIGHT_SOFTKEY);
            sim_key(VM_KEY_EVENT_DOWN, VM_KEY_RIGHT_SOFTKEY);
            /* On Search, Backspace removes one query character at a time. */
            for (k = 0; k < (int)strlen(q) + 1; k++)
                sim_key(VM_KEY_EVENT_DOWN, VM_KEY_RIGHT_SOFTKEY);
            for (k = 0; k < 4; k++)
                sim_key(VM_KEY_EVENT_DOWN, VM_KEY_DOWN);
            sim_key(VM_KEY_EVENT_DOWN, VM_KEY_OK);
            sim_write_bmp("out/03d_search_settings.bmp");
        }
        printf("host sim search mode OK count=%d status=%s\n",
               sim_app_list_count(), sim_app_status());
        return 0;
    }

    if (direct && stream_test) {
        int len = load_stream_fixture();
        int i;

        if (len <= 0) {
            printf("host sim stream fixture missing\n");
            return 1;
        }
        /* We are on the Track screen.  Play starts a throttled download of
         * a real 30s 96kbps JioSaavn MP4 at 4 KB/s (~90s total). */
        sim_key(VM_KEY_EVENT_DOWN, VM_KEY_LEFT_SOFTKEY);
        sim_http_throttle(32768);
        sim_http_stream(stream_fixture, len);
        sim_audio_auto_end(1);
        sim_audio_reset_counts();
        for (i = 0; i < 122; i++) {
            sim_audio_advance(500);
            sim_tick();
            if (i == 39)
                sim_write_bmp("out/20_stream_20s.bmp");
            if (i == 46)
                sim_write_bmp("out/21_stream_23s.bmp");
            if (i == 95)
                sim_write_bmp("out/22_stream_48s.bmp");
            if (i == 106)
                sim_write_bmp("out/23_stream_53s.bmp");
        }
        {
            struct stat st;
            long got = (stat("out/fs/SPOTTMP.3gp", &st) == 0) ? (long)st.st_size : -1;
            printf("host sim stream mode: %d AAC chunks, %d file plays, tmp=%ld/%d\n",
                   sim_aac_chunks(), sim_file_plays(), got, len);
            if (got != len || sim_aac_chunks() < 3 || sim_file_plays() != 0) {
                printf("host sim stream mode FAILED\n");
                return 1;
            }
        }
        sim_key(VM_KEY_EVENT_DOWN, VM_KEY_NUM0);
        sim_tick();
        sim_write_bmp("out/24_stream_stopped.bmp");
        printf("host sim stream mode OK\n");
        return 0;
    }

    if (direct && download_test) {
        static const unsigned char m4a[] = {
            'I','D','3',4,0,0,0,0,0,0,0,0,0,0,0,0,
            0xFF,0xFB,0x90,0x64,0,0,0,0,0,0,0,0,0,0,0,0
        };
        int i;

        sim_key(VM_KEY_EVENT_DOWN, VM_KEY_NUM2);
        sim_http_stream(m4a, (int)sizeof(m4a));
        for (i = 0; i < 24; i++) sim_tick();
        sim_write_bmp("out/04_track_download.bmp");

        /* Track -> list -> home, then My Music -> Downloads. */
        sim_key(VM_KEY_EVENT_DOWN, VM_KEY_RIGHT_SOFTKEY);
        sim_key(VM_KEY_EVENT_DOWN, VM_KEY_RIGHT_SOFTKEY);
        sim_key(VM_KEY_EVENT_DOWN, VM_KEY_DOWN);
        sim_key(VM_KEY_EVENT_DOWN, VM_KEY_DOWN);
        sim_key(VM_KEY_EVENT_DOWN, VM_KEY_OK);
        sim_key(VM_KEY_EVENT_DOWN, VM_KEY_DOWN);
        sim_key(VM_KEY_EVENT_DOWN, VM_KEY_DOWN);
        sim_key(VM_KEY_EVENT_DOWN, VM_KEY_OK);
        sim_write_bmp("out/05_downloads.bmp");

        sim_key(VM_KEY_EVENT_DOWN, VM_KEY_LEFT_SOFTKEY);
        sim_write_bmp("out/06_download_now.bmp");
        printf("host sim download mode OK, count stored\n");
        return 0;
    }

    if (direct) {
        static const unsigned char m4a[] = {
            'I','D','3',4,0,0,0,0,0,0,0,0,0,0,0,0,
            0xFF,0xFB,0x90,0x64,0,0,0,0,0,0,0,0,0,0,0,0
        };
        int i;
        sim_key(VM_KEY_EVENT_DOWN, VM_KEY_LEFT_SOFTKEY);
        sim_http_stream(m4a, (int)sizeof(m4a));
        for (i = 0; i < 24; i++) sim_tick();
        sim_write_bmp("out/04_direct_now.bmp");
        printf("host sim direct mode OK\n");
        return 0;
    }

    if (!server) {
        /* Play the embedded demo track */
        sim_key(VM_KEY_EVENT_DOWN, VM_KEY_LEFT_SOFTKEY);
        sim_write_bmp("out/04_now.bmp");
        sim_audio_advance(5000);
        sim_tick();
        sim_write_bmp("out/05_now_progress.bmp");
        sim_key(VM_KEY_EVENT_DOWN, VM_KEY_RIGHT_SOFTKEY);
    } else {
        static const unsigned char mp3[] = {
            'I','D','3',4,0,0,0,0,0,0,0,0,0,0,0,0,
            0xFF,0xFB,0x90,0x64,0,0,0,0,0,0,0,0,0,0,0,0
        };
        sim_key(VM_KEY_EVENT_DOWN, VM_KEY_LEFT_SOFTKEY);
        sim_http_stream(mp3, (int)sizeof(mp3));
        {
            int i;
            for (i = 0; i < 24; i++) sim_tick();
        }
        sim_write_bmp("out/04_server_now.bmp");
        sim_key(VM_KEY_EVENT_DOWN, VM_KEY_RIGHT_SOFTKEY);
    }

    /* Back to home */
    sim_key(VM_KEY_EVENT_DOWN, VM_KEY_RIGHT_SOFTKEY);
    sim_key(VM_KEY_EVENT_DOWN, VM_KEY_RIGHT_SOFTKEY);

    /* Search: home item 1 */
    sim_key(VM_KEY_EVENT_DOWN, VM_KEY_DOWN);
    sim_key(VM_KEY_EVENT_DOWN, VM_KEY_OK);
    sim_key(VM_KEY_EVENT_DOWN, VM_KEY_NUM6);
    sim_key(VM_KEY_EVENT_DOWN, VM_KEY_NUM6);
    sim_tick_ms(1100);
    sim_key(VM_KEY_EVENT_DOWN, VM_KEY_NUM3);
    sim_key(VM_KEY_EVENT_DOWN, VM_KEY_NUM3);
    sim_tick_ms(1100);
    sim_key(VM_KEY_EVENT_DOWN, VM_KEY_NUM6);
    sim_key(VM_KEY_EVENT_DOWN, VM_KEY_NUM6);
    sim_key(VM_KEY_EVENT_DOWN, VM_KEY_NUM6);
    sim_tick_ms(1100);
    sim_key(VM_KEY_EVENT_DOWN, VM_KEY_NUM6);
    sim_key(VM_KEY_EVENT_DOWN, VM_KEY_NUM6);
    sim_write_bmp("out/06_search.bmp");
    sim_key(VM_KEY_EVENT_DOWN, VM_KEY_LEFT_SOFTKEY);
    if (server) sim_http_json(SEARCH_JSON);
    sim_tick();
    sim_write_bmp("out/07_results.bmp");

    sim_key(VM_KEY_EVENT_DOWN, VM_KEY_OK);
    sim_write_bmp("out/08_track2.bmp");
    sim_key(VM_KEY_EVENT_DOWN, VM_KEY_NUM1);
    sim_write_bmp("out/09_saved.bmp");

    /* Back to home: track -> results -> search, clear query, then home */
    sim_key(VM_KEY_EVENT_DOWN, VM_KEY_RIGHT_SOFTKEY);
    sim_key(VM_KEY_EVENT_DOWN, VM_KEY_RIGHT_SOFTKEY);
    sim_key(VM_KEY_EVENT_DOWN, VM_KEY_RIGHT_SOFTKEY);
    sim_key(VM_KEY_EVENT_DOWN, VM_KEY_RIGHT_SOFTKEY);
    sim_key(VM_KEY_EVENT_DOWN, VM_KEY_RIGHT_SOFTKEY);
    sim_key(VM_KEY_EVENT_DOWN, VM_KEY_RIGHT_SOFTKEY);
    sim_key(VM_KEY_EVENT_DOWN, VM_KEY_RIGHT_SOFTKEY);

    /* Settings: home item 5 */
    sim_key(VM_KEY_EVENT_DOWN, VM_KEY_DOWN);
    sim_key(VM_KEY_EVENT_DOWN, VM_KEY_DOWN);
    sim_key(VM_KEY_EVENT_DOWN, VM_KEY_DOWN);
    sim_key(VM_KEY_EVENT_DOWN, VM_KEY_DOWN);
    sim_key(VM_KEY_EVENT_DOWN, VM_KEY_OK);
    sim_write_bmp("out/10_settings.bmp");
    sim_key(VM_KEY_EVENT_DOWN, VM_KEY_OK);
    sim_write_bmp("out/11_settings_quality.bmp");
    sim_key(VM_KEY_EVENT_DOWN, VM_KEY_RIGHT_SOFTKEY);

    /* Favorites: home item 4 */
    sim_key(VM_KEY_EVENT_DOWN, VM_KEY_UP);
    sim_key(VM_KEY_EVENT_DOWN, VM_KEY_OK);
    sim_write_bmp("out/12_favorites.bmp");
    sim_key(VM_KEY_EVENT_DOWN, VM_KEY_OK);
    sim_write_bmp("out/13_fav_track.bmp");
    sim_key(VM_KEY_EVENT_DOWN, VM_KEY_LEFT_SOFTKEY);
    sim_write_bmp("out/14_fav_now.bmp");

    printf("host sim done, exit=%d\n", sim_exit_called());
    return 0;
}
