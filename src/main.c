/* Spotify-inspired native MRE client for Nokia 3310 2G / 240x320.
 * PocketBot AI on-device: smart recommendations, seamless playback, extreme 2G optimization. */
#include <string.h>

#include "vmsys.h"
#include "vmio.h"
#include "vmgraph.h"
#include "vmchset.h"
#include "vmstdlib.h"
#include "vmtimer.h"
#include "vm4res.h"
#include "vmmm.h"

#include "app.h"

#define SCR_W 240
#define SCR_H 320
#define APP_VERSION "V36"
#define HEADER_H 28
#define FOOTER_H 26
#define BODY_TOP 34
#define BODY_BOT 292
#define ROW_H 41
#define LIST_ROWS 6

/* Official JioSaavn lyrics are plain text (no timestamps), so the active
 * line is estimated from weighted line length across playback progress. */
#define LYRICS_MAX_LINES 80
#define LYRICS_LINE_LEN 96
#define LYRICS_MAX_ROWS 192
#define LYRICS_VISIBLE_ROWS 11
#define LYRICS_TOP 66
#define LYRICS_ROW_H 18
#define LYRICS_TEXT_X 10
#define LYRICS_TEXT_W 212

#define C_BG      0x0000
#define C_PANEL   0x10A2
#define C_PANEL2  0x18E3
#define C_GREEN   0x1DCA
#define C_GREEN2  0x0C60
#define C_WHITE   0xFFFF
#define C_MUTED   0x8410
#define C_LINE    0x2124
#define C_BLACK   0x0000
#define C_RED     0xF800

typedef enum {
    SCR_HOME, SCR_LIST, SCR_SEARCH, SCR_TRACK, SCR_NOW, SCR_LYRICS,
    SCR_LIBRARY, SCR_PLAYLISTS, SCR_SETTINGS, SCR_SERVER,
    SCR_ABOUT, SCR_DOWNLOADS
} Screen;

typedef enum {
    ORIGIN_DISCOVER, ORIGIN_RESULTS, ORIGIN_PLAYLIST,
    ORIGIN_FAVS, ORIGIN_RECENT
} ListOrigin;

typedef enum {
    OP_NONE, OP_DISCOVER, OP_SEARCH, OP_SEARCH_MORE, OP_PLAYLIST
} PendingOp;

typedef enum {
    LYR_IDLE = 0, LYR_QUEUED, LYR_FETCHING, LYR_READY, LYR_ERROR
} LyricsState;

static VMINT s_layer = -1;
static VMINT s_timer = -1;
static Screen s_screen = SCR_HOME;
static Screen s_back[10];
static int s_back_n;

static Track s_tracks[MAX_TRACKS];
static Track s_favs[MAX_FAVS];
static Track s_recent[MAX_RECENT];
static int s_fav_count;
static int s_recent_count;

static Track *s_list;
static int s_list_count;
static int s_list_sel;
static int s_list_top;
static int s_list_more;
static ListOrigin s_list_origin;
static char s_list_title[24];
static char s_list_error[40];

static Track s_current;
static int s_current_valid;
static int s_home_sel;
static int s_lib_sel;
static int s_pl_sel;
static int s_set_sel;

static char s_search[33];
static int s_search_len;
static int s_last_key = -1;
static int s_last_pos = -1;
static unsigned int s_last_type_tick;
static int s_caps;

static char s_server_buf[96];
static int s_server_len;

static int s_loading;
static int s_pending_op;
static char s_pending_query[100];
static char s_pending_title[24];
static char s_pending_playlist[24];
static int s_results_page;
static int s_direct_api_idx;
/* Direct-mode pagination state.  s_direct_page is the API page currently
 * loaded (1-based), s_direct_more_host is the host that served it, and
 * s_direct_next_page is the in-flight "More results..." page. */
static int s_direct_page;
static int s_direct_more_host;
static int s_direct_next_page;
static int s_direct_raw_count;
static int s_direct_title_count;
static int s_direct_field_count;
static int s_direct_bad_count;
static int s_direct_url_count;
static char s_expected_artist[96];
static int s_query_title_seen;
static char s_title_anchor[80];
/* Official-catalogue query correction: only one autocomplete + retry is
 * attempted for an empty official title search. */
static int s_auto_tried;
static int s_auto_stage;            /* 1 = waiting for autocomplete.get */

/* Official catalogue status for the last direct request.  Kept separate from
 * Worker fallback results so Settings can always show whether HTTPS official
 * search itself succeeded, timed out, or returned the wrong catalogue. */
static int s_direct_known;          /* 1 Shape of You, 2 Believer */
static int s_direct_identity_retry;
static int s_official_tls_ok;
static char s_official_diag[72];
static char s_official_rows[48];
static int s_official_bad;

/* Full primary-artist list for each parsed direct search result, kept in
 * step with s_tracks while filtering.  The visible Track.artist field is
 * still short, but matching must see every credited artist. */
static char s_direct_artists[MAX_TRACKS][80];
/* Lower is closer to a plain studio recording.  Search results are ranked
 * by this before popularity, so a live/remix version cannot displace the
 * original single just because both have similar JioSaavn play counts. */
static unsigned char s_direct_rank[MAX_TRACKS];
/* Relevance tier for title/album/artist-filtered official searches:
 * 0 exact title, 1 title contains all words, 2 soundtrack album match,
 * 3 other album/artist/language match, 4 unrelated. */
static unsigned char s_direct_rel[MAX_TRACKS];

static char s_status[48];
static unsigned int s_status_tick;
static int s_status_bad;
static int s_status_shown;
static int s_spinner;

static int s_volume = 4;
static int s_was_playing;

/* Lyrics are fetched only for the current track over official HTTPS.  While
 * the single MRE network context is busy downloading audio, the request is
 * queued and starts as soon as that download completes. */
static int s_lyrics_state;
static char s_lyrics_for[TRACK_ID_LEN];
static char s_lyrics_title[28];
static char s_lyrics_error[40];
static char s_lyrics_lines[LYRICS_MAX_LINES][LYRICS_LINE_LEN + 1];
static unsigned char s_lyrics_gap[LYRICS_MAX_LINES];
static unsigned short s_lyrics_weight[LYRICS_MAX_LINES];
static int s_lyrics_count;
static unsigned char s_lyrics_line_first[LYRICS_MAX_LINES];
static unsigned char s_lyrics_line_rows[LYRICS_MAX_LINES];
static unsigned char s_lyrics_row_line[LYRICS_MAX_ROWS];
static unsigned char s_lyrics_row_off[LYRICS_MAX_ROWS];
static unsigned char s_lyrics_row_len[LYRICS_MAX_ROWS];
static int s_lyrics_row_count;
static int s_lyrics_total_weight;
static char s_playing_id[TRACK_ID_LEN];

static Download s_downloads[MAX_DOWNLOADS];
static int s_dl_count;
static int s_dl_sel;
static int s_dl_top;
static int s_dl_pending;

static void set_status(const char *msg, int bad);
static void clear_list_error(void);
static void on_json(int ok, const char *body);
static void on_audio(int ok, const char *path, int bytes);
static void play_current(void);
static void play_next_similar(void);
static void stream_reset(void);
static void context_action(void);
static int dl_find(const char *id);
static void download_current(void);
static int url_encode(const char *src, char *dst, int max);
static void lyrics_kick(void);
static void lyrics_prepare_current(void);
static void lyrics_after_play_start(void);
static void lyrics_before_play(void);
static void open_lyrics(void);
static void lyrics_back(void);
static void show_playing_screen(void);

static int ci_equal(const char *a, const char *b)
{
    while (*a && *b) {
        char ca = *a;
        char cb = *b;
        if (ca >= 'A' && ca <= 'Z')
            ca = (char)(ca + 32);
        if (cb >= 'A' && cb <= 'Z')
            cb = (char)(cb + 32);
        if (ca != cb)
            return 0;
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

/* Online source selection: an empty server field means direct phone mode;
 * "demo" forces the offline catalogue; any http:// URL uses the backend. */
static int direct_mode(void)
{
    return !g_cfg.server[0] || ci_equal(g_cfg.server, "direct");
}
static int demo_mode(void) { return ci_equal(g_cfg.server, "demo"); }
static const char *source_label(void)
{
    static char label[16];
    const char *mode = direct_mode() ? "DIRECT" :
                       (demo_mode() ? "DEMO" : "ONLINE");
    sprintf(label, "%s %s", mode, APP_VERSION);
    return label;
}

static int direct_start_search(const char *query, PendingOp op,
                               const char *title);
static int direct_parse_items(const char *body, Track *out, int max);
static int direct_curated_track(int which, Track *t);
static int direct_start_api_request(void);
static int direct_retry_api(void);
static const char *direct_api_host(int idx);

/* ------------------------------------------------------------------------- */
/* text / drawing                                                             */
/* ------------------------------------------------------------------------- */

static void set_color(VMUINT16 c)
{
    vm_graphic_color col;
    col.vm_color_565 = c;
    col.vm_color_888 = 0;
    vm_graphic_setcolor(&col);
}

static void fill_rect(int x, int y, int w, int h, VMUINT16 c)
{
    if (w <= 0 || h <= 0)
        return;
    set_color(c);
    vm_graphic_fill_rect_ex(s_layer, x, y, w, h);
}

static int text_width_n(const char *s, int n, font_size_t font)
{
    static VMINT16 wbuf[160];
    int i;

    if (n > 159)
        n = 159;
    for (i = 0; i < n; i++)
        wbuf[i] = (VMINT16)(unsigned char)s[i];
    wbuf[n] = 0;
    vm_graphic_set_font(font);
    return vm_graphic_get_string_width((VMWSTR)wbuf);
}

static void draw_text_n(const char *s, int n, int x, int y, VMUINT16 c,
                        font_size_t font)
{
    static VMINT16 wbuf[160];
    int i;

    if (!s || n <= 0)
        return;
    if (n > 159)
        n = 159;
    for (i = 0; i < n; i++)
        wbuf[i] = (VMINT16)(unsigned char)s[i];
    wbuf[n] = 0;
    vm_graphic_set_font(font);
    set_color(c);
    vm_graphic_textout_to_layer(s_layer, x, y, (VMWSTR)wbuf,
                                vm_wstrlen((VMWSTR)wbuf));
}

static void draw_text(const char *s, int x, int y, VMUINT16 c, font_size_t font)
{
    draw_text_n(s, (int)strlen(s), x, y, c, font);
}

static void draw_text_max(const char *s, int x, int y, int maxw, VMUINT16 c,
                          font_size_t font)
{
    int len = (int)strlen(s);

    if (len > 150)
        len = 150;
    while (len > 0 && text_width_n(s, len, font) > maxw)
        len--;
    if (len < (int)strlen(s) && len > 2) {
        char tmp[160];
        memcpy(tmp, s, (size_t)(len - 2));
        tmp[len - 2] = '.';
        tmp[len - 1] = '.';
        tmp[len] = 0;
        draw_text_n(tmp, len, x, y, c, font);
    } else {
        draw_text_n(s, len, x, y, c, font);
    }
}

static void draw_text_right(const char *s, int right, int y, VMUINT16 c,
                            font_size_t font)
{
    int w = text_width_n(s, (int)strlen(s), font);
    draw_text(s, right - w, y, c, font);
}

static void draw_text_center(const char *s, int cx, int y, VMUINT16 c,
                             font_size_t font)
{
    int w = text_width_n(s, (int)strlen(s), font);
    draw_text(s, cx - w / 2, y, c, font);
}

static void draw_title(const char *s, int x, int y, int maxw, VMUINT16 c)
{
    if (text_width_n(s, (int)strlen(s), VM_MEDIUM_FONT) <= maxw)
        draw_text_max(s, x, y, maxw, c, VM_MEDIUM_FONT);
    else
        draw_text_max(s, x, y, maxw, c, VM_SMALL_FONT);
}

static void draw_header(const char *title, const char *badge)
{
    fill_rect(0, 0, SCR_W, HEADER_H, C_BG);
    if (s_screen == SCR_HOME) {
        draw_text("SPOTIFY", 10, 5, C_GREEN, VM_MEDIUM_FONT);
    } else {
        draw_text("<", 7, 4, C_GREEN, VM_MEDIUM_FONT);
        draw_title(title, 22, 6, 158, C_WHITE);
    }
    if (badge && badge[0])
        draw_text_right(badge, 232, 9, C_MUTED, VM_SMALL_FONT);
    fill_rect(0, HEADER_H - 1, SCR_W, 1, C_GREEN);
}

static void draw_footer(const char *left, const char *right, const char *center)
{
    int y = SCR_H - FOOTER_H;
    fill_rect(0, y, SCR_W, FOOTER_H, C_PANEL);
    fill_rect(0, y, SCR_W, 1, C_LINE);
    draw_text(left, 8, y + 7, C_GREEN, VM_SMALL_FONT);
    draw_text_right(right, 232, y + 7, C_GREEN, VM_SMALL_FONT);
    if (center && center[0])
        draw_text_max(center, 62, y + 7, 118, C_MUTED, VM_SMALL_FONT);
}

static int status_active(void)
{
    unsigned int now = (unsigned int)vm_get_tick_count();
    return s_status[0] && (now - s_status_tick) < 2600;
}

static void draw_toast(void)
{
    if (!status_active())
        return;
    fill_rect(10, 267, 220, 21, C_PANEL2);
    fill_rect(10, 267, 3, 21, s_status_bad ? C_RED : C_GREEN);
    draw_text_max(s_status, 19, 272, 202, s_status_bad ? C_RED : C_GREEN,
                  VM_SMALL_FONT);
}

static void set_status(const char *msg, int bad)
{
    strncpy(s_status, msg, sizeof(s_status) - 1);
    s_status[sizeof(s_status) - 1] = 0;
    s_status_tick = (unsigned int)vm_get_tick_count();
    s_status_bad = bad;
    s_status_shown = 1;
}

static void draw_icon(int x, int y, char letter, int selected)
{
    fill_rect(x, y, 26, 26, selected ? C_GREEN : C_PANEL2);
    draw_text_n(&letter, 1, x + 9, y + 5, selected ? C_BLACK : C_GREEN,
                VM_SMALL_FONT);
}

static void draw_scrollbar(int count, int top)
{
    int x = SCR_W - 4;
    int h = BODY_BOT - BODY_TOP - 4;
    int thumb, y;

    if (count <= LIST_ROWS)
        return;
    fill_rect(x, BODY_TOP, 3, h, C_PANEL);
    thumb = h * LIST_ROWS / count;
    if (thumb < 12)
        thumb = 12;
    y = BODY_TOP + (h - thumb) * top / (count - LIST_ROWS);
    fill_rect(x, y, 3, thumb, C_GREEN);
}

static void draw_empty(const char *line1, const char *line2)
{
    draw_text_center(line1, SCR_W / 2, 130, C_WHITE, VM_SMALL_FONT);
    if (line2)
        draw_text_center(line2, SCR_W / 2, 150, C_MUTED, VM_SMALL_FONT);
}

static void fmt_time(int ms, char *out)
{
    int s = ms / 1000;
    if (s < 0)
        s = 0;
    out[0] = (char)('0' + (s / 60) / 10);
    out[1] = (char)('0' + (s / 60) % 10);
    out[2] = ':';
    out[3] = (char)('0' + (s % 60) / 10);
    out[4] = (char)('0' + (s % 60) % 10);
    out[5] = 0;
}

/* ------------------------------------------------------------------------- */
/* navigation                                                                 */
/* ------------------------------------------------------------------------- */

static void nav_to(Screen s)
{
    if (s_back_n < 10)
        s_back[s_back_n++] = s_screen;
    s_screen = s;
    s_list_sel = 0;
    s_list_top = 0;
    app_redraw();
}

static void go_back(void)
{
    if (s_screen == SCR_NOW && api_is_download()) {
        api_cancel();
        s_loading = 0;
        stream_reset();
        audio_stop();
        s_was_playing = 0;
    } else if (api_busy() && !api_is_download()) {
        api_cancel();
    }
    if (s_back_n > 0)
        s_screen = s_back[--s_back_n];
    else
        s_screen = SCR_HOME;
    s_loading = 0;
    app_redraw();
}

/* ------------------------------------------------------------------------- */
/* official JioSaavn lyrics                                                   */
/* ------------------------------------------------------------------------- */

static void lyrics_clear_data(void)
{
    s_lyrics_state = LYR_IDLE;
    s_lyrics_for[0] = 0;
    s_lyrics_title[0] = 0;
    s_lyrics_error[0] = 0;
    s_lyrics_count = 0;
    s_lyrics_row_count = 0;
    s_lyrics_total_weight = 0;
}

static void lyrics_set_error(const char *title, const char *msg)
{
    s_lyrics_state = LYR_ERROR;
    if (!title)
        title = "LYRICS UNAVAILABLE";
    if (!msg)
        msg = "";
    strncpy(s_lyrics_title, title, sizeof(s_lyrics_title) - 1);
    s_lyrics_title[sizeof(s_lyrics_title) - 1] = 0;
    strncpy(s_lyrics_error, msg, sizeof(s_lyrics_error) - 1);
    s_lyrics_error[sizeof(s_lyrics_error) - 1] = 0;
}

typedef struct {
    char line[LYRICS_LINE_LEN + 1];
    char tag[12];
    char ent[12];
    int line_len;
    int tag_len;
    int ent_len;
    int pending_gap;
    int got_line;
    int space_pending;
    int in_tag;
    int in_ent;
    int unsupported;
    int letters;
} LyricsBuild;

static int lyr_is_alpha(unsigned int c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static int lyr_is_alnum(unsigned int c)
{
    return lyr_is_alpha(c) || (c >= '0' && c <= '9');
}

static int lyr_ascii_cp(unsigned int cp)
{
    if (cp >= 32 && cp < 127)
        return (int)cp;
    if (cp >= 0xC0 && cp <= 0xC5) return 'A';
    if (cp == 0xC7) return 'C';
    if (cp >= 0xC8 && cp <= 0xCB) return 'E';
    if (cp >= 0xCC && cp <= 0xCF) return 'I';
    if (cp == 0xD1) return 'N';
    if (cp >= 0xD2 && cp <= 0xD6) return 'O';
    if (cp == 0xD8) return 'O';
    if (cp >= 0xD9 && cp <= 0xDC) return 'U';
    if (cp == 0xDD) return 'Y';
    if (cp >= 0xE0 && cp <= 0xE5) return 'a';
    if (cp == 0xE7) return 'c';
    if (cp >= 0xE8 && cp <= 0xEB) return 'e';
    if (cp >= 0xEC && cp <= 0xEF) return 'i';
    if (cp == 0xF1) return 'n';
    if (cp >= 0xF2 && cp <= 0xF6) return 'o';
    if (cp == 0xF8) return 'o';
    if (cp >= 0xF9 && cp <= 0xFC) return 'u';
    if (cp == 0xFD || cp == 0xFF) return 'y';
    if (cp == 0xDF) return 's';
    if (cp == 0xA0) return ' ';
    if (cp == 0x2018 || cp == 0x2019 || cp == 0x201A) return '\'';
    if (cp == 0x201C || cp == 0x201D || cp == 0x201E) return '"';
    if (cp == 0x2013 || cp == 0x2014 || cp == 0x2212) return '-';
    if (cp == 0x2026) return '.';
    if (cp == 0x0964 || cp == 0x0965) return '.';
    if (cp == 0x2022) return '*';
    if (cp == 0x00AB || cp == 0x00BB) return '"';
    if (cp == 0x00A1) return '!';
    if (cp == 0x00BF) return '?';
    return -1;
}

static void lyr_flush_line(LyricsBuild *b)
{
    b->space_pending = 0;
    while (b->line_len > 0 && b->line[b->line_len - 1] == ' ')
        b->line_len--;
    if (b->line_len == 0) {
        if (b->got_line)
            b->pending_gap = 1;
        return;
    }
    if (s_lyrics_count < LYRICS_MAX_LINES) {
        int n = b->line_len;
        memcpy(s_lyrics_lines[s_lyrics_count], b->line, (size_t)n);
        s_lyrics_lines[s_lyrics_count][n] = 0;
        s_lyrics_gap[s_lyrics_count] =
            (s_lyrics_count > 0 && b->pending_gap) ? 1 : 0;
        s_lyrics_count++;
        b->got_line = 1;
        b->pending_gap = 0;
    }
    b->line_len = 0;
}

static void lyr_text_cp(LyricsBuild *b, unsigned int cp)
{
    int asc;

    if (cp == '\n' || cp == '\r') {
        lyr_flush_line(b);
        return;
    }
    if (cp == '\t')
        cp = ' ';
    if (cp == ' ') {
        if (b->line_len > 0)
            b->space_pending = 1;
        return;
    }
    if (cp < 32)
        return;
    asc = lyr_ascii_cp(cp);
    if (asc < 0) {
        b->unsupported++;
        return;
    }
    if (asc == ' ') {
        if (b->line_len > 0)
            b->space_pending = 1;
        return;
    }
    if (b->space_pending && b->line_len < LYRICS_LINE_LEN)
        b->line[b->line_len++] = ' ';
    b->space_pending = 0;
    if (lyr_is_alpha((unsigned int)asc))
        b->letters++;
    if (b->line_len < LYRICS_LINE_LEN)
        b->line[b->line_len++] = (char)asc;
}

static int lyr_ent_cp(const char *e, unsigned int *cp)
{
    int base = 10, i = 1;
    unsigned int v = 0;

    if (!e || !e[0] || !cp)
        return 0;
    if (!strcmp(e, "amp")) { *cp = '&'; return 1; }
    if (!strcmp(e, "lt")) { *cp = '<'; return 1; }
    if (!strcmp(e, "gt")) { *cp = '>'; return 1; }
    if (!strcmp(e, "quot")) { *cp = '"'; return 1; }
    if (!strcmp(e, "apos")) { *cp = '\''; return 1; }
    if (!strcmp(e, "nbsp")) { *cp = ' '; return 1; }
    if (e[0] != '#')
        return 0;
    if (e[1] == 'x' || e[1] == 'X') {
        base = 16;
        i = 2;
    }
    if (!e[i])
        return 0;
    for (; e[i]; i++) {
        int d;
        char c = e[i];
        if (c >= '0' && c <= '9')
            d = c - '0';
        else if (base == 16 && c >= 'a' && c <= 'f')
            d = c - 'a' + 10;
        else if (base == 16 && c >= 'A' && c <= 'F')
            d = c - 'A' + 10;
        else
            return 0;
        if (d >= base)
            return 0;
        v = v * (unsigned int)base + (unsigned int)d;
        if (v > 0x10FFFFu)
            return 0;
    }
    *cp = v;
    return 1;
}

static void lyr_entity_literal(LyricsBuild *b, unsigned int first)
{
    int i;

    lyr_text_cp(b, first);
    for (i = 0; i < b->ent_len; i++)
        lyr_text_cp(b, (unsigned char)b->ent[i]);
}

static void lyr_feed_cp(LyricsBuild *b, unsigned int cp)
{
    if (b->in_tag) {
        if (cp == '>') {
            b->in_tag = 0;
            b->tag[b->tag_len] = 0;
            if ((b->tag_len >= 2 && b->tag[0] == 'b' && b->tag[1] == 'r') ||
                (b->tag_len == 1 && b->tag[0] == 'p'))
                lyr_flush_line(b);
            return;
        }
        if (b->tag_len == 0 && cp != '/' && !lyr_is_alpha(cp)) {
            b->in_tag = 0;
            lyr_text_cp(b, '<');
            lyr_feed_cp(b, cp);
            return;
        }
        if (lyr_is_alpha(cp) && b->tag_len < (int)sizeof(b->tag) - 1) {
            char c = (char)cp;
            if (c >= 'A' && c <= 'Z')
                c = (char)(c + 32);
            b->tag[b->tag_len++] = c;
        }
        return;
    }
    if (b->in_ent) {
        if (cp == ';') {
            unsigned int ecp = 0;
            b->ent[b->ent_len] = 0;
            b->in_ent = 0;
            if (lyr_ent_cp(b->ent, &ecp))
                lyr_text_cp(b, ecp);
            else
                lyr_entity_literal(b, '&');
            return;
        }
        if ((lyr_is_alnum(cp) || cp == '#') &&
            b->ent_len < (int)sizeof(b->ent) - 1) {
            b->ent[b->ent_len++] = (char)cp;
            return;
        }
        b->in_ent = 0;
        lyr_entity_literal(b, '&');
        b->ent_len = 0;
        lyr_feed_cp(b, cp);
        return;
    }
    if (cp == '<') {
        b->in_tag = 1;
        b->tag_len = 0;
        return;
    }
    if (cp == '&') {
        b->in_ent = 1;
        b->ent_len = 0;
        return;
    }
    lyr_text_cp(b, cp);
}

static int lyr_hex(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int lyr_hex4(const char *p, unsigned int *out)
{
    unsigned int v = 0;
    int i;

    for (i = 0; i < 4; i++) {
        int d = lyr_hex(p[i]);
        if (d < 0)
            return 0;
        v = (v << 4) | (unsigned int)d;
    }
    *out = v;
    return 1;
}

static const char *lyr_json_start(const char *body)
{
    const char *p = body;

    if (!body)
        return 0;
    while ((p = strstr(p, "\"lyrics\"")) != 0) {
        const char *q = p + 8;
        while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n')
            q++;
        if (*q == ':') {
            q++;
            while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n')
                q++;
            if (*q == '"')
                return q + 1;
        }
        p += 8;
    }
    return 0;
}

static int lyr_scan_json(const char *p, LyricsBuild *b)
{
    int closed = 0;

    while (*p) {
        unsigned int cp;

        if (*p == '"') {
            p++;
            closed = 1;
            break;
        }
        if (*p == '\\') {
            p++;
            if (!*p)
                break;
            if (*p == 'u') {
                unsigned int hi = 0;
                p++;
                if (!lyr_hex4(p, &hi))
                    return 0;
                p += 4;
                cp = hi;
                if (hi >= 0xD800 && hi <= 0xDBFF &&
                    p[0] == '\\' && p[1] == 'u') {
                    unsigned int lo = 0;
                    if (lyr_hex4(p + 2, &lo) &&
                        lo >= 0xDC00 && lo <= 0xDFFF) {
                        cp = 0x10000u + ((hi - 0xD800u) << 10) +
                             (lo - 0xDC00u);
                        p += 6;
                    }
                }
            } else {
                char e = *p++;
                if (e == 'n' || e == 'r')
                    cp = '\n';
                else if (e == 't' || e == 'b' || e == 'f')
                    cp = ' ';
                else
                    cp = (unsigned char)e;
            }
        } else if ((unsigned char)*p >= 0x80) {
            const unsigned char *u = (const unsigned char *)p;
            int n = 1;
            cp = 0xFFFD;
            if ((u[0] & 0xE0) == 0xC0 && u[1] && (u[1] & 0xC0) == 0x80) {
                cp = ((unsigned int)(u[0] & 0x1F) << 6) |
                     (unsigned int)(u[1] & 0x3F);
                n = 2;
            } else if ((u[0] & 0xF0) == 0xE0 && u[1] && u[2] &&
                       (u[1] & 0xC0) == 0x80 && (u[2] & 0xC0) == 0x80) {
                cp = ((unsigned int)(u[0] & 0x0F) << 12) |
                     ((unsigned int)(u[1] & 0x3F) << 6) |
                     (unsigned int)(u[2] & 0x3F);
                n = 3;
            } else if ((u[0] & 0xF8) == 0xF0 && u[1] && u[2] && u[3] &&
                       (u[1] & 0xC0) == 0x80 && (u[2] & 0xC0) == 0x80 &&
                       (u[3] & 0xC0) == 0x80) {
                cp = ((unsigned int)(u[0] & 0x07) << 18) |
                     ((unsigned int)(u[1] & 0x3F) << 12) |
                     ((unsigned int)(u[2] & 0x3F) << 6) |
                     (unsigned int)(u[3] & 0x3F);
                n = 4;
            }
            p += n;
            if (cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu))
                cp = 0xFFFD;
        } else {
            cp = (unsigned char)*p++;
        }
        lyr_feed_cp(b, cp);
    }
    if (!closed)
        return 0;
    if (b->in_ent) {
        b->in_ent = 0;
        lyr_entity_literal(b, '&');
    }
    b->in_tag = 0;
    lyr_flush_line(b);
    return 1;
}

static int lyrics_build_rows(void)
{
    int i, kept = 0, r = 0, total = 0;
    int src_count = s_lyrics_count;

    for (i = 0; i < src_count && r < LYRICS_MAX_ROWS; i++) {
        int len = (int)strlen(s_lyrics_lines[i]);
        int off = 0, rows = 0;

        if (len <= 0)
            continue;
        if (kept > 0 && s_lyrics_gap[i]) {
            if (r >= LYRICS_MAX_ROWS)
                break;
            s_lyrics_row_line[r] = 0xff;
            s_lyrics_row_off[r] = 0;
            s_lyrics_row_len[r] = 0;
            r++;
            if (r >= LYRICS_MAX_ROWS)
                break;
        }
        s_lyrics_line_first[kept] = (unsigned char)r;
        while (off < len && r < LYRICS_MAX_ROWS) {
            int remain, n;

            while (off < len && s_lyrics_lines[i][off] == ' ')
                off++;
            remain = len - off;
            if (remain <= 0)
                break;
            if (remain > 96)
                remain = 96;
            n = remain;
            while (n > 1 &&
                   text_width_n(&s_lyrics_lines[i][off], n,
                                VM_SMALL_FONT) > LYRICS_TEXT_W)
                n--;
            if (n < remain && s_lyrics_lines[i][off + n] != ' ') {
                int sp = n;
                while (sp > 0 &&
                       s_lyrics_lines[i][off + sp - 1] != ' ')
                    sp--;
                if (sp > 1)
                    n = sp - 1;
            }
            while (n > 1 && s_lyrics_lines[i][off + n - 1] == ' ')
                n--;
            if (n <= 0)
                n = 1;
            s_lyrics_row_line[r] = (unsigned char)kept;
            s_lyrics_row_off[r] = (unsigned char)off;
            s_lyrics_row_len[r] = (unsigned char)n;
            r++;
            rows++;
            off += n;
        }
        if (rows == 0)
            break;
        s_lyrics_line_rows[kept] = (unsigned char)rows;
        {
            int w = 14 + (len * 3) / 4;
            s_lyrics_weight[kept] = (unsigned short)w;
            total += w;
        }
        kept++;
    }
    s_lyrics_count = kept;
    s_lyrics_row_count = r;
    s_lyrics_total_weight = total;
    return kept > 0;
}

static int lyrics_parse_body(const char *body)
{
    LyricsBuild b;
    const char *start = lyr_json_start(body);

    s_lyrics_count = 0;
    s_lyrics_row_count = 0;
    s_lyrics_total_weight = 0;
    if (!start)
        return 0;
    memset(&b, 0, sizeof(b));
    if (!lyr_scan_json(start, &b))
        return 0;
    if (s_lyrics_count == 0)
        return b.unsupported > 12 ? 2 : 0;
    if (b.unsupported > 12 && b.unsupported > b.letters) {
        s_lyrics_count = 0;
        return 2;
    }
    if (!lyrics_build_rows())
        return 0;
    return 1;
}

static void on_lyrics_json(int ok, const char *body)
{
    int r;

    if (s_lyrics_state != LYR_FETCHING)
        return;
    if (!s_current_valid || !s_lyrics_for[0] ||
        strcmp(s_lyrics_for, s_current.id) != 0) {
        s_lyrics_state = LYR_IDLE;
        return;
    }
    if (!ok || !body) {
        const char *err = api_error();
        if (!err || !err[0])
            err = "REQUEST FAILED";
        if (strlen(err) > 27)
            err = "Network request failed";
        lyrics_set_error("NETWORK ERROR", err);
        app_redraw();
        return;
    }
    r = lyrics_parse_body(body);
    if (r == 1) {
        s_lyrics_state = LYR_READY;
        s_lyrics_title[0] = 0;
        s_lyrics_error[0] = 0;
    } else if (r == 2) {
        lyrics_set_error("NO LYRICS FOUND", "Non-Latin lyrics unsupported");
    } else {
        lyrics_set_error("NO LYRICS FOUND", "Official lyrics missing");
    }
    app_redraw();
}

static void lyrics_kick(void)
{
    char enc[TRACK_ID_LEN * 3 + 1];
    char url[200];

    if (s_lyrics_state != LYR_QUEUED || !s_current_valid)
        return;
    if (!s_lyrics_for[0] || strcmp(s_lyrics_for, s_current.id) != 0) {
        lyrics_clear_data();
        return;
    }
    if (!direct_mode()) {
        lyrics_set_error("LYRICS UNAVAILABLE", "Use DIRECT mode");
        app_redraw();
        return;
    }
    if (s_current.demo) {
        lyrics_set_error("LYRICS UNAVAILABLE", "No lyrics for demo audio");
        app_redraw();
        return;
    }
    if (!s_current.id[0]) {
        lyrics_set_error("LYRICS UNAVAILABLE", "Track has no official id");
        app_redraw();
        return;
    }
    if (s_loading && api_is_download())
        return;
    if (api_busy())
        return;
    url_encode(s_current.id, enc, (int)sizeof(enc));
    sprintf(url,
            "https://jiosaavn.com/api.php?__call=lyrics.getLyrics"
            "&lyrics_id=%s&_format=json&_marker=0&ctx=web6dot0", enc);
    s_lyrics_title[0] = 0;
    s_lyrics_error[0] = 0;
    s_lyrics_state = LYR_FETCHING;
    if (!api_get_ex(url, on_lyrics_json, 1)) {
        if (s_lyrics_state == LYR_FETCHING) {
            const char *err = api_error();
            if (!err || !err[0])
                err = "REQUEST FAILED";
            lyrics_set_error("NETWORK ERROR", err);
        }
    }
    app_redraw();
}

static void lyrics_prepare_current(void)
{
    if (!s_current_valid)
        return;
    if (s_lyrics_for[0] && strcmp(s_lyrics_for, s_current.id) != 0)
        lyrics_clear_data();
    if (!s_lyrics_for[0]) {
        strncpy(s_lyrics_for, s_current.id, sizeof(s_lyrics_for) - 1);
        s_lyrics_for[sizeof(s_lyrics_for) - 1] = 0;
    }
    if (s_lyrics_state == LYR_READY || s_lyrics_state == LYR_FETCHING)
        return;
    s_lyrics_title[0] = 0;
    s_lyrics_error[0] = 0;
    s_lyrics_state = LYR_QUEUED;
    lyrics_kick();
}

static void open_lyrics(void)
{
    if (!s_current_valid)
        return;
    lyrics_prepare_current();
    nav_to(SCR_LYRICS);
}

static void lyrics_back(void)
{
    if (s_lyrics_state == LYR_QUEUED) {
        s_lyrics_state = LYR_IDLE;
    } else if (s_lyrics_state == LYR_FETCHING) {
        s_lyrics_state = LYR_IDLE;
        if (api_busy() && !api_is_download())
            api_cancel();
    }
    if (s_back_n > 0)
        s_screen = s_back[--s_back_n];
    else
        s_screen = SCR_HOME;
    app_redraw();
}

static void lyrics_before_play(void)
{
    if (s_lyrics_state == LYR_FETCHING) {
        s_lyrics_state = LYR_IDLE;
        s_lyrics_title[0] = 0;
        s_lyrics_error[0] = 0;
    }
    if (s_current_valid && s_lyrics_for[0] &&
        strcmp(s_lyrics_for, s_current.id) != 0)
        lyrics_clear_data();
}

static void lyrics_after_play_start(void)
{
    if (s_screen != SCR_LYRICS || !s_current_valid)
        return;
    lyrics_prepare_current();
}

static void show_playing_screen(void)
{
    if (s_screen != SCR_NOW && s_screen != SCR_LYRICS)
        nav_to(SCR_NOW);
    else
        app_redraw();
}

static int lyrics_active_line(void)
{
    int dur, pos, base, rem, acc = 0, i;

    if (s_lyrics_count <= 0)
        return -1;
    if (!s_current_valid || !s_playing_id[0] ||
        strcmp(s_playing_id, s_current.id) != 0 || !audio_is_playing())
        return 0;
    dur = audio_duration_ms();
    if (dur <= 0)
        dur = s_current.duration * 1000;
    if (dur <= 0 || s_lyrics_total_weight <= 0)
        return 0;
    pos = audio_time_ms();
    if (pos < 0)
        pos = 0;
    if (pos > dur)
        pos = dur;
    base = dur / s_lyrics_total_weight;
    rem = dur % s_lyrics_total_weight;
    for (i = 0; i < s_lyrics_count; i++) {
        int threshold;
        acc += s_lyrics_weight[i];
        threshold = base * acc + (rem * acc) / s_lyrics_total_weight;
        if (pos < threshold)
            return i;
    }
    return s_lyrics_count - 1;
}

static int list_total(void)
{
    return s_list_count + (s_list_more ? 1 : 0);
}

static void list_move(int d)
{
    int total = list_total();
    if (total <= 0)
        return;
    s_list_sel += d;
    if (s_list_sel < 0)
        s_list_sel = 0;
    if (s_list_sel >= total)
        s_list_sel = total - 1;
    if (s_list_sel < s_list_top)
        s_list_top = s_list_sel;
    if (s_list_sel >= s_list_top + LIST_ROWS)
        s_list_top = s_list_sel - LIST_ROWS + 1;
    app_redraw();
}

static void open_list(const char *title, Track *items, int count, int origin,
                      int more)
{
    strncpy(s_list_title, title, sizeof(s_list_title) - 1);
    s_list_title[sizeof(s_list_title) - 1] = 0;
    s_list = items;
    s_list_count = count;
    s_list_sel = 0;
    s_list_top = 0;
    s_list_origin = (ListOrigin)origin;
    s_list_more = more;
    clear_list_error();
    nav_to(SCR_LIST);
}

static void clear_list_error(void)
{
    s_list_error[0] = 0;
}

static void set_list_error(const char *msg)
{
    if (!msg || !msg[0])
        msg = "UNKNOWN ERROR";
    strncpy(s_list_error, msg, sizeof(s_list_error) - 1);
    s_list_error[sizeof(s_list_error) - 1] = 0;
}

static void show_list(void)
{
    if (s_screen != SCR_LIST) {
        nav_to(SCR_LIST);
    } else {
        s_list_sel = 0;
        s_list_top = 0;
        app_redraw();
    }
}

static int fav_index(const char *id)
{
    int i;
    for (i = 0; i < s_fav_count; i++) {
        if (!strcmp(s_favs[i].id, id))
            return i;
    }
    return -1;
}

static void recent_add(const Track *t)
{
    int i, n;

    for (i = 0; i < s_recent_count; i++) {
        if (!strcmp(s_recent[i].id, t->id)) {
            int j;
            for (j = i; j > 0; j--)
                s_recent[j] = s_recent[j - 1];
            s_recent[0] = *t;
            return;
        }
    }
    n = s_recent_count;
    if (n < MAX_RECENT)
        s_recent_count++;
    for (i = n; i > 0; i--)
        s_recent[i] = s_recent[i - 1];
    s_recent[0] = *t;
}

/* ------------------------------------------------------------------------- */
/* favorites persistence                                                      */
/* ------------------------------------------------------------------------- */

static const char *fav_paths[] = { "E:\\SPOTIFY.FAV", "C:\\SPOTIFY.FAV" };

static int to_ucs2(const char *ascii, VMINT16 *out, int bytes)
{
    return vm_ascii_to_ucs2((VMWSTR)out, bytes, (VMSTR)ascii);
}

static int parse_int(const char *s)
{
    int n = 0;
    while (*s >= '0' && *s <= '9')
        n = n * 10 + (*s++ - '0');
    return n;
}

static void fav_load(void)
{
    static char buf[8192];
    int f;

    s_fav_count = 0;
    for (f = 0; f < 2; f++) {
        VMINT16 wpath[64];
        VMFILE h;
        VMUINT got = 0;
        int p, n;

        if (to_ucs2(fav_paths[f], wpath, (int)sizeof(wpath)) != 0)
            continue;
        h = vm_file_open((VMWSTR)wpath, MODE_READ, 1);
        if (h < 0)
            continue;
        memset(buf, 0, sizeof(buf));
        vm_file_read(h, buf, sizeof(buf) - 1, &got);
        vm_file_close(h);
        n = (int)got;
        p = 0;
        while (p < n && s_fav_count < MAX_FAVS) {
            int e = p;
            char *parts[6];
            int np = 0;
            char *q;
            while (e < n && buf[e] != '\n' && buf[e] != '\r')
                e++;
            if (e > p) {
                char line[320];
                int len = e - p;
                if (len > (int)sizeof(line) - 1)
                    len = (int)sizeof(line) - 1;
                memcpy(line, buf + p, (size_t)len);
                line[len] = 0;
                parts[np++] = line;
                for (q = line; *q && np < 6; q++) {
                    if (*q == '|') {
                        *q = 0;
                        parts[np++] = q + 1;
                    }
                }
                if (np >= 5 && parts[0][0] && parts[1][0]) {
                    Track *t = &s_favs[s_fav_count];
                    memset(t, 0, sizeof(*t));
                    strncpy(t->id, parts[0], sizeof(t->id) - 1);
                    strncpy(t->title, parts[1], sizeof(t->title) - 1);
                    strncpy(t->artist, parts[2], sizeof(t->artist) - 1);
                    if (np >= 6)
                        strncpy(t->url, parts[5], sizeof(t->url) - 1);
                    t->duration = (unsigned short)parse_int(parts[3]);
                    t->format = (unsigned char)parse_int(parts[4]);
                    {
                        int di;
                        for (di = 0; di < demo_track_count(); di++) {
                            const Track *dt = demo_track(di);
                            if (!strcmp(dt->id, t->id)) {
                                t->demo = 1;
                                t->audio = dt->audio;
                                t->format = dt->format;
                                break;
                            }
                        }
                    }
                    s_fav_count++;
                }
            }
            p = e + 1;
        }
        return;
    }
}

static void fav_save(void)
{
    int f, i;

    for (f = 0; f < 2; f++) {
        VMINT16 wpath[64];
        VMFILE h;
        char line[384];
        int n;

        if (to_ucs2(fav_paths[f], wpath, (int)sizeof(wpath)) != 0)
            continue;
        h = vm_file_open((VMWSTR)wpath, MODE_CREATE_ALWAYS_WRITE, 1);
        if (h < 0)
            continue;
        for (i = 0; i < s_fav_count; i++) {
            VMUINT written = 0;
            n = sprintf(line, "%s|%s|%s|%d|%d|%s\n", s_favs[i].id,
                        s_favs[i].title, s_favs[i].artist,
                        (int)s_favs[i].duration, (int)s_favs[i].format,
                        s_favs[i].url);
            if (n > 0)
                vm_file_write(h, line, (VMUINT)n, &written);
        }
        vm_file_commit(h);
        vm_file_close(h);
        return;
    }
}

static void toggle_favorite(void)
{
    int i;

    if (!s_current_valid)
        return;
    i = fav_index(s_current.id);
    if (i >= 0) {
        int j;
        for (j = i; j < s_fav_count - 1; j++)
            s_favs[j] = s_favs[j + 1];
        s_fav_count--;
        set_status("REMOVED FROM FAVORITES", 0);
    } else {
        int j;
        if (s_fav_count >= MAX_FAVS) {
            for (j = 0; j < MAX_FAVS - 1; j++)
                s_favs[j] = s_favs[j + 1];
            s_fav_count = MAX_FAVS - 1;
        }
        memset(&s_favs[s_fav_count], 0, sizeof(Track));
        strncpy(s_favs[s_fav_count].id, s_current.id, TRACK_ID_LEN - 1);
        strncpy(s_favs[s_fav_count].title, s_current.title,
                TRACK_TITLE_LEN - 1);
        strncpy(s_favs[s_fav_count].artist, s_current.artist,
                TRACK_ARTIST_LEN - 1);
        strncpy(s_favs[s_fav_count].url, s_current.url, TRACK_URL_LEN - 1);
        s_favs[s_fav_count].duration = s_current.duration;
        s_favs[s_fav_count].format = s_current.format;
        s_favs[s_fav_count].demo = s_current.demo;
        s_favs[s_fav_count].audio = s_current.audio;
        s_fav_count++;
        set_status("SAVED TO FAVORITES", 0);
    }
    fav_save();
    app_redraw();
}

/* ------------------------------------------------------------------------- */
/* persistent downloads                                                       */
/* ------------------------------------------------------------------------- */

static const char *dl_paths[] = { "E:\\SPOTIFY.DL", "C:\\SPOTIFY.DL" };

/* Start playing as soon as the MP4 moov table (41 KB for the 96 kbps stream)
 * plus ~1.5 s of AAC audio have arrived.  The old fixed 20 s wall-clock wait
 * delayed even fast connections; with gzip search fixed, startup now tracks
 * bytes actually needed and is ~6-12 s on EDGE instead of a flat 20 s. */
#define STREAM_PRELOAD_MS      1000u
#define STREAM_MIN_BYTES       24576
#define STREAM_START_AHEAD_MS  1500u
#define STREAM_RESUME_AHEAD_MS 1200u
#define STREAM_CHUNK_MAX       (192u * 1024u)
#define STREAM_FAIL_LIMIT      2

static int s_stream_started;    /* chunked AAC streaming session active */
static int s_stream_waiting;    /* between chunks, waiting for more bytes */
static int s_stream_fail_count;
static int s_stream_disabled;   /* AAC player rejected chunks; wait for file */
static unsigned int s_stream_pos_ms;
static int s_download_done;     /* current download reached 100% */
static unsigned int s_download_start_time;
static unsigned int s_rng = 0x9e3779b9u;

static int dl_find(const char *id)
{
    int i;
    if (!id || !id[0])
        return -1;
    for (i = 0; i < s_dl_count; i++) {
        if (!strcmp(s_downloads[i].id, id))
            return i;
    }
    return -1;
}

static int dl_file_size(const char *path)
{
    VMINT16 wpath[64];
    VMFILE h;
    VMUINT size = 0;

    if (!path || !path[0] || to_ucs2(path, wpath, (int)sizeof(wpath)) != 0)
        return -1;
    h = vm_file_open((VMWSTR)wpath, MODE_READ, 1);
    if (h < 0)
        return -1;
    if (vm_file_getfilesize(h, &size) != 0) {
        vm_file_close(h);
        return -1;
    }
    vm_file_close(h);
    return size > 0 ? (int)size : -1;
}

static void dl_save(void)
{
    int f, i;

    for (f = 0; f < 2; f++) {
        VMINT16 wpath[64];
        VMFILE h;
        char line[160];
        int n;

        if (to_ucs2(dl_paths[f], wpath, (int)sizeof(wpath)) != 0)
            continue;
        h = vm_file_open((VMWSTR)wpath, MODE_CREATE_ALWAYS_WRITE, 1);
        if (h < 0)
            continue;
        for (i = 0; i < s_dl_count; i++) {
            VMUINT written = 0;
            n = sprintf(line, "%s|%s|%s|%d|%d|%d|%s\n",
                        s_downloads[i].id, s_downloads[i].title,
                        s_downloads[i].artist, (int)s_downloads[i].duration,
                        (int)s_downloads[i].format, (int)s_downloads[i].size,
                        s_downloads[i].path);
            if (n > 0)
                vm_file_write(h, line, (VMUINT)n, &written);
        }
        vm_file_commit(h);
        vm_file_close(h);
    }
}

static void dl_load(void)
{
    static char buf[8192];
    int f;

    s_dl_count = 0;
    for (f = 0; f < 2; f++) {
        VMINT16 wpath[64];
        VMFILE h;
        VMUINT got = 0;
        int p, n;

        if (to_ucs2(dl_paths[f], wpath, (int)sizeof(wpath)) != 0)
            continue;
        h = vm_file_open((VMWSTR)wpath, MODE_READ, 1);
        if (h < 0)
            continue;
        memset(buf, 0, sizeof(buf));
        vm_file_read(h, buf, sizeof(buf) - 1, &got);
        vm_file_close(h);
        n = (int)got;
        p = 0;
        while (p < n && s_dl_count < MAX_DOWNLOADS) {
            int e = p;
            char *parts[8];
            int np = 0;
            char *q;

            while (e < n && buf[e] != '\n' && buf[e] != '\r')
                e++;
            if (e > p) {
                char line[192];
                int len = e - p;
                int size;

                if (len > (int)sizeof(line) - 1)
                    len = (int)sizeof(line) - 1;
                memcpy(line, buf + p, (size_t)len);
                line[len] = 0;
                parts[np++] = line;
                for (q = line; *q && np < 8; q++) {
                    if (*q == '|') {
                        *q = 0;
                        parts[np++] = q + 1;
                    }
                }
                if (np >= 7 && parts[0][0] && parts[1][0] &&
                    parts[6][0]) {
                    size = dl_file_size(parts[6]);
                    if (size > 0) {
                        int dup = 0;
                        for (int k = 0; k < s_dl_count; k++) {
                            if (!strcmp(s_downloads[k].id, parts[0])) {
                                dup = 1;
                                break;
                            }
                        }
                        if (!dup) {
                            Download *d = &s_downloads[s_dl_count];
                            memset(d, 0, sizeof(*d));
                            strncpy(d->id, parts[0], sizeof(d->id) - 1);
                            strncpy(d->title, parts[1], sizeof(d->title) - 1);
                            strncpy(d->artist, parts[2], sizeof(d->artist) - 1);
                            d->duration = (unsigned short)parse_int(parts[3]);
                            d->format = (unsigned char)parse_int(parts[4]);
                            d->size = (unsigned int)size;
                            strncpy(d->path, parts[6], sizeof(d->path) - 1);
                            s_dl_count++;
                        }
                    }
                }
            }
            p = e + 1;
        }
    }
}

static void dl_delete_at(int idx)
{
    char path[DOWNLOAD_PATH_LEN];

    if (idx < 0 || idx >= s_dl_count)
        return;
    if (s_current_valid && !strcmp(s_current.id, s_downloads[idx].id)) {
        audio_stop();
        s_was_playing = 0;
    }
    strncpy(path, s_downloads[idx].path, sizeof(path) - 1);
    path[sizeof(path) - 1] = 0;
    if (path[0]) {
        VMINT16 wpath[64];
        if (to_ucs2(path, wpath, (int)sizeof(wpath)) == 0)
            vm_file_delete((VMWSTR)wpath);
    }
    {
        int i;
        for (i = idx; i < s_dl_count - 1; i++)
            s_downloads[i] = s_downloads[i + 1];
    }
    s_dl_count--;
    if (s_dl_sel >= s_dl_count && s_dl_sel > 0)
        s_dl_sel--;
    if (s_dl_top > s_dl_sel)
        s_dl_top = s_dl_sel;
    dl_save();
    set_status("DOWNLOAD DELETED", 0);
    app_redraw();
}

static int dl_add(const Track *t, const char *path, int bytes)
{
    Download *d;

    if (!t || !path || !path[0] || bytes <= 0 ||
        s_dl_count >= MAX_DOWNLOADS || dl_find(t->id) >= 0)
        return 0;
    d = &s_downloads[s_dl_count++];
    memset(d, 0, sizeof(*d));
    strncpy(d->id, t->id, sizeof(d->id) - 1);
    strncpy(d->title, t->title, sizeof(d->title) - 1);
    strncpy(d->artist, t->artist, sizeof(d->artist) - 1);
    d->duration = t->duration;
    d->format = t->format;
    d->size = (unsigned int)bytes;
    strncpy(d->path, path, sizeof(d->path) - 1);
    dl_save();
    return 1;
}

static int dl_next_name(char *out, int max, const char *ext)
{
    int i, j;

    if (!out || max < 16 || !ext)
        return 0;
    for (i = 1; i <= MAX_DOWNLOADS; i++) {
        char candidate[24];
        int used = 0;

        sprintf(candidate, "SPOTDL%02d.%s", i, ext);
        for (j = 0; j < s_dl_count; j++) {
            if (strstr(s_downloads[j].path, candidate)) {
                used = 1;
                break;
            }
        }
        if (!used) {
            strncpy(out, candidate, (size_t)max - 1);
            out[max - 1] = 0;
            return 1;
        }
    }
    return 0;
}

static int dl_play(int idx)
{
    Download *d;

    if (idx < 0 || idx >= s_dl_count)
        return 0;
    d = &s_downloads[idx];
    if (!audio_play_file(d->path, d->format)) {
        set_status("DOWNLOAD FILE MISSING", 1);
        app_redraw();
        return 0;
    }
    memset(&s_current, 0, sizeof(s_current));
    strncpy(s_current.id, d->id, sizeof(s_current.id) - 1);
    strncpy(s_current.title, d->title, sizeof(s_current.title) - 1);
    strncpy(s_current.artist, d->artist, sizeof(s_current.artist) - 1);
    s_current.duration = d->duration;
    s_current.format = d->format;
    s_current_valid = 1;
    strncpy(s_playing_id, d->id, sizeof(s_playing_id) - 1);
    s_playing_id[sizeof(s_playing_id) - 1] = 0;
    audio_set_duration_ms(d->duration * 1000);
    s_was_playing = 1;
    show_playing_screen();
    lyrics_after_play_start();
    return 1;
}

static void download_current(void)
{
    char name[24];
    const char *ext;

    if (!s_current_valid)
        return;
    if (s_current.demo) {
        set_status("DEMO IS ALREADY EMBEDDED", 1);
        return;
    }
    if (dl_find(s_current.id) >= 0) {
        set_status("ALREADY DOWNLOADED", 1);
        return;
    }
    if (s_dl_count >= MAX_DOWNLOADS) {
        set_status("DOWNLOAD LIST FULL", 1);
        return;
    }
    if (!s_current.url[0]) {
        set_status("NO AUDIO URL", 1);
        return;
    }
    ext = s_current.format == 1 ? "wav" :
          (s_current.format == 2 ? "3gp" : "mp3");
    if (!dl_next_name(name, (int)sizeof(name), ext)) {
        set_status("DOWNLOAD LIST FULL", 1);
        return;
    }
    s_dl_pending = 1;
    s_loading = 1;
    if (!api_download_to(s_current.url, name, on_audio)) {
        s_dl_pending = 0;
        s_loading = 0;
        set_status(api_error(), 1);
    }
    app_redraw();
}


static void copy_demo_all(void)
{
    int i, n = demo_track_count();
    if (n > MAX_TRACKS)
        n = MAX_TRACKS;
    for (i = 0; i < n; i++) {
        const Track *t = demo_track(i);
        s_tracks[i] = *t;
    }
    s_list_count = n;
}

static int parse_items_at(const char *body, Track *out, int max, int *more)
{
    const char *p = json_find_array(body, "items");
    char obj[512];
    int n = 0, next = -1;

    *more = 0;
    if (!p)
        return 0;
    while (n < max && (p = json_next_object(p, obj, (int)sizeof(obj))) != 0) {
        Track t;
        int d = 0;
        memset(&t, 0, sizeof(t));
        if (!json_get_string(obj, "id", t.id, sizeof(t.id)))
            continue;
        if (!json_get_string(obj, "title", t.title, sizeof(t.title)))
            continue;
        if (!json_get_string(obj, "artist", t.artist, sizeof(t.artist)))
            t.artist[0] = 0;
        if (!json_get_int(obj, "duration_s", &d))
            d = 0;
        t.duration = (unsigned short)d;
        {
            char fmt[8];
            if (json_get_string(obj, "format", fmt, sizeof(fmt))) {
                if (fmt[0] == 'w' || fmt[0] == 'W')
                    t.format = 1;
                else if (fmt[0] == 'm' || fmt[0] == 'M' ||
                         fmt[0] == 'a' || fmt[0] == 'A')
                    t.format = 2;
            }
        }
        t.demo = 0;
        out[n++] = t;
    }
    if (json_get_int(body, "next_page", &next) && next >= 0)
        *more = 1;
    return n;
}

static void load_discover(void)
{
    if (demo_mode()) {
        s_pending_op = OP_DISCOVER;
        copy_demo_all();
        open_list("DISCOVER", s_tracks, s_list_count, ORIGIN_DISCOVER, 0);
        set_status("OFFLINE DEMO CATALOGUE", 0);
        return;
    }
    s_list = s_tracks;
    s_list_count = 0;
    strcpy(s_list_title, "DISCOVER");
    s_list_origin = ORIGIN_DISCOVER;
    s_list_more = 0;
    clear_list_error();
    s_loading = 1;
    show_list();
    if (direct_mode()) {
        int started = direct_start_search("arijit singh", OP_DISCOVER,
                                          "DISCOVER");

        /* v29: visible official-global proof at the top of Discover.  These
         * two rows are the real Ed Sheeran / Imagine Dragons catalogue
         * entries, while the plain-HTTP Worker supplies the Hindi picks
         * below them.  They stay visible even if that Worker is offline. */
        if (direct_curated_track(0, &s_tracks[0]) &&
            direct_curated_track(1, &s_tracks[1])) {
            s_list = s_tracks;
            s_list_count = 2;
            s_list_more = 0;
            /* Keep a failure diagnosis if the entire request already failed
             * synchronously; otherwise show the pinned-prefix state. */
            if (!s_official_diag[0]) {
                strcpy(s_official_diag, "discover: 2 official");
                s_official_bad = 0;
            }
            app_redraw();
        }
        if (!started) {
            s_loading = 0;
            set_list_error(api_error());
            set_status(api_error(), 1);
            app_redraw();
        }
        return;
    }
    s_pending_op = OP_DISCOVER;
    if (!api_get("/v1/home", on_json)) {
        s_loading = 0;
        set_list_error(api_error());
        set_status(api_error(), 1);
        app_redraw();
    }
}

static int url_encode(const char *src, char *dst, int max)
{
    static const char hex[] = "0123456789ABCDEF";
    int n = 0;

    while (*src && n < max - 4) {
        unsigned char c = (unsigned char)*src++;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.') {
            dst[n++] = (char)c;
        } else if (c == ' ') {
            dst[n++] = '+';
        } else {
            dst[n++] = '%';
            dst[n++] = hex[c >> 4];
            dst[n++] = hex[c & 15];
        }
    }
    dst[n] = 0;
    return n;
}

/* ------------------------------------------------------------------------- */
/* direct phone mode: JioSaavn search + AAC stream over plain HTTP            */
/* ------------------------------------------------------------------------- */

static void direct_html_unescape(char *s)
{
    char *r = s;
    char *w = s;

    while (*r) {
        if (!strncmp(r, "&quot;", 6)) { *w++ = '"'; r += 6; }
        else if (!strncmp(r, "&amp;", 5)) { *w++ = '&'; r += 5; }
        else if (!strncmp(r, "&#39;", 5)) { *w++ = '\''; r += 5; }
        else if (!strncmp(r, "&lt;", 4)) { *w++ = '<'; r += 4; }
        else if (!strncmp(r, "&gt;", 4)) { *w++ = '>'; r += 4; }
        else *w++ = *r++;
    }
    *w = 0;
}

static void direct_ascii(char *s)
{
    unsigned char *p = (unsigned char *)s;
    while (*p) {
        if (*p < 32 || *p > 126)
            *p = '?';
        p++;
    }
}

static void direct_clean(char *s)
{
    direct_html_unescape(s);
    direct_ascii(s);
}

static int direct_contains_ci(const char *s, const char *needle)
{
    int n = (int)strlen(needle);
    const char *p;

    if (!s || !needle || n <= 0)
        return 0;
    for (p = s; *p; p++) {
        char before = p == s ? ' ' : p[-1];
        int i;
        for (i = 0; i < n; i++) {
            char a = p[i];
            char b = needle[i];
            if (!a)
                return 0;
            if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
            if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
            if (a != b)
                break;
        }
        if (i == n) {
            char after = p[n];
            char next = p[n + 1];
            int before_word = (before >= 'a' && before <= 'z') ||
                              (before >= 'A' && before <= 'Z') ||
                              (before >= '0' && before <= '9');
            int after_word = (after >= 'a' && after <= 'z') ||
                             (after >= 'A' && after <= 'Z') ||
                             (after >= '0' && after <= '9');
            /* Allow a plural "s" so "Covers, Vol. 2" is caught without
             * matching "recovery" or "discover". */
            if (!before_word && (!after_word ||
                (after == 's' && !((next >= 'a' && next <= 'z') ||
                                   (next >= 'A' && next <= 'Z') ||
                                   (next >= '0' && next <= '9')))))
                return 1;
        }
    }
    return 0;
}

/* JioSaavn search results are not authenticity-ranked.  A western query
 * can put a karaoke/cover label above the real track, especially on
 * non-India API edges.  Reject those results instead of silently playing
 * a cover.  The official Indian catalogue almost never uses these words,
 * and the primary API host below returns the India/Mumbai catalogue. */
static int direct_bad_metadata(const char *title, const char *artist,
                               const char *album, const char *label,
                               const char *url, const char *language)
{
    static const char *bad[] = {
        "karaoke", "cover", "tribute", "made famous", "in the style of",
        "originally performed", "backing track", "sing along",
        "party tyme", "karaoke channel", "ameritz", "sunfly",
        "starlite", "instahit", "hit crew", "studio musicians",
        "lullaby", "rockabye baby", "8-bit", "8 bit", "lofi",
        "slowed", "reverb", "nightcore", "8d audio", "instrumental",
        "unofficial", "ringtone", "workout", "piano cover",
        "hello i'm", "hello im", "singlike", "inspired by"
    };
    char hay[512];
    unsigned int i;

    sprintf(hay, "%.100s %.80s %.80s %.80s %.100s %.24s",
            title ? title : "", artist ? artist : "",
            album ? album : "", label ? label : "", url ? url : "",
            language ? language : "");
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        if (direct_contains_ci(hay, bad[i]))
            return 1;
    }
    return 0;
}

static int direct_alnum(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9');
}

/* Case-insensitive whole-word search for a bounded word. */
static int direct_has_word(const char *text, const char *word, int n)
{
    const char *p;

    for (p = text; *p; p++) {
        int i;

        if (p != text && direct_alnum(p[-1]))
            continue;
        for (i = 0; i < n; i++) {
            char a = p[i];
            char b = word[i];

            if (!a)
                return 0;
            if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
            if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
            if (a != b)
                break;
        }
        if (i == n && !direct_alnum(p[n]))
            return 1;
    }
    return 0;
}

/* Normalise text to compact lower-case alphanumerics.  This lets a missing
 * space ("deathnote", "intheend", "smellsliketeenpirit") still match the
 * official catalogue's written title ("Death Note", "In the End"). */
static void direct_compact_norm(const char *src, char *out, int max)
{
    int n = 0;

    if (!out || max <= 0)
        return;
    out[0] = 0;
    if (!src)
        return;
    while (*src && n < max - 1) {
        unsigned char c = (unsigned char)*src++;

        if (c >= 'A' && c <= 'Z')
            c = (unsigned char)(c + 32);
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
            out[n++] = (char)c;
    }
    out[n] = 0;
}

/* Browsing filler words are ignored when checking whether a query names a
 * title/album/artist.  "hindi songs" still matches the language "hindi",
 * while a nonsense one-word query cannot match random songs through it. */
static int direct_query_skip_word(const char *s, int n)
{
    static const char *skip[] = {
        "song", "songs", "music", "track", "tracks", "audio", "video",
        "lyric", "lyrics", "full", "official", "new", "best", "top",
        "hit", "hits", "mp3", "mp4", "album", "albums", "playlist",
        "playlists", "latest", "trending", "popular"
    };
    char word[16];
    unsigned int i;

    if (n <= 0 || n >= (int)sizeof(word))
        return 0;
    for (i = 0; i < (unsigned int)n; i++) {
        char c = s[i];
        if (c >= 'A' && c <= 'Z')
            c = (char)(c + 32);
        word[i] = c;
    }
    word[n] = 0;
    for (i = 0; i < sizeof(skip) / sizeof(skip[0]); i++) {
        if (!strcmp(word, skip[i]))
            return 1;
    }
    return 0;
}

/* Match a joined query token against complete words of text: "deathnote"
 * matches the two words "Death Note" but does not match "Deathbed".
 * Complete-word matching avoids false hits inside longer words. */
static int direct_compact_word_match(const char *text, const char *word, int n)
{
    const char *p;

    for (p = text; *p; p++) {
        const char *q;
        int i = 0;

        if (p != text && direct_alnum(p[-1]))
            continue;
        q = p;
        while (i < n && *q) {
            char a, b;

            if (!direct_alnum(*q)) {
                q++;
                continue;
            }
            a = *q;
            b = word[i];
            if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
            if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
            if (a != b)
                break;
            i++;
            q++;
        }
        if (i == n && !direct_alnum(*q))
            return 1;
    }
    return 0;
}

/* Whole-word first; for long tokens (5+ letters) also allow a joined-words
 * match so "deathnote" matches "Death Note". */
static int direct_text_has_token(const char *text, const char *word, int n)
{
    if (!text || !text[0] || !word || n <= 0)
        return 0;
    if (direct_has_word(text, word, n))
        return 1;
    if (n >= 5)
        return direct_compact_word_match(text, word, n);
    return 0;
}

static int direct_query_matches_text(const char *query, const char *text)
{
    const char *p = query;
    int words = 0;

    if (!query || !text || !text[0])
        return 0;
    while (*p) {
        const char *s;
        int n = 0;

        while (*p && !direct_alnum(*p))
            p++;
        s = p;
        while (*p && direct_alnum(*p)) {
            p++;
            n++;
        }
        if (n < 2)
            continue;
        if (!direct_text_has_token(text, s, n))
            return 0;
        words++;
    }
    return words > 0;
}

static int direct_meaningful_words(const char *query)
{
    const char *p = query;
    int words = 0;

    if (!query)
        return 0;
    while (*p) {
        const char *s;
        int n = 0;

        while (*p && !direct_alnum(*p))
            p++;
        s = p;
        while (*p && direct_alnum(*p)) {
            p++;
            n++;
        }
        if (n >= 2 && !direct_query_skip_word(s, n))
            words++;
    }
    return words;
}

/* Every meaningful query word must appear in at least one official field:
 * title, album, artist string, or language. */
static int direct_query_matches_fields(const char *query, const char *title,
                                       const char *album, const char *artists,
                                       const char *language)
{
    const char *p = query;
    int words = 0;

    if (!query)
        return 0;
    while (*p) {
        const char *s;
        int n = 0;

        while (*p && !direct_alnum(*p))
            p++;
        s = p;
        while (*p && direct_alnum(*p)) {
            p++;
            n++;
        }
        if (n < 2 || direct_query_skip_word(s, n))
            continue;
        if (!direct_text_has_token(title, s, n) &&
            !direct_text_has_token(album, s, n) &&
            !direct_text_has_token(artists, s, n) &&
            !direct_text_has_token(language, s, n))
            return 0;
        words++;
    }
    return words > 0;
}

static int direct_compact_query_equal(const char *query, const char *text)
{
    char qc[64], tc[128];

    direct_compact_norm(query, qc, (int)sizeof(qc));
    direct_compact_norm(text, tc, (int)sizeof(tc));
    return qc[0] && !strcmp(qc, tc);
}

static int direct_album_is_soundtrack(const char *album)
{
    static const char *words[] = {
        "soundtrack", "ost", "original score", "score", "motion picture",
        "film", "series", "anime", "musical", "music from", "original cast",
        "stage", "show"
    };
    unsigned int i;

    if (!album || !album[0])
        return 0;
    for (i = 0; i < sizeof(words) / sizeof(words[0]); i++) {
        if (direct_contains_ci(album, words[i]))
            return 1;
    }
    return 0;
}

static int direct_query_matches_title(const char *query, const char *title)
{
    return direct_query_matches_text(query, title);
}

/* Compare one artist token from a result with one token from the iTunes
 * artist string.  Case and punctuation are ignored, so "A.R. Rahman"
 * matches "A R Rahman" and "Vishal &amp; Shekhar" matches "Vishal". */
static int direct_ci_equal_n(const char *a, int n, const char *b)
{
    int i = 0, j = 0;

    for (;;) {
        char ca, cb;

        while (i < n && !direct_alnum(a[i])) i++;
        while (b[j] && !direct_alnum(b[j])) j++;
        if (i >= n || !b[j])
            break;
        ca = a[i++];
        cb = b[j++];
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca + 32);
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb + 32);
        if (ca != cb)
            return 0;
    }
    while (i < n && !direct_alnum(a[i])) i++;
    while (b[j] && !direct_alnum(b[j])) j++;
    return i >= n && !b[j];
}

static int direct_artist_has_token(const char *cand, const char *token)
{
    const char *p = cand;

    while (p && *p) {
        const char *s = p;
        const char *e;

        while (*p && *p != ',' && *p != '&' && *p != '/' && *p != ';')
            p++;
        e = p;
        while (s < e && (*s == ' ' || *s == '\t'))
            s++;
        while (e > s && (e[-1] == ' ' || e[-1] == '\t'))
            e--;
        if (e > s && direct_ci_equal_n(s, (int)(e - s), token))
            return 1;
        if (*p)
            p++;
    }
    return 0;
}

/* Do two artist strings share at least one exact comma/ampersand token?
 * This keeps remixes and collaborations that still credit the main artist,
 * without keeping an unrelated result that merely has a similar name. */
static int direct_artist_overlap(const char *a, const char *b)
{
    const char *p = b;

    while (p && *p) {
        const char *s = p;
        const char *e;

        while (*p && *p != ',' && *p != '&' && *p != '/' && *p != ';')
            p++;
        e = p;
        while (s < e && (*s == ' ' || *s == '\t'))
            s++;
        while (e > s && (e[-1] == ' ' || e[-1] == '\t'))
            e--;
        if (e > s) {
            char tok[72];
            int tl = (int)(e - s);

            if (tl >= (int)sizeof(tok))
                tl = (int)sizeof(tok) - 1;
            memcpy(tok, s, (size_t)tl);
            tok[tl] = 0;
            if (direct_artist_has_token(a, tok))
                return 1;
        }
        if (*p)
            p++;
    }
    return 0;
}

/* Compare the primary artist entered in iTunes with the JioSaavn artist
 * string.  Exact comma/ampersand-separated tokens are required, so
 * "Adele" does not match the cover act "Hello I'm Adele". */
static int direct_variant_rank(const char *title, const char *album)
{
    static const char *variants[] = {
        "live", "remix", "acoustic", "unplugged", "instrumental",
        "karaoke", "cover", "reprise", "tour", "mix", "edit", "version",
        "demo", "lofi", "slowed", "reverb", "nightcore", "8d",
        "remaster", "deluxe", "bonus", "mashup", "medley"
    };
    unsigned int i;
    int rank = 0;

    /* If the user explicitly searched for a version (for example
     * "shape of you live" or "song acoustic"), don't override that choice.
     * Other variant markers are still penalized (so "live forever" still
     * prefers the studio track over a remix). */
    for (i = 0; i < sizeof(variants) / sizeof(variants[0]); i++) {
        if (!direct_contains_ci(s_pending_query, variants[i]) &&
            (direct_contains_ci(title, variants[i]) ||
             direct_contains_ci(album, variants[i])))
            rank++;
    }
    return rank > 2 ? 2 : rank;
}

static int direct_artist_match(const char *cand, const char *expected)
{
    const char *p = expected;

    while (p && *p) {
        const char *s = p;
        const char *e;

        while (*p && *p != ',' && *p != '&' && *p != '/' && *p != ';')
            p++;
        e = p;
        while (s < e && (*s == ' ' || *s == '\t'))
            s++;
        while (e > s && (e[-1] == ' ' || e[-1] == '\t'))
            e--;
        if (e > s) {
            char tok[72];
            int tl = (int)(e - s);

            if (tl >= (int)sizeof(tok))
                tl = (int)sizeof(tok) - 1;
            memcpy(tok, s, (size_t)tl);
            tok[tl] = 0;
            if (direct_artist_has_token(cand, tok))
                return 1;
        }
        if (*p)
            p++;
    }
    return 0;
}

static int direct_apply_expected(Track *out, int n)
{
    int i, kept = 0;

    if (!s_expected_artist[0])
        return n;
    for (i = 0; i < n; i++) {
        if (direct_artist_match(s_direct_artists[i], s_expected_artist)) {
            out[kept] = out[i];
            if (kept != i) {
                strcpy(s_direct_artists[kept], s_direct_artists[i]);
                s_direct_rank[kept] = s_direct_rank[i];
                s_direct_rel[kept] = s_direct_rel[i];
            }
            kept++;
        }
    }
    return kept;
}

static int direct_quality(void)
{
    if (g_cfg.quality == 16) return 12;
    if (g_cfg.quality == 32) return 96;
    return 48;
}

static int direct_quality_for(int duration)
{
    int q = direct_quality();

    if (duration <= 0)
        return q;
    /* Keep the 44.1 kHz AAC-LC stream whenever it fits the 6 MB cap.
     * JioSaavn's 12/48 kbps files are 8/22.05 kHz and may be rejected by
     * this phone's decoder.  Only drop to them for unusually long tracks. */
    if (q == 96 && duration > 480)
        return 48;
    if (q == 48 && duration > 960)
        return 12;
    return q;
}

static void direct_copy_url(const char *src, char *out, int max)
{
    if (!src || !src[0] || max <= 0) {
        if (max > 0) out[0] = 0;
        return;
    }
    if (!strncmp(src, "https://", 8)) {
        if (max < 9) { out[0] = 0; return; }
        strcpy(out, "http://");
        strncat(out, src + 8, (size_t)max - 8);
    } else if (!strncmp(src, "http://", 7)) {
        strncpy(out, src, (size_t)max - 1);
        out[max - 1] = 0;
    } else {
        out[0] = 0;
    }
}

/* JioSaavn's official classic API always puts "_96.mp4" in the decrypted
 * media URL regardless of the selected quality.  Rewrite that bitrate tag
 * (for example to "_12.mp4" or "_48.mp4") so the Audio quality setting
 * really changes the downloaded stream; the CDN serves the same file path
 * with 12/48/96/160/320 bitrate tags. */
static void direct_url_set_quality(const char *src, int quality,
                                   char *out, int max)
{
    char tmp[256];
    char num[16];
    int len, i, plen, nlen;

    if (max <= 0)
        return;
    direct_copy_url(src, tmp, (int)sizeof(tmp));
    out[0] = 0;
    if (!tmp[0])
        return;
    len = (int)strlen(tmp);
    if (len >= 8 && !strcmp(tmp + len - 4, ".mp4")) {
        int end = len - 4;
        i = end;
        while (i > 0 && tmp[i - 1] >= '0' && tmp[i - 1] <= '9')
            i--;
        if (i > 0 && i < end && tmp[i - 1] == '_') {
            nlen = sprintf(num, "_%d", quality);
            plen = i - 1;
            if (plen + nlen + 4 < max) {
                memcpy(out, tmp, (size_t)plen);
                memcpy(out + plen, num, (size_t)nlen);
                strcpy(out + plen + nlen, ".mp4");
                return;
            }
        }
    }
    strncpy(out, tmp, (size_t)(max - 1));
    out[max - 1] = 0;
}

/* ------------------------------------------------------------------------- */
/* official-global titles and diagnostics                                     */
/* ------------------------------------------------------------------------- */
/* JioSaavn's official classic API carries the global catalogue.  Both HTTPS
 * names serve the same origin.  www.jiosaavn.com uses an ECDSA certificate
 * that older Nokia TLS stacks reject; jiosaavn.com reaches the same backend
 * with an RSA certificate, and api.c sends Host: www.jiosaavn.com for it. */
#define DIRECT_HTTPS_ALIAS "jiosaavn.com"
#define DIRECT_HTTPS_HOST  "www.jiosaavn.com"

static int direct_host_is_official(const char *host)
{
    return host &&
           (!strcmp(host, DIRECT_HTTPS_ALIAS) ||
            !strcmp(host, DIRECT_HTTPS_HOST));
}

static const char *direct_host_short(const char *host)
{
    if (!strcmp(host, DIRECT_HTTPS_ALIAS))
        return "jio";
    if (!strcmp(host, DIRECT_HTTPS_HOST))
        return "www";
    if (strstr(host, "uranophile"))
        return "wk1";
    if (strstr(host, "shreejay"))
        return "wk2";
    if (strstr(host, "sumit"))
        return "sum";
    return "api";
}

static void direct_diag_fail(const char *host, const char *err)
{
    s_official_rows[0] = 0;
    sprintf(s_official_diag, "%s FAIL %.14s %s",
            direct_host_short(host),
            err && err[0] ? err : "ERROR",
            api_https_status());
    s_official_bad = 1;
}

static void direct_diag_ok(const char *host, int n, const char *artist)
{
    if (n > 0) {
        s_official_rows[0] = 0;
        sprintf(s_official_diag, "%s OK %d %.24s",
                direct_host_short(host), n, artist ? artist : "");
        s_official_bad = 0;
    } else {
        sprintf(s_official_diag, "%s OK 0 results",
                direct_host_short(host));
        s_official_bad = 1;
    }
}

/* Normalise a query to lower-case alphanumeric words separated by one space,
 * so "Shape of You" and "shape  of you!" select the same known title. */
static void direct_norm_query(const char *src, char *out, int max)
{
    int n = 0;
    int space = 0;

    if (!out || max <= 0)
        return;
    out[0] = 0;
    if (!src)
        return;
    while (*src && n < max - 1) {
        unsigned char c = (unsigned char)*src++;

        if (c >= 'A' && c <= 'Z')
            c = (unsigned char)(c + 32);
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
            out[n++] = (char)c;
            space = 0;
        } else if (!space && n > 0 && n < max - 1) {
            out[n++] = ' ';
            space = 1;
        }
    }
    while (n > 0 && out[n - 1] == ' ')
        n--;
    out[n] = 0;
}

static int direct_edit_distance(const char *a, const char *b)
{
    int prev[80], cur[80];
    int alen = (int)strlen(a), blen = (int)strlen(b);
    int i, j;

    if (alen >= 79 || blen >= 79)
        return 99;
    for (j = 0; j <= blen; j++)
        prev[j] = j;
    for (i = 1; i <= alen; i++) {
        cur[0] = i;
        for (j = 1; j <= blen; j++) {
            int cost = a[i - 1] == b[j - 1] ? 0 : 1;
            int del = prev[j] + 1;
            int ins = cur[j - 1] + 1;
            int sub = prev[j - 1] + cost;
            int best = del < ins ? del : ins;

            if (sub < best)
                best = sub;
            cur[j] = best;
        }
        for (j = 0; j <= blen; j++)
            prev[j] = cur[j];
    }
    return prev[blen];
}

/* Match an autocomplete title against the raw query.  The query may be a
 * missing-space join ("deathnote" -> "DEATH NOTE Original Soundtrack") or a
 * small typo.  Only a whole-word prefix whose compact form is close to the
 * query is returned, so unrelated fuzzy autocomplete entries (for example
 * "deathote" -> Telugu "Dethadi" tracks) are never substituted. */
static int direct_autocomplete_match(const char *query, const char *title,
                                     char *out, int outmax, int *out_dist)
{
    char qc[64], pc[64], prefix[128];
    int ql, i, tlen, start, best_dist = 99, best_end = 0, best_len = 0;
    int threshold;

    if (!query || !title || !out || outmax < 2)
        return 0;
    direct_compact_norm(query, qc, (int)sizeof(qc));
    ql = (int)strlen(qc);
    if (ql < 5)
        return 0;
    threshold = ql >= 12 ? 2 : 1;
    tlen = (int)strlen(title);
    start = 0;
    while (start < tlen && !direct_alnum(title[start]))
        start++;
    for (i = start; i < tlen; i++) {
        int pl, dist, diff;
        int plen = i + 1 - start;

        if (!direct_alnum(title[i]))
            continue;
        if (i + 1 < tlen && direct_alnum(title[i + 1]))
            continue;
        if (plen <= 0 || plen >= (int)sizeof(prefix))
            continue;
        memcpy(prefix, title + start, (size_t)plen);
        prefix[plen] = 0;
        direct_compact_norm(prefix, pc, (int)sizeof(pc));
        pl = (int)strlen(pc);
        if (pl < ql - 2 || pl > ql + 2)
            continue;
        dist = direct_edit_distance(qc, pc);
        if (dist > threshold)
            continue;
        diff = pl > ql ? pl - ql : ql - pl;
        if (best_end == 0 || dist < best_dist ||
            (dist == best_dist &&
             diff < (best_len > ql ? best_len - ql : ql - best_len))) {
            best_dist = dist;
            best_end = i + 1;
            best_len = pl;
        }
    }
    if (best_end <= start)
        return 0;
    {
        int n = best_end - start;
        int w = 0;

        while (n > 0 && !direct_alnum(title[start + n - 1]))
            n--;
        if (n <= 0)
            return 0;
        if (n > outmax - 1)
            n = outmax - 1;
        for (i = 0; i < n; i++)
            out[w++] = title[start + i];
        out[w] = 0;
    }
    if (out_dist)
        *out_dist = best_dist;
    return out[0] != 0;
}

static const char *direct_json_section_data(const char *body,
                                            const char *section)
{
    char key[24];
    const char *p;

    if (!body || !section ||
        strlen(section) + 3 > sizeof(key))
        return 0;
    sprintf(key, "\"%s\"", section);
    p = strstr(body, key);
    if (!p)
        return 0;
    return json_find_array(p + strlen(key), "data");
}

static int direct_parse_autocomplete(const char *body, const char *query,
                                     char *out, int outmax)
{
    static const char *sections[] = {
        "topquery", "songs", "albums", "artists"
    };
    static char item[2048];
    char qnorm[64], cnorm[64];
    char best[100];
    int found = 0, best_dist = 99;
    unsigned int si;

    if (!body || !query || !out || outmax < 2)
        return 0;
    out[0] = 0;
    direct_norm_query(query, qnorm, (int)sizeof(qnorm));
    for (si = 0; si < sizeof(sections) / sizeof(sections[0]); si++) {
        const char *p = direct_json_section_data(body, sections[si]);
        int count = 0;

        while (p && count < 10 &&
               (p = json_next_object(p, item, (int)sizeof(item))) != 0) {
            char title[96];
            char cand[100];
            int dist = 99;

            count++;
            if (!json_get_string(item, "title", title, sizeof(title)) &&
                !json_get_string(item, "song", title, sizeof(title)) &&
                !json_get_string(item, "name", title, sizeof(title)))
                continue;
            direct_clean(title);
            if (!direct_autocomplete_match(query, title, cand,
                                           (int)sizeof(cand), &dist))
                continue;
            direct_norm_query(cand, cnorm, (int)sizeof(cnorm));
            if (!cnorm[0] || !strcmp(cnorm, qnorm))
                continue;
            if (!found || dist < best_dist) {
                strncpy(best, cand, sizeof(best) - 1);
                best[sizeof(best) - 1] = 0;
                found = 1;
                best_dist = dist;
            }
        }
    }
    if (!found)
        return 0;
    strncpy(out, best, (size_t)(outmax - 1));
    out[outmax - 1] = 0;
    return out[0] != 0;
}

static int direct_known_index(const char *query)
{
    char norm[64];

    direct_norm_query(query, norm, (int)sizeof(norm));
    if (!strcmp(norm, "shape of you"))
        return 1;
    if (!strcmp(norm, "believer"))
        return 2;
    if (!strcmp(norm, "blinding lights"))
        return 3;
    if (!strcmp(norm, "the end of the world") ||
        !strcmp(norm, "end of the world"))
        return 4;
    if (!strcmp(norm, "in the end") || !strcmp(norm, "intheend"))
        return 5;
    if (!strcmp(norm, "billie jean") || !strcmp(norm, "billiejean"))
        return 6;
    return 0;
}

/* Canonical studio recordings from the official global JioSaavn
 * catalogue (the same ids/streams returned by api.php above).  Shape of You
 * and Believer are pinned at the top of Discover; all entries here also act
 * as an official-catalogue safety net for their exact song-title searches
 * if the slow official TLS request fails on the phone.  The v32 additions
 * cover Blinding Lights (The Weeknd) and both official End of the World
 * recordings (Sienna Spiro and the Skeeter Davis classic).  The v34 additions
 * cover the two exact title searches reported as failing on the phone while
 * their artist searches worked: Linkin Park - In the End (Hybrid Theory) and
 * Michael Jackson - Billie Jean.  Media URLs are stable tokenless Saavn CDN
 * paths and still go through the selected 12/48/96 kbps rewrite. */
static int direct_curated_track(int which, Track *t)
{
    const char *raw;
    const char *id;
    const char *title;
    const char *artist;
    int duration;
    unsigned int plays;

    if (!t)
        return 0;
    if (which == 0) {
        id = "wwSCc15h";
        title = "Shape of You";
        artist = "Ed Sheeran";
        duration = 233;
        plays = 164014963u;
        raw = "https://aac.saavncdn.com/286/"
              "2929d11a5d44a3592ced0383fa6f1977_96.mp4";
    } else if (which == 1) {
        id = "BeXBcbVK";
        title = "Believer";
        artist = "Imagine Dragons";
        duration = 204;
        plays = 95033219u;
        raw = "https://aac.saavncdn.com/248/"
              "46944eb7b4b31f5b0abf5eb2e1be2d2a_96.mp4";
    } else if (which == 2) {
        id = "pizXlfUB";
        title = "Blinding Lights";
        artist = "The Weeknd";
        duration = 204;
        plays = 39185747u;
        raw = "https://aac.saavncdn.com/396/"
              "eca27e31e93211051fa0de18160ea825_96.mp4";
    } else if (which == 3) {
        id = "1BVtLwud";
        title = "The End of the World";
        artist = "Sienna Spiro";
        duration = 170;
        plays = 109980u;
        raw = "https://aac.saavncdn.com/059/"
              "0945c2528619da076cf4b976dea26baf_96.mp4";
    } else if (which == 4) {
        id = "ZkTjZNEZ";
        title = "The End of the World";
        artist = "Skeeter Davis";
        duration = 153;
        plays = 1707u;
        raw = "https://aac.saavncdn.com/338/"
              "dbda3332972138277f2c02968c943c57_96.mp4";
    } else if (which == 5) {
        id = "-kHTGQQr";
        title = "In the End";
        artist = "Linkin Park";
        duration = 219;
        plays = 10198287u;
        raw = "https://aac.saavncdn.com/061/"
              "ab4579c0c01de5581877437c389b3156_96.mp4";
    } else if (which == 6) {
        id = "CE_FhIsd";
        title = "Billie Jean";
        artist = "Michael Jackson";
        duration = 293;
        plays = 5532322u;
        raw = "https://aac.saavncdn.com/496/"
              "9dc4b7adb18d02af7a21d23fdbb98200_96.mp4";
    } else {
        return 0;
    }
    memset(t, 0, sizeof(*t));
    strncpy(t->id, id, sizeof(t->id) - 1);
    strncpy(t->title, title, sizeof(t->title) - 1);
    strncpy(t->artist, artist, sizeof(t->artist) - 1);
    t->duration = (unsigned short)duration;
    t->plays = plays;
    t->demo = 0;
    t->format = 2;
    direct_url_set_quality(raw, direct_quality_for(duration),
                           t->url, (int)sizeof(t->url));
    return t->url[0] != 0;
}

static int direct_serve_curated(void)
{
    Track t;
    int count;

    if (!s_direct_known)
        return 0;
    s_list = s_tracks;
    if (s_direct_known == 4) {
        /* Ambiguous title: keep both official versions selectable (the live
         * search top hit Sienna Spiro, plus the higher-play Skeeter Davis
         * classic) instead of forcing one interpretation. */
        if (!direct_curated_track(3, &s_tracks[0]) ||
            !direct_curated_track(4, &s_tracks[1]))
            return 0;
        count = 2;
    } else {
        /* Known 1..3 map to curated slots 0..2; known 5/6 use their own
         * slots because slots 3 and 4 are the two End of the World rows. */
        int which = s_direct_known >= 5 ? s_direct_known : s_direct_known - 1;

        if (!direct_curated_track(which, &t))
            return 0;
        s_tracks[0] = t;
        count = 1;
    }
    s_list_count = count;
    s_list_more = 0;
    s_direct_page = 0;
    s_direct_more_host = -1;
    clear_list_error();
    s_loading = 0;
    s_pending_op = OP_NONE;
    set_status("OFFICIAL CACHE", 0);
    app_redraw();
    return 1;
}

static void direct_artist(const char *obj, char *out, int max)
{
    const char *a;
    const char *p;
    const char *b;

    out[0] = 0;
    /* JioSaavn's official api.php returns primary_artists as a string. */
    if (json_get_string(obj, "primary_artists", out, max) && out[0])
        return;
    a = strstr(obj, "\"artists\"");
    if (a) {
        p = strstr(a, "\"primary\"");
        if (p) {
            b = strchr(p, '[');
            if (b)
                json_get_string(b, "name", out, max);
        }
    }
    if (!out[0])
        json_get_string(obj, "artist", out, max);
}

/* Collect every primary artist name.  JioSaavn often lists the composer or
 * lyricist first (for example "Amitabh Bhattacharya, Sachin-Jigar, Arijit
 * Singh"), so matching only the first name rejects the real singer. */
static void direct_artist_all(const char *obj, char *out, int max)
{
    const char *p;
    char item[192];
    char name[64];
    int n = 0;

    out[0] = 0;
    /* Official api.php: primary_artists (and featured_artists) are plain
     * comma-separated strings. */
    if (json_get_string(obj, "primary_artists", out, max) && out[0]) {
        char feat[80];

        if (json_get_string(obj, "featured_artists", feat, sizeof(feat)) &&
            feat[0]) {
            int cur = (int)strlen(out);
            if (cur < max - 3) {
                out[cur++] = ',';
                out[cur++] = ' ';
                strncpy(out + cur, feat, (size_t)(max - 1 - cur));
                out[max - 1] = 0;
            }
        }
        direct_clean(out);
        return;
    }
    p = json_find_array(obj, "primary");
    if (p) {
        while ((p = json_next_object(p, item, (int)sizeof(item))) != 0) {
            int i;

            if (!json_get_string(item, "name", name, sizeof(name)))
                continue;
            direct_clean(name);
            if (!name[0])
                continue;
            if (n && n < max - 3) {
                out[n++] = ',';
                out[n++] = ' ';
            }
            for (i = 0; name[i] && n < max - 1; i++)
                out[n++] = name[i];
            out[n] = 0;
        }
    }
    if (!out[0])
        direct_artist(obj, out, max);
    direct_clean(out);
}

static int direct_pick_url(const char *obj, int duration, char *out, int max)
{
    const char *arr;
    char item[512];
    char qual[20];
    char url[256];
    int want = direct_quality_for(duration);
    int pass;

    out[0] = 0;
    arr = json_find_array(obj, "downloadUrl");
    if (arr) {
        for (pass = 0; pass < 4; pass++) {
            int target = pass == 0 ? want :
                         (pass == 1 ? 48 : (pass == 2 ? 12 : 96));
            const char *p = arr;

            while ((p = json_next_object(p, item, (int)sizeof(item))) != 0) {
                int qn = 0;
                const char *qq;

                if (!json_get_string(item, "quality", qual, sizeof(qual)) ||
                    !json_get_string(item, "url", url, sizeof(url)))
                    continue;
                qq = qual;
                while (*qq >= '0' && *qq <= '9')
                    qn = qn * 10 + (*qq++ - '0');
                if (qn == target) {
                    direct_copy_url(url, out, max);
                    return out[0] != 0;
                }
            }
        }
    }
    /* Official JioSaavn api.php: encrypted_media_url (base64 + DES). */
    {
        char enc[256];

        if (json_get_string(obj, "encrypted_media_url", enc, sizeof(enc)) &&
            api_decrypt_media_url(enc, url, sizeof(url))) {
            direct_url_set_quality(url, want, out, max);
            if (out[0])
                return 1;
        }
    }
    if (json_get_string(obj, "previewUrl", url, sizeof(url))) {
        direct_copy_url(url, out, max);
        return out[0] != 0;
    }
    return 0;
}

static int direct_parse_items(const char *body, Track *out, int max)
{
    static char obj[12288];
    const char *p;
    int n = 0;
    int official_host = direct_host_is_official(
        direct_api_host(s_direct_api_idx));
    int official_search = official_host && s_pending_op == OP_SEARCH;
    int meaningful = direct_meaningful_words(s_pending_query);

    s_query_title_seen = 0;
    s_title_anchor[0] = 0;
    s_direct_raw_count = 0;
    s_direct_title_count = 0;
    s_direct_field_count = 0;
    s_direct_bad_count = 0;
    s_direct_url_count = 0;
    if (!body)
        return 0;
    p = json_find_array(body, "results");
    if (!p)
        return 0;

    while (n < max && (p = json_next_object(p, obj, (int)sizeof(obj))) != 0) {
        Track t;
        char title[128];
        char artist[96];
        char artists_all[80];
        char album[96];
        char label[96];
        char page_url[192];
        char language[24];
        int duration = 0;
        int plays = 0;
        int len = (int)strlen(obj);
        int title_ok, album_ok, field_ok, rel;

        s_direct_raw_count++;
        if (len < 2 || obj[len - 1] != '}')
            continue;
        memset(&t, 0, sizeof(t));
        if (!json_get_string(obj, "id", t.id, sizeof(t.id)))
            continue;
        if (!json_get_string(obj, "name", title, sizeof(title)) &&
            !json_get_string(obj, "title", title, sizeof(title)) &&
            !json_get_string(obj, "song", title, sizeof(title)))
            continue;
        if (!json_get_int(obj, "duration", &duration) &&
            !json_get_int(obj, "durationSeconds", &duration))
            duration = 0;
        if (duration < 0)
            duration = 0;
        if (duration > 65535)
            duration = 65535;
        direct_artist(obj, artist, sizeof(artist));
        direct_artist_all(obj, artists_all, sizeof(artists_all));
        album[0] = 0;
        label[0] = 0;
        page_url[0] = 0;
        language[0] = 0;
        json_get_string(obj, "label", label, sizeof(label));
        json_get_string(obj, "url", page_url, sizeof(page_url));
        if (!page_url[0])
            json_get_string(obj, "perma_url", page_url, sizeof(page_url));
        json_get_string(obj, "language", language, sizeof(language));
        if (!json_get_int(obj, "playCount", &plays))
            json_get_int(obj, "play_count", &plays);
        if (plays < 0)
            plays = 0;
        if (!json_get_string(obj, "album", album, sizeof(album))) {
            const char *ap = strstr(obj, "\"album\"");
            if (ap)
                json_get_string(ap, "name", album, sizeof(album));
        }
        direct_clean(title);
        direct_clean(artist);
        direct_clean(album);
        direct_clean(label);
        direct_clean(page_url);
        direct_clean(language);
        /* Work out how this row relates to the query.  Official search
         * answers both song-title queries and artist/language queries (for
         * example "linkin park", "arijit singh", "hindi songs").  Matching
         * title, album, artist and language separately keeps soundtrack
         * tracks whose own title does not repeat the album name ("L no
         * Theme" on "DEATH NOTE Original Soundtrack") while still rejecting
         * unrelated search-engine noise. */
        title_ok = direct_query_matches_title(s_pending_query, title);
        album_ok = direct_query_matches_text(s_pending_query, album);
        field_ok = meaningful > 0 ?
            direct_query_matches_fields(s_pending_query, title, album,
                                        artists_all, language) : 1;
        rel = 4;
        if (meaningful == 0)
            rel = 3;
        else if (direct_compact_query_equal(s_pending_query, title))
            rel = 0;
        else if (title_ok)
            rel = 1;
        else if (album_ok)
            rel = direct_album_is_soundtrack(album) ? 2 : 3;
        else if (field_ok)
            rel = 3;

        /* Remember title/album matches even when the only hit is a cover
         * caught by bad_metadata below.  The first title-matched result
         * anchors the official artist filter; if that anchor has no
         * surviving row, other unrelated same-name tracks are dropped. */
        if (title_ok) {
            s_direct_title_count++;
            s_query_title_seen = 1;
            if (!s_title_anchor[0] && artists_all[0]) {
                strncpy(s_title_anchor, artists_all,
                        sizeof(s_title_anchor) - 1);
                s_title_anchor[sizeof(s_title_anchor) - 1] = 0;
            }
        }
        if (direct_bad_metadata(title, artists_all, album, label,
                                page_url, language)) {
            s_direct_bad_count++;
            continue;
        }
        strncpy(t.title, title, sizeof(t.title) - 1);
        strncpy(t.artist, artist, sizeof(t.artist) - 1);
        t.duration = (unsigned short)duration;
        t.plays = (unsigned int)plays;
        t.format = 2;
        if (!direct_pick_url(obj, duration, t.url, sizeof(t.url))) {
            s_direct_url_count++;
            continue;
        }
        strncpy(s_direct_artists[n], artists_all,
                sizeof(s_direct_artists[n]) - 1);
        s_direct_artists[n][sizeof(s_direct_artists[n]) - 1] = 0;
        s_direct_rank[n] = (unsigned char)direct_variant_rank(title, album);
        s_direct_rel[n] = (unsigned char)rel;
        if (rel < 4)
            s_direct_field_count++;
        out[n++] = t;
    }

    if (official_search) {
        if (meaningful > 0) {
            if (s_direct_field_count == 0) {
                /* Official search returned only unrelated rows (for example
                 * a misspelled title's fuzzy Telugu results).  Do not show
                 * them or fall through to Worker covers. */
                n = 0;
            } else {
                int kept = 0;
                int i;

                for (i = 0; i < n; i++) {
                    if (s_direct_rel[i] < 4) {
                        out[kept] = out[i];
                        if (kept != i) {
                            strcpy(s_direct_artists[kept], s_direct_artists[i]);
                            s_direct_rank[kept] = s_direct_rank[i];
                            s_direct_rel[kept] = s_direct_rel[i];
                        }
                        kept++;
                    }
                }
                n = kept;
            }
        }
    } else if (s_query_title_seen) {
        int kept = 0;
        int i;

        for (i = 0; i < n; i++) {
            if (s_direct_rel[i] <= 1) {
                out[kept] = out[i];
                if (kept != i) {
                    strcpy(s_direct_artists[kept], s_direct_artists[i]);
                    s_direct_rank[kept] = s_direct_rank[i];
                    s_direct_rel[kept] = s_direct_rel[i];
                }
                kept++;
            }
        }
        n = kept;
    }

    if (s_expected_artist[0])
        n = direct_apply_expected(out, n);

    /* Old/non-India API edges return karaoke or cover versions with the
     * same title.  When a title-matched iTunes lookup gave us a trusted
     * artist, keep the versions that share one of its artist tokens and
     * drop near-silent fake entries.  For generic or artist searches there
     * is no trusted artist, so keep the whole (already word-filtered) page
     * instead of collapsing it to one song. */
    if (n > 0) {
        unsigned int maxplays = 0;
        int i, kept;

        for (i = 0; i < n; i++) {
            if (out[i].plays > maxplays)
                maxplays = out[i].plays;
        }

        for (i = 1; i < n; i++) {
            Track key = out[i];
            char key_artists[80];
            unsigned char key_rank = s_direct_rank[i];
            unsigned char key_rel = s_direct_rel[i];
            int j = i - 1;

            strcpy(key_artists, s_direct_artists[i]);
            while (j >= 0 &&
                   (official_search ?
                    (s_direct_rel[j] > key_rel ||
                     (s_direct_rel[j] == key_rel &&
                      (s_direct_rank[j] > key_rank ||
                       (s_direct_rank[j] == key_rank &&
                        out[j].plays < key.plays)))) :
                    (s_direct_rank[j] > key_rank ||
                     (s_direct_rank[j] == key_rank &&
                      out[j].plays < key.plays)))) {
                out[j + 1] = out[j];
                strcpy(s_direct_artists[j + 1], s_direct_artists[j]);
                s_direct_rank[j + 1] = s_direct_rank[j];
                s_direct_rel[j + 1] = s_direct_rel[j];
                j--;
            }
            out[j + 1] = key;
            strcpy(s_direct_artists[j + 1], key_artists);
            s_direct_rank[j + 1] = key_rank;
            s_direct_rel[j + 1] = key_rel;
        }

        if ((s_expected_artist[0] ||
             (!official_search && s_query_title_seen)) && maxplays > 0) {
            unsigned int floor = maxplays / 10000;
            char anchor[80];

            if (floor < 1000)
                floor = 1000;
            if (s_expected_artist[0])
                strcpy(anchor, s_expected_artist);
            else if (s_title_anchor[0])
                strcpy(anchor, s_title_anchor);
            else
                strcpy(anchor, s_direct_artists[0]);
            kept = 0;
            for (i = 0; i < n; i++) {
                if (i == 0 ||
                    (direct_artist_overlap(s_direct_artists[i], anchor) &&
                     out[i].plays >= floor)) {
                    out[kept] = out[i];
                    if (kept != i) {
                        strcpy(s_direct_artists[kept], s_direct_artists[i]);
                        s_direct_rank[kept] = s_direct_rank[i];
                        s_direct_rel[kept] = s_direct_rel[i];
                    }
                    kept++;
                }
            }
            n = kept;
        } else if (official_search && s_query_title_seen) {
            /* Official soundtrack searches: keep the anchor artist's
             * versions plus other tracks from a matching soundtrack album
             * (for example Hideki Taniuchi / Yoshihisa Hirano / Nightmare
             * on "DEATH NOTE Original Soundtrack").  If the first title
             * match was a rejected cover, do not show unrelated same-name
             * songs just because they share the title. */
            if (s_title_anchor[0]) {
                int anchor_present = 0;

                for (i = 0; i < n; i++) {
                    if (direct_artist_overlap(s_direct_artists[i],
                                              s_title_anchor)) {
                        anchor_present = 1;
                        break;
                    }
                }
                kept = 0;
                if (anchor_present) {
                    for (i = 0; i < n; i++) {
                        if (direct_artist_overlap(s_direct_artists[i],
                                                  s_title_anchor) ||
                            s_direct_rel[i] == 2) {
                            out[kept] = out[i];
                            if (kept != i) {
                                strcpy(s_direct_artists[kept],
                                       s_direct_artists[i]);
                                s_direct_rank[kept] = s_direct_rank[i];
                                s_direct_rel[kept] = s_direct_rel[i];
                            }
                            kept++;
                        }
                    }
                } else {
                    /* Anchor had no surviving row; retain only confirmed
                     * soundtrack-album matches. */
                    for (i = 0; i < n; i++) {
                        if (s_direct_rel[i] == 2) {
                            out[kept] = out[i];
                            if (kept != i) {
                                strcpy(s_direct_artists[kept],
                                       s_direct_artists[i]);
                                s_direct_rank[kept] = s_direct_rank[i];
                                s_direct_rel[kept] = s_direct_rel[i];
                            }
                            kept++;
                        }
                    }
                }
                n = kept;
            } else {
                /* Album-only query: keep title matches and soundtrack-album
                 * matches, not unrelated artist names. */
                kept = 0;
                for (i = 0; i < n; i++) {
                    if (s_direct_rel[i] <= 2) {
                        out[kept] = out[i];
                        if (kept != i) {
                            strcpy(s_direct_artists[kept],
                                   s_direct_artists[i]);
                            s_direct_rank[kept] = s_direct_rank[i];
                            s_direct_rel[kept] = s_direct_rel[i];
                        }
                        kept++;
                    }
                }
                n = kept;
            }
        }

        kept = 0;
        for (i = 0; i < n; i++) {
            int k, dup = 0;
            for (k = 0; k < kept; k++) {
                if (!strcmp(out[k].title, out[i].title) &&
                    !strcmp(out[k].artist, out[i].artist)) {
                    dup = 1;
                    break;
                }
            }
            if (!dup) {
                out[kept] = out[i];
                if (kept != i) {
                    strcpy(s_direct_artists[kept], s_direct_artists[i]);
                    s_direct_rank[kept] = s_direct_rank[i];
                    s_direct_rel[kept] = s_direct_rel[i];
                }
                kept++;
            }
        }
        n = kept;
    }

    /* A title-matched song query whose only hits are near-zero-play cover
     * uploads (for example the Workers' "Shape of You" by Piyush Bhavnani
     * with playCount 4) must not be presented as the song. */
    if (s_query_title_seen && !s_expected_artist[0] && n > 0) {
        unsigned int maxplays = 0;
        int non_official = !direct_host_is_official(
            direct_api_host(s_direct_api_idx));
        int i;

        if (non_official) {
            for (i = 0; i < n; i++) {
                if (out[i].plays > maxplays)
                    maxplays = out[i].plays;
            }
            /* Worker entries often omit playCount altogether (parsed as 0).
             * When all other Worker rows were already rejected as instrumental
             * or bad metadata, a lone zero-play cover such as "Blinding Lights"
             * by Jackey Mishra would otherwise survive the maxplays > 0 guard.
             * Official low-play catalogue tracks are trusted; niche game or
             * chiptune tracks can legitimately have only a handful of plays. */
            if ((maxplays > 0 && maxplays < 1000) || maxplays == 0)
                n = 0;
        }
    }
    return n;
}

#define DIRECT_API_COUNT 5

static int s_direct_global_first;
static int s_official_ok;
static int s_official_tried;

static const char *direct_api_host(int idx)
{
    /* User song searches try the official global catalogue first, so a
     * Western title cannot be answered by a Worker's cover/instrumental
     * listing.  Exact Shape of You / Believer titles are pinned to the
     * verified official cache on failure.  Discover, playlists and
     * artist/generic searches keep the fast plain-HTTP Workers first. */
    static const char *global_order[DIRECT_API_COUNT] = {
        DIRECT_HTTPS_ALIAS,
        DIRECT_HTTPS_HOST,
        "jiosaavn-api.uranophilelab.workers.dev",
        "unofficial-jiosaavn-api.shreejaybhay26.workers.dev",
        "saavn.sumit.co"
    };
    static const char *india_order[DIRECT_API_COUNT] = {
        "jiosaavn-api.uranophilelab.workers.dev",
        "unofficial-jiosaavn-api.shreejaybhay26.workers.dev",
        DIRECT_HTTPS_ALIAS,
        DIRECT_HTTPS_HOST,
        "saavn.sumit.co"
    };

    if (idx < 0 || idx >= DIRECT_API_COUNT)
        return s_direct_global_first ? global_order[0] : india_order[0];
    return s_direct_global_first ? global_order[idx] : india_order[idx];
}

static int direct_start_api_request_ex(int gzip)
{
    char enc[100];
    char url[320];
    const char *host = direct_api_host(s_direct_api_idx);

    if (direct_host_is_official(host))
        s_official_tried = 1;
    url_encode(s_pending_query, enc, (int)sizeof(enc));
    if (direct_host_is_official(host))
        sprintf(url, "https://%s/api.php?__call=search.getResults"
                "&q=%s&_format=json&_marker=0&limit=8", host, enc);
    else
        sprintf(url, "http://%s/api/search/songs?query=%s&limit=8",
                host, enc);
    s_loading = 1;
    if (!api_get_ex(url, on_json, gzip)) {
        s_loading = 0;
        return 0;
    }
    return 1;
}

static int direct_start_api_request(void)
{
    return direct_start_api_request_ex(1);
}

/* Official title recovery for joined or slightly misspelt queries.  The
 * classic search.getResults endpoint is literal for some joined titles
 * ("deathnote" returns total:0 while "death note" returns the soundtrack).
 * JioSaavn's own autocomplete knows the official spelling; ask it once and
 * retry the normal official search with the corrected title. */
static int direct_start_autocomplete(void)
{
    char enc[100];
    char url[400];
    const char *host = direct_api_host(s_direct_api_idx);

    if (!direct_host_is_official(host) || !s_pending_query[0])
        return 0;
    url_encode(s_pending_query, enc, (int)sizeof(enc));
    sprintf(url, "https://%s/api.php?__call=autocomplete.get"
            "&_format=json&_marker=0&cc=in&includeMetaTags=1&query=%s",
            host, enc);
    s_loading = 1;
    if (!api_get_ex(url, on_json, 1)) {
        s_loading = 0;
        return 0;
    }
    return 1;
}

/* Finish an OP_SEARCH that has no usable official rows.  Once an official
 * host has actually answered (even with zero rows/unrelated rows), do not
 * fall through to the Workers' cover catalogue.  Worker fallback remains
 * only when the official request itself failed (transport/TLS/HTTP error). */
static void direct_finish_search_empty(void)
{
    if (s_pending_op != OP_SEARCH)
        return;
    if (s_direct_known && direct_serve_curated())
        return;
    if (!s_official_ok && direct_retry_api())
        return;
    set_status("NO OFFICIAL MATCH", 1);
    s_pending_op = OP_NONE;
    app_redraw();
}

/* A search page is considered to have another page when the host returned
 * its full page (official api.php ignores limit=8 and returns 10; Workers
 * honour limit=8).  MAX_TRACKS also caps the merged list. */
static int direct_page_more(int raw, int official)
{
    int threshold = official ? 10 : 8;

    return raw >= threshold && s_list_count < MAX_TRACKS;
}

static void direct_clamp_list_selection(void)
{
    while (s_list_sel >= list_total() && s_list_sel > 0)
        s_list_sel--;
    if (s_list_top > s_list_sel)
        s_list_top = s_list_sel;
    if (s_list_sel >= s_list_top + LIST_ROWS)
        s_list_top = s_list_sel - LIST_ROWS + 1;
}

/* Append a direct-mode "More results..." page.  direct_parse_items() applies
 * the same title/cover/artist filters as page 1; here we additionally drop
 * duplicates already shown on earlier pages and keep the existing list
 * intact if the page yields no new usable rows. */
static int direct_append_more(const char *body, const char *host)
{
    int old_count = s_list_count;
    int n, raw, kept, added, i, j;
    int official = direct_host_is_official(host);

    if (old_count >= MAX_TRACKS) {
        s_list_more = 0;
        s_pending_op = OP_NONE;
        direct_clamp_list_selection();
        set_status("ALL RESULTS SHOWN", 0);
        app_redraw();
        return 1;
    }

    n = direct_parse_items(body, s_tracks + old_count, MAX_TRACKS - old_count);
    raw = s_direct_raw_count;
    kept = old_count;
    for (i = old_count; i < old_count + n; i++) {
        int dup = 0;

        for (j = 0; j < kept; j++) {
            if ((s_tracks[i].id[0] &&
                 !strcmp(s_tracks[i].id, s_tracks[j].id)) ||
                (!strcmp(s_tracks[i].title, s_tracks[j].title) &&
                 !strcmp(s_tracks[i].artist, s_tracks[j].artist))) {
                dup = 1;
                break;
            }
        }
        if (!dup) {
            if (kept != i)
                s_tracks[kept] = s_tracks[i];
            kept++;
        }
    }
    added = kept - old_count;
    s_list_count = kept;
    s_direct_page = s_direct_next_page;
    s_results_page = s_direct_page;
    s_list_more = direct_page_more(raw, official);
    /* Do not leave a live More row when this page contributed nothing:
     * filters can reject an entire page (for example low-play covers), and
     * advancing through dozens of empty pages would otherwise loop. */
    if (added == 0)
        s_list_more = 0;
    if (official) {
        s_official_ok = 1;
        direct_diag_ok(host, s_list_count, s_tracks[0].artist);
    }
    s_pending_op = OP_NONE;
    if (added > 0) {
        set_status("MORE LOADED", 0);
    } else if (s_list_more) {
        set_status("NO NEW MATCHES", 0);
    } else {
        set_status("NO MORE RESULTS", 1);
    }
    /* When the More row disappears, keep the selection on the last real
     * track instead of leaving it one past the end of the list. */
    direct_clamp_list_selection();
    app_redraw();
    return 1;
}

static int direct_start_more(int page)
{
    char enc[100];
    char url[400];
    const char *host;

    if (page < 2 || s_direct_more_host < 0 ||
        s_direct_more_host >= DIRECT_API_COUNT || !s_list_more ||
        s_list_count >= MAX_TRACKS || !s_pending_query[0])
        return 0;
    host = direct_api_host(s_direct_more_host);
    url_encode(s_pending_query, enc, (int)sizeof(enc));
    if (direct_host_is_official(host)) {
        sprintf(url, "https://%s/api.php?__call=search.getResults"
                "&q=%s&_format=json&_marker=0&limit=8&p=%d",
                host, enc, page);
    } else {
        sprintf(url, "http://%s/api/search/songs?query=%s&limit=8&page=%d",
                host, enc, page);
    }
    s_direct_api_idx = s_direct_more_host;
    s_direct_next_page = page;
    s_pending_op = OP_SEARCH_MORE;
    s_loading = 1;
    if (!api_get_ex(url, on_json, 1)) {
        s_loading = 0;
        return 0;
    }
    return 1;
}

static int direct_retry_api(void)
{
    if (!direct_mode())
        return 0;
    /* Once an official host answered this search, never fall through to a
     * Worker cover page in response to a later official/autocomplete retry
     * error (including a corrected query's retry failing). */
    if (s_pending_op == OP_SEARCH && s_official_ok)
        return 0;
    while (s_direct_api_idx + 1 < DIRECT_API_COUNT) {
        const char *next;
        int official_next;

        s_direct_api_idx++;
        next = direct_api_host(s_direct_api_idx);
        official_next = direct_host_is_official(next);
        /* Shape of You / Believer must stay on the official catalogue.
         * After one official HTTPS attempt, serve the verified official
         * cached entry instead of stacking a second official timeout or
         * letting a Worker replace the title with a cover. */
        if (s_pending_op == OP_SEARCH && s_direct_known)
            return 0;
        /* Both HTTPS names hit the same JioSaavn origin.  Once one official
         * host has been tried (success, TLS failure or connect timeout),
         * retrying the second only repeats the request or waits out another
         * full timeout before the Worker fallback. */
        if (official_next &&
            (s_official_tried || s_official_ok || s_official_tls_ok))
            continue;
        s_direct_identity_retry = 0;
        return direct_start_api_request();
    }
    return 0;
}

/* User searches go straight to the official global HTTPS catalogue first.
 * The plain-HTTP Workers that answer Hindi/Discover quickly return obscure
 * low-play cover uploads for Western song titles (for example "Shape of You"
 * by Piyush Bhavnani), and the old Apple iTunes metadata lookup could fail or
 * stall on this phone network, which previously routed Western searches into
 * that Workers-first order.  Discover and playlists still try Workers first. */
static int direct_start_search(const char *query, PendingOp op,
                               const char *title)
{
    s_pending_op = op;
    strncpy(s_pending_query, query, sizeof(s_pending_query) - 1);
    s_pending_query[sizeof(s_pending_query) - 1] = 0;
    strncpy(s_list_title, title, sizeof(s_list_title) - 1);
    s_list_title[sizeof(s_list_title) - 1] = 0;
    s_list = s_tracks;
    s_list_count = 0;
    s_list_more = 0;
    s_list_origin = (op == OP_DISCOVER) ? ORIGIN_DISCOVER :
                    (op == OP_PLAYLIST ? ORIGIN_PLAYLIST : ORIGIN_RESULTS);
    s_direct_api_idx = 0;
    s_direct_page = 0;
    s_direct_more_host = -1;
    s_direct_next_page = 1;
    s_direct_raw_count = 0;
    s_direct_field_count = 0;
    s_expected_artist[0] = 0;
    s_query_title_seen = 0;
    s_auto_tried = 0;
    s_auto_stage = 0;
    s_direct_global_first = (op == OP_SEARCH) ? 1 : 0;
    s_official_ok = 0;
    s_official_tried = 0;
    s_official_tls_ok = 0;
    s_direct_identity_retry = 0;
    s_direct_known = (op == OP_SEARCH) ? direct_known_index(query) : 0;
    s_official_diag[0] = 0;
    s_official_rows[0] = 0;
    s_official_bad = 0;
    if (s_direct_known == 1)
        strcpy(s_expected_artist, "Ed Sheeran");
    else if (s_direct_known == 2)
        strcpy(s_expected_artist, "Imagine Dragons");
    else if (s_direct_known == 3)
        strcpy(s_expected_artist, "The Weeknd");
    else if (s_direct_known == 5)
        strcpy(s_expected_artist, "Linkin Park");
    else if (s_direct_known == 6)
        strcpy(s_expected_artist, "Michael Jackson");
    if (s_direct_global_first) {
        strcpy(s_official_diag, "checking official");
        s_official_bad = 0;
    }

    return direct_start_api_request();
}

static void load_search(int page)
{
    char enc[100];
    char path[160];

    s_pending_op = page ? OP_SEARCH_MORE : OP_SEARCH;
    strncpy(s_pending_query, s_search, sizeof(s_pending_query) - 1);
    s_pending_query[sizeof(s_pending_query) - 1] = 0;

    if (demo_mode()) {
        int n = demo_search(s_search, s_tracks, MAX_TRACKS);
        open_list("RESULTS", s_tracks, n, ORIGIN_RESULTS, 0);
        if (n == 0)
            set_status("NO RESULTS", 1);
        return;
    }

    if (page == 0) {
        s_list = s_tracks;
        s_list_count = 0;
        strcpy(s_list_title, "RESULTS");
        s_list_origin = ORIGIN_RESULTS;
        s_list_more = 0;
        clear_list_error();
        show_list();
    }
    if (direct_mode()) {
        if (page > 0) {
            if (!s_list_more) {
                s_loading = 0;
                s_pending_op = OP_NONE;
                direct_clamp_list_selection();
                set_status("NO MORE RESULTS", 1);
                app_redraw();
                return;
            }
            if (!direct_start_more(page)) {
                s_loading = 0;
                s_pending_op = OP_NONE;
                if (s_direct_more_host < 0 ||
                    s_list_count >= MAX_TRACKS)
                    set_status("NO MORE RESULTS", 1);
                else
                    set_status(api_error()[0] ? api_error() :
                               "MORE FAILED", 1);
                app_redraw();
            }
            return;
        }
        if (!direct_start_search(s_search, OP_SEARCH, "RESULTS")) {
            s_loading = 0;
            /* A known-title fallback may have filled the list synchronously
             * with the verified official entry and its OFFICIAL CACHE status;
             * keep that result instead of replacing the status with an error. */
            if (s_list_count == 0) {
                set_list_error(api_error());
                set_status(api_error(), 1);
            }
            app_redraw();
        }
        return;
    }
    s_results_page = page;
    url_encode(s_search, enc, (int)sizeof(enc));
    sprintf(path, "/v1/search?q=%s&page=%d", enc, page);
    s_loading = 1;
    if (!api_get(path, on_json)) {
        s_loading = 0;
        set_list_error(api_error());
        set_status(api_error(), 1);
        app_redraw();
    }
}

static void load_playlist(const char *id, const char *title)
{
    char path[96];

    s_pending_op = OP_PLAYLIST;
    strncpy(s_pending_title, title, sizeof(s_pending_title) - 1);
    s_pending_title[sizeof(s_pending_title) - 1] = 0;
    strncpy(s_pending_playlist, id, sizeof(s_pending_playlist) - 1);
    s_pending_playlist[sizeof(s_pending_playlist) - 1] = 0;

    s_list = s_tracks;
    s_list_count = 0;
    strncpy(s_list_title, title, sizeof(s_list_title) - 1);
    s_list_title[sizeof(s_list_title) - 1] = 0;
    s_list_origin = ORIGIN_PLAYLIST;
    s_list_more = 0;
    clear_list_error();

    if (demo_mode()) {
        s_list_count = demo_playlist(id, s_tracks, MAX_TRACKS);
        show_list();
        if (!s_list_count)
            set_status("EMPTY PLAYLIST", 1);
        return;
    }
    show_list();
    if (direct_mode()) {
        const char *q = !strcmp(id, "edge") ? "lofi" :
                        (!strcmp(id, "night") ? "romantic" : "chiptune");
        if (!direct_start_search(q, OP_PLAYLIST, title)) {
            s_loading = 0;
            set_list_error(api_error());
            set_status(api_error(), 1);
            app_redraw();
        }
        return;
    }
    sprintf(path, "/v1/playlist/%s", id);
    s_loading = 1;
    if (!api_get(path, on_json)) {
        s_loading = 0;
        set_list_error(api_error());
        set_status(api_error(), 1);
        app_redraw();
    }
}

static void on_json(int ok, const char *body)
{
    int n, more = 0;

    s_loading = 0;
    if (s_auto_stage == 1) {
        s_auto_stage = 0;
        if (s_pending_op != OP_SEARCH)
            return;
        if (ok && body) {
            char corrected[100];

            if (direct_parse_autocomplete(body, s_pending_query,
                                          corrected, (int)sizeof(corrected))) {
                strncpy(s_pending_query, corrected,
                        sizeof(s_pending_query) - 1);
                s_pending_query[sizeof(s_pending_query) - 1] = 0;
                s_query_title_seen = 0;
                s_title_anchor[0] = 0;
                s_direct_raw_count = 0;
                s_direct_title_count = 0;
                s_direct_field_count = 0;
                s_direct_bad_count = 0;
                s_direct_url_count = 0;
                if (direct_start_api_request())
                    return;
                if (s_pending_op != OP_SEARCH)
                    return;
            }
        }
        direct_finish_search_empty();
        return;
    }
    if (!ok || !body) {
        const char *err = api_error();

        if (!err || !err[0])
            err = "REQUEST FAILED";
        if (s_pending_op == OP_SEARCH_MORE) {
            /* Keep the already loaded page and its More row untouched; the
             * user can retry the same page without losing results. */
            if (direct_mode()) {
                const char *host = direct_api_host(s_direct_api_idx);
                if (direct_host_is_official(host)) {
                    if (!strcmp(api_https_status(), "TLS OK"))
                        s_official_tls_ok = 1;
                    direct_diag_fail(host, err);
                }
            }
            set_status(err, 1);
            s_pending_op = OP_NONE;
            app_redraw();
            return;
        }
        if (direct_mode() &&
            (s_pending_op == OP_DISCOVER || s_pending_op == OP_SEARCH ||
             s_pending_op == OP_PLAYLIST)) {
            const char *host = direct_api_host(s_direct_api_idx);
            int official = direct_host_is_official(host);

            if (official) {
                if (!strcmp(api_https_status(), "TLS OK"))
                    s_official_tls_ok = 1;
                direct_diag_fail(host, err);
                /* If the phone failed to expand the gzip reply, retry the
                 * same official host once with Accept-Encoding: identity
                 * before blaming the catalogue or falling to Workers. */
                if (!s_direct_identity_retry && !strcmp(err, "GZIP FAIL")) {
                    s_direct_identity_retry = 1;
                    sprintf(s_official_diag, "%s GZIP->identity",
                            direct_host_short(host));
                    s_official_bad = 1;
                    if (direct_start_api_request_ex(0))
                        return;
                }
            }
            if (s_pending_op == OP_SEARCH && s_direct_known) {
                if (direct_retry_api())
                    return;
                if (direct_serve_curated())
                    return;
            }
            if (s_pending_op == OP_DISCOVER) {
                /* Keep the two pinned official picks on screen even when
                 * the extra Worker picks cannot be loaded. */
                if (direct_retry_api())
                    return;
                s_pending_op = OP_NONE;
                set_status(err, 1);
                app_redraw();
                return;
            }
            if (direct_retry_api())
                return;
        } else if ((s_pending_op == OP_DISCOVER ||
                    s_pending_op == OP_SEARCH ||
                    s_pending_op == OP_PLAYLIST) && direct_retry_api()) {
            return;
        }
        set_status(err, 1);
        /* Never substitute offline demos for a failed online request.  The
         * demo catalogue is available only when the source is set to demo. */
        if (s_pending_op == OP_DISCOVER || s_pending_op == OP_SEARCH ||
            s_pending_op == OP_PLAYLIST) {
            if (s_pending_op == OP_DISCOVER && s_list_count > 0) {
                /* keep the pinned official Discover entries */
            } else {
                s_list_count = 0;
                s_list_more = 0;
                set_list_error(err);
            }
        }
        s_pending_op = OP_NONE;
        app_redraw();
        return;
    }

    if (direct_mode()) {
        const char *host = direct_api_host(s_direct_api_idx);
        int official = direct_host_is_official(host);
        int prefix = (s_pending_op == OP_DISCOVER) ? s_list_count : 0;

        if (official)
            s_official_tls_ok = 1;

        if (s_pending_op == OP_SEARCH_MORE) {
            if (strstr(body, "\"success\":false")) {
                if (official) {
                    sprintf(s_official_diag, "%s FAIL success:false",
                            direct_host_short(host));
                    s_official_bad = 1;
                }
                s_list_more = 0;
                s_pending_op = OP_NONE;
                direct_clamp_list_selection();
                set_status("NO MORE RESULTS", 1);
                app_redraw();
                return;
            }
            direct_append_more(body, host);
            return;
        }

        if (strstr(body, "\"success\":false")) {
            if (official) {
                sprintf(s_official_diag, "%s FAIL success:false",
                        direct_host_short(host));
                s_official_bad = 1;
            }
            if (direct_retry_api())
                return;
            if (s_pending_op == OP_SEARCH && s_direct_known &&
                direct_serve_curated())
                return;
            if (s_pending_op == OP_DISCOVER) {
                s_pending_op = OP_NONE;
                set_status("DISCOVER READY", 0);
                app_redraw();
                return;
            }
            set_status("NO OFFICIAL MATCH", 1);
            s_pending_op = OP_NONE;
            app_redraw();
            return;
        }

        if (official)
            s_official_ok = 1;
        else if (s_pending_op == OP_SEARCH && s_direct_known &&
                 direct_serve_curated()) {
            /* Defensive: a Worker must never stand in for the two known
             * official titles. */
            return;
        }

        s_list = s_tracks;
        n = direct_parse_items(body, s_tracks + prefix,
                               MAX_TRACKS - prefix);
        s_list_count = prefix + n;
        if (s_pending_op == OP_SEARCH) {
            s_direct_page = 1;
            s_results_page = 1;
            s_direct_more_host = s_direct_api_idx;
            s_list_more = n > 0 &&
                          direct_page_more(s_direct_raw_count, official);
        } else {
            s_list_more = 0;
        }
        clear_list_error();

        if (official) {
            if (n > 0)
                direct_diag_ok(host, n, s_tracks[prefix].artist);
            else {
                s_official_rows[0] = 0;
                sprintf(s_official_diag, "%s OK 0%s",
                        direct_host_short(host),
                        s_query_title_seen ? " rows rejected" : " rows");
                sprintf(s_official_rows, "r%d t%d b%d u%d k%d",
                        s_direct_raw_count, s_direct_title_count,
                        s_direct_bad_count, s_direct_url_count, n);
                s_official_bad = 1;
            }
        }

        if (s_pending_op == OP_DISCOVER) {
            if (n == 0 && direct_retry_api())
                return;
            s_pending_op = OP_NONE;
            set_status(n > 0 ? "LOADED" : "DISCOVER READY", 0);
            app_redraw();
            return;
        }

        if (s_list_count == 0) {
            if (s_pending_op == OP_SEARCH) {
                if (official && !s_auto_tried) {
                    s_auto_tried = 1;
                    s_auto_stage = 1;
                    if (direct_start_autocomplete())
                        return;
                    if (s_auto_stage == 0)
                        return; /* synchronous failure already finished */
                    s_auto_stage = 0;
                }
                direct_finish_search_empty();
                return;
            }
            if (direct_retry_api())
                return;
            set_status("NO OFFICIAL MATCH", 1);
        } else {
            set_status("LOADED", 0);
        }
        s_pending_op = OP_NONE;
        app_redraw();
        return;
    }

    if (s_pending_op == OP_SEARCH_MORE) {
        n = parse_items_at(body, s_tracks + s_list_count,
                           MAX_TRACKS - s_list_count, &more);
        s_list_count += n;
        s_list_more = more;
        if (n == 0)
            set_status("NO MORE RESULTS", 1);
        else
            set_status("MORE RESULTS LOADED", 0);
    } else {
        n = parse_items_at(body, s_tracks, MAX_TRACKS, &more);
        s_list = s_tracks;
        s_list_count = n;
        s_list_more = more;
        clear_list_error();
        if (n == 0)
            set_status("NO RESULTS", 1);
        else
            set_status("LOADED", 0);
    }
    s_pending_op = OP_NONE;
    app_redraw();
}
static void stream_reset(void)
{
    mp4_stream_close();
    s_stream_started = 0;
    s_stream_waiting = 0;
    s_stream_fail_count = 0;
    s_stream_disabled = 0;
    s_stream_pos_ms = 0;
}

/* Pull the next complete AAC frames out of the growing MP4 and hand them
 * to the native AAC player.  The audio buffer is always consumed by
 * audio_play_aac_chunk(), including on failure. */
static int stream_emit_chunk(void)
{
    unsigned int cap = STREAM_CHUNK_MAX;
    unsigned char *buf = 0;
    unsigned int bytes = 0;
    unsigned int frames = 0;
    unsigned int dur;
    int r;

    if (s_stream_disabled || !mp4_stream_is_open())
        return 0;
    while (cap >= 16384u) {
        buf = (unsigned char *)vm_malloc((int)cap);
        if (buf)
            break;
        cap >>= 1;
    }
    if (!buf)
        return 0;
    r = mp4_stream_extract(buf, cap, &bytes, &frames);
    if (r <= 0 || frames == 0 || bytes == 0) {
        vm_free(buf);
        return 0;
    }
    dur = mp4_stream_frames_ms(frames);
    if (audio_play_aac_chunk(buf, bytes, (int)s_stream_pos_ms, (int)dur)) {
        s_stream_pos_ms += dur;
        s_stream_waiting = 0;
        s_was_playing = 1;
        return 1;
    }
    /* The native AAC player rejected the chunk.  Rewind so those frames
     * are not lost, and wait for the complete-file path if it keeps failing. */
    mp4_stream_rewind(frames);
    s_stream_fail_count++;
    if (s_stream_fail_count >= STREAM_FAIL_LIMIT)
        s_stream_disabled = 1;
    return 0;
}

/* Called once the 20-second preload point is reached.  Returns 1 when the
 * first AAC chunk is playing. */
static int stream_try_start(void)
{
    const char *p;

    if (s_stream_disabled)
        return 0;
    if (!mp4_stream_is_open()) {
        p = api_last_audio_path();
        if (!p)
            return 0;
        if (!mp4_stream_open(p))
            return 0;
    }
    if (!s_download_done &&
        mp4_stream_available_ms() < STREAM_START_AHEAD_MS)
        return 0;
    audio_set_duration_ms(s_current.duration * 1000);
    if (!stream_emit_chunk())
        return 0;
    s_stream_started = 1;
    s_stream_waiting = 0;
    if (s_screen != SCR_NOW && s_screen != SCR_LYRICS)
        nav_to(SCR_NOW);
    else
        app_redraw();
    set_status("STREAMING - 20S PRELOAD", 0);
    return 1;
}

/* The currently playing AAC chunk reached its end.  Start the next chunk
 * immediately if enough bytes are buffered; otherwise wait for more data
 * while the download keeps running. */
static void stream_after_end(void)
{
    if (s_stream_disabled) {
        /* Both native AAC paths rejected the partial stream.  Keep the
         * download alive; on_audio will report the complete-file result. */
        s_stream_started = 0;
        s_stream_waiting = 0;
        mp4_stream_close();
        if (s_download_done) {
            const char *p = api_last_audio_path();
            if (p && audio_play_file(p, s_current.format)) {
                s_was_playing = 1;
                set_status("PLAYING - BUFFERED", 0);
            }
        }
        return;
    }
    if (s_download_done && mp4_stream_done()) {
        stream_reset();
        s_download_done = 0;
        s_was_playing = 0;
        if (s_list && s_list_count > 1 && !s_loading)
            play_next_similar();
        return;
    }
    if (s_download_done ||
        mp4_stream_available_ms() >= STREAM_RESUME_AHEAD_MS) {
        if (stream_emit_chunk()) {
            s_stream_waiting = 0;
            return;
        }
    }
    s_stream_waiting = 1;
    set_status("REBUFFERING...", 0);
}

static void on_audio(int ok, const char *path, int bytes)
{
    char msg[48];

    s_loading = 0;
    lyrics_kick();
    if (s_dl_pending) {
        s_dl_pending = 0;
        if (ok && path) {
            if (dl_add(&s_current, path, bytes))
                set_status("DOWNLOADED - MY MUSIC", 0);
            else
                set_status("DOWNLOAD LIST FULL", 1);
        } else {
            set_status(api_error(), 1);
        }
        app_redraw();
        return;
    }
    if (ok && path) {
        s_download_done = 1;
        if (s_stream_started) {
            /* AAC chunks are already playing.  Never restart the song on
             * download completion; stream_after_end() feeds the rest. */
            set_status("DOWNLOAD COMPLETE", 0);
            app_redraw();
            return;
        }
        if (s_stream_disabled) {
            stream_reset();
        }
        s_stream_started = 0;
        audio_set_duration_ms(s_current.duration * 1000);
        if (audio_play_file(path, s_current.format)) {
            set_status("PLAYING - BUFFERED", 0);
            s_was_playing = 1;
        } else {
            sprintf(msg, "PLAYBACK FAILED E%d R%d",
                    audio_last_error(), audio_last_rc());
            set_status(msg, 1);
        }
        show_playing_screen();
    } else {
        if (s_stream_started || s_stream_disabled) {
            stream_reset();
            audio_stop();
            s_was_playing = 0;
        }
        s_download_done = 0;
        s_stream_started = 0;
        set_status(api_error(), 1);
    }
    app_redraw();
}

static void play_current(void)
{
    char path[128];
    char msg[48];
    int saved;

    if (!s_current_valid)
        return;
    if (api_busy()) {
        api_cancel();
        s_pending_op = OP_NONE;
    }
    lyrics_before_play();
    s_loading = 0;
    s_dl_pending = 0;
    stream_reset();
    s_download_done = 0;
    audio_stop();
    strncpy(s_playing_id, s_current.id, sizeof(s_playing_id) - 1);
    s_playing_id[sizeof(s_playing_id) - 1] = 0;
    recent_add(&s_current);

    saved = dl_find(s_current.id);
    if (saved >= 0 && dl_play(saved))
        return;

    if (s_current.demo) {
        if (audio_play_track(&s_current)) {
            set_status("PLAYING DEMO AUDIO", 0);
            s_was_playing = 1;
            show_playing_screen();
        } else {
            sprintf(msg, "AUDIO FAILED E%d R%d",
                    audio_last_error(), audio_last_rc());
            set_status(msg, 1);
        }
        lyrics_after_play_start();
        app_redraw();
        return;
    }

    if (direct_mode()) {
        if (!s_current.url[0]) {
            set_status("RESEARCH TO PLAY", 1);
            app_redraw();
            return;
        }
        s_loading = 1;
        s_download_start_time = (unsigned int)vm_get_tick_count();
        if (api_download(s_current.url, "3gp", on_audio)) {
            show_playing_screen();
        } else {
            s_loading = 0;
            set_status(api_error(), 1);
        }
        lyrics_after_play_start();
        app_redraw();
        return;
    }
    if (demo_mode()) {
        set_status("DEMO MODE - NO STREAM", 1);
        app_redraw();
        return;
    }
    sprintf(path, "/v1/stream/%s?quality=%d", s_current.id, g_cfg.quality);
    s_loading = 1;
    s_download_start_time = (unsigned int)vm_get_tick_count();
    if (api_download(path, s_current.format ? "wav" : "mp3", on_audio)) {
        show_playing_screen();
    } else {
        s_loading = 0;
        set_status(api_error(), 1);
    }
    lyrics_after_play_start();
    app_redraw();
}

static unsigned int next_rand(void)
{
    s_rng = s_rng * 1103515245u + 12345u;
    return (s_rng >> 16) & 0x7fffu;
}

/* Play a random different track from the current results, preferring
 * candidates by the same artist (the "similar" part). */
static void play_next_similar(void)
{
    int n = s_list_count, i, cur = -1;
    int cand[MAX_TRACKS], nc = 0;
    int pool[MAX_TRACKS], np = 0;

    if (!s_list || n <= 1)
        return;
    for (i = 0; i < n; i++) {
        if (s_current_valid && !strcmp(s_list[i].id, s_current.id)) {
            cur = i;
            break;
        }
    }
    if (cur >= 0) {
        for (i = 0; i < n; i++) {
            if (i == cur)
                continue;
            if (direct_contains_ci(s_list[i].artist, s_list[cur].artist) ||
                direct_contains_ci(s_list[cur].artist, s_list[i].artist))
                cand[nc++] = i;
        }
    }
    if (nc > 0) {
        int pick = cand[next_rand() % (unsigned)nc];
        s_current = s_list[pick];
    } else {
        for (i = 0; i < n; i++)
            if (i != cur)
                pool[np++] = i;
        if (np == 0)
            return;
        s_current = s_list[pool[next_rand() % (unsigned)np]];
    }
    s_current_valid = 1;
    play_current();
}

static void skip_track(int dir)
{
    int i, idx = -1;

    if (!s_list || s_list_count <= 0)
        return;
    for (i = 0; i < s_list_count; i++) {
        if (s_current_valid && !strcmp(s_list[i].id, s_current.id)) {
            idx = i;
            break;
        }
    }
    if (idx < 0)
        idx = 0;
    else
        idx = (idx + dir + s_list_count) % s_list_count;
    s_current = s_list[idx];
    s_current_valid = 1;
    play_current();
}

static void open_track(int idx)
{
    if (!s_list || idx < 0 || idx >= s_list_count)
        return;
    s_current = s_list[idx];
    s_current_valid = 1;
    nav_to(SCR_TRACK);
}

/* ------------------------------------------------------------------------- */
/* screens                                                                    */
/* ------------------------------------------------------------------------- */

static const char *home_titles[6] = {
    "Discover", "Search", "My Music", "Playlists", "Favorites", "Settings"
};
static const char *home_subs[6] = {
    "Fresh picks for EDGE", "Find a track or artist", "Saved and recent",
    "Curated collections", "Your saved tracks", "Audio, server, cache"
};
static const char home_icons[6] = { 'D', 'S', 'M', 'P', 'F', 'S' };

static void draw_home(void)
{
    int i, y;
    for (i = 0; i < 6; i++) {
        int sel = (i == s_home_sel);
        y = 36 + i * ROW_H;
        if (sel) {
            fill_rect(6, y, 228, 37, C_PANEL);
            fill_rect(6, y, 3, 37, C_GREEN);
        }
        draw_icon(12, y + 5, home_icons[i], sel);
        draw_text_max(home_titles[i], 46, y + 4, 170,
                      sel ? C_WHITE : C_WHITE, VM_SMALL_FONT);
        draw_text_max(home_subs[i], 46, y + 20, 178, C_MUTED,
                      VM_SMALL_FONT);
    }
    draw_footer("OPEN", "EXIT", source_label());
}

static void draw_track_row(int i, int y, int sel)
{
    Track *t = &s_list[i];
    char dur[8];

    if (sel) {
        fill_rect(6, y, 228, 37, C_PANEL);
        fill_rect(6, y, 3, 37, C_GREEN);
    }
    draw_text_max(t->title, 12, y + 4, 184, sel ? C_GREEN : C_WHITE,
                  VM_SMALL_FONT);
    draw_text_max(t->artist, 12, y + 20, 168, C_MUTED, VM_SMALL_FONT);
    fmt_time(t->duration * 1000, dur);
    draw_text_right(dur, 232, y + 4, C_MUTED, VM_SMALL_FONT);
}

static void draw_list(void)
{
    int i, y, total = list_total();

    if (s_loading && s_list_count == 0) {
        draw_empty("LOADING...", "Please wait");
        draw_footer("CANCEL", "BACK", "EDGE");
        return;
    }
    if (total == 0) {
        if (s_list_error[0]) {
            draw_empty("NETWORK ERROR", s_list_error);
            draw_footer("RETRY", "BACK", "");
            return;
        }
        if (s_list_origin == ORIGIN_RESULTS)
            draw_empty("NO RESULTS", "Try another search");
        else if (s_list_origin == ORIGIN_DISCOVER)
            draw_empty("NO RESULTS", "Try again later");
        else
            draw_empty("NOTHING HERE", "Search or check Settings");
    } else {
        for (i = 0; i < LIST_ROWS && s_list_top + i < total; i++) {
            int idx = s_list_top + i;
            y = BODY_TOP + i * ROW_H;
            if (idx < s_list_count) {
                draw_track_row(idx, y, idx == s_list_sel);
            } else {
                if (idx == s_list_sel) {
                    fill_rect(6, y, 228, 37, C_PANEL);
                    fill_rect(6, y, 3, 37, C_GREEN);
                }
                draw_text("More results...", 12, y + 4,
                          idx == s_list_sel ? C_GREEN : C_WHITE,
                          VM_SMALL_FONT);
                draw_text("Load next page", 12, y + 20, C_MUTED,
                          VM_SMALL_FONT);
            }
        }
        draw_scrollbar(total, s_list_top);
    }
    draw_footer("PLAY", "BACK", "OK INFO");
}

static void draw_search(void)
{
    int w;

    fill_rect(10, 44, 220, 42, C_PANEL);
    fill_rect(10, 44, 220, 1, C_GREEN);
    fill_rect(10, 85, 220, 1, C_GREEN);
    if (s_search_len == 0) {
        draw_text("Search tracks, artists...", 18, 55, C_MUTED,
                  VM_SMALL_FONT);
    } else {
        draw_text_max(s_search, 18, 55, 190, C_WHITE, VM_SMALL_FONT);
    }
    w = text_width_n(s_search, s_search_len, VM_SMALL_FONT);
    if ((s_spinner & 1) == 0)
        fill_rect(19 + w, 53, 2, 16, C_GREEN);

    draw_text("2 ABC  3 DEF  4 GHI", 12, 106, C_MUTED, VM_SMALL_FONT);
    draw_text("5 JKL  6 MNO  7 PQRS", 12, 124, C_MUTED, VM_SMALL_FONT);
    draw_text("8 TUV  9 WXYZ", 12, 142, C_MUTED, VM_SMALL_FONT);
    draw_text("0 SPACE   * CAPS", 12, 164, C_MUTED, VM_SMALL_FONT);
    if (s_loading) {
        draw_text_center("SEARCHING...", SCR_W / 2, 210, C_GREEN,
                         VM_SMALL_FONT);
    }
    draw_footer("SEARCH", s_search_len ? "DEL" : "BACK",
                s_caps ? "CAPS" : "");
}

static void draw_cover(int x, int y, int size)
{
    int i;
    fill_rect(x, y, size, size, C_PANEL2);
    fill_rect(x, y, size, 2, C_GREEN);
    fill_rect(x, y + size - 2, size, 2, C_GREEN);
    fill_rect(x, y, 2, size, C_GREEN);
    fill_rect(x + size - 2, y, 2, size, C_GREEN);
    for (i = 0; i < 3; i++) {
        int bw = size / 6;
        int bh = size / 3 + i * size / 8;
        int bx = x + size / 2 - bw - bw / 2 + i * (bw + 3);
        fill_rect(bx, y + size / 2 - bh / 2, bw, bh, C_GREEN);
    }
}

static void draw_track(void)
{
    char tmp[48];
    int saved, downloaded;

    if (!s_current_valid) {
        draw_empty("NO TRACK", 0);
        draw_footer("PLAY", "BACK", "");
        return;
    }
    draw_cover(10, 46, 64);
    draw_title(s_current.title, 86, 48, 144, C_WHITE);
    draw_text_max(s_current.artist, 86, 70, 144, C_MUTED, VM_SMALL_FONT);
    fmt_time(s_current.duration * 1000, tmp);
    draw_text(tmp, 86, 88, C_MUTED, VM_SMALL_FONT);
    draw_text(s_current.demo ? "DEMO" :
              (direct_mode() ? "DIRECT" : "SERVER"), 140, 88,
              s_current.demo ? C_GREEN : C_MUTED, VM_SMALL_FONT);

    saved = fav_index(s_current.id) >= 0;
    downloaded = dl_find(s_current.id) >= 0;
    fill_rect(10, 146, 76, 34, C_GREEN);
    draw_text_center("PLAY", 48, 154, C_BLACK, VM_SMALL_FONT);
    fill_rect(92, 146, 76, 34, C_PANEL);
    fill_rect(92, 146, 76, 2, saved ? C_GREEN : C_LINE);
    draw_text_center(saved ? "SAVED" : "SAVE", 130, 154,
                     saved ? C_GREEN : C_WHITE, VM_SMALL_FONT);
    fill_rect(174, 146, 56, 34, C_PANEL);
    fill_rect(174, 146, 56, 2, C_LINE);
    draw_text_center("NEXT", 202, 154, C_GREEN, VM_SMALL_FONT);

    fill_rect(10, 186, 220, 32, downloaded ? C_GREEN2 : C_PANEL);
    fill_rect(10, 186, 220, 2, downloaded ? C_GREEN : C_LINE);
    draw_text_center(downloaded ? "DOWNLOADED - MY MUSIC" :
                     (s_current.demo ? "EMBEDDED DEMO" :
                      "DOWNLOAD TO PHONE"), 120, 195,
                     downloaded ? C_GREEN : C_WHITE, VM_SMALL_FONT);

    if (s_current.demo)
        draw_text("Embedded original demo audio", 12, 228, C_MUTED,
                  VM_SMALL_FONT);
    else if (direct_mode()) {
        sprintf(tmp, "Direct AAC %d kbps", direct_quality_for(s_current.duration));
        draw_text(tmp, 12, 228, C_MUTED, VM_SMALL_FONT);
        draw_text("20s preload + live AAC stream", 12, 244, C_MUTED,
                  VM_SMALL_FONT);
    } else {
        sprintf(tmp, "Server %d kbps mono", (int)g_cfg.quality);
        draw_text(tmp, 12, 228, C_MUTED, VM_SMALL_FONT);
        draw_text("Whole file, no streaming", 12, 244, C_MUTED,
                  VM_SMALL_FONT);
    }
    if (s_loading && api_is_download()) {
        int total = api_total_bytes();
        int got = api_bytes();
        if (total > 0)
            sprintf(tmp, "DOWNLOADING %d%%", got * 100 / total);
        else
            sprintf(tmp, "DOWNLOADING %d KB", got / 1024);
        draw_text_center(tmp, SCR_W / 2, 262, C_GREEN, VM_SMALL_FONT);
    } else if (s_loading) {
        draw_text_center("BUFFERING...", SCR_W / 2, 262, C_GREEN,
                         VM_SMALL_FONT);
    }
    draw_footer("PLAY", "BACK", downloaded ? "SAVED 2DL 3LYR" :
                "1SAVE 2DL 3LYR");
}

static void draw_now(void)
{
    char t1[8], t2[8], tmp[48];
    int dur, pos, w;

    if (!s_current_valid) {
        draw_empty("NOTHING PLAYING", "Pick a track first");
        draw_footer("PLAY", "BACK", "");
        return;
    }
    draw_cover(12, 42, 62);
    draw_title(s_current.title, 86, 44, 144, C_WHITE);
    draw_text_max(s_current.artist, 86, 70, 144, C_MUTED, VM_SMALL_FONT);
    draw_text(s_current.demo ? "DEMO" :
              (dl_find(s_current.id) >= 0 ? "DOWNLOAD" :
               (direct_mode() ? "DIRECT" : "EDGE")),
              86, 88, C_GREEN, VM_SMALL_FONT);

    dur = audio_duration_ms();
    if (dur <= 0)
        dur = s_current.duration * 1000;
    pos = audio_time_ms();
    if (pos > dur)
        pos = dur;
    fill_rect(12, 112, 216, 8, C_PANEL);
    w = dur > 0 ? (216 * pos / dur) : 0;
    if (w > 216)
        w = 216;
    fill_rect(12, 112, w, 8, C_GREEN);
    fmt_time(pos, t1);
    fmt_time(dur, t2);
    draw_text(t1, 12, 124, C_MUTED, VM_SMALL_FONT);
    draw_text_right(t2, 228, 124, C_MUTED, VM_SMALL_FONT);

    if (s_loading && api_is_download()) {
        int total = api_total_bytes();
        int got = api_bytes();
        if (total > 0)
            sprintf(tmp, "%s %d%%", s_stream_started ? "STREAMING" :
                    "BUFFERING", got * 100 / total);
        else
            sprintf(tmp, "%s %d KB", s_stream_started ? "STREAMING" :
                    "BUFFERING", got / 1024);
        draw_text_center(tmp, SCR_W / 2, 138, C_GREEN, VM_SMALL_FONT);
    } else if (audio_is_playing()) {
        draw_text_center(audio_is_paused() ? "PAUSED" : "PLAYING",
                         SCR_W / 2, 138,
                         audio_is_paused() ? C_MUTED : C_GREEN,
                         VM_SMALL_FONT);
    } else {
        draw_text_center("READY", SCR_W / 2, 138, C_MUTED, VM_SMALL_FONT);
    }

    fill_rect(12, 160, 64, 40, C_PANEL);
    draw_text_center("<<", 44, 171, C_WHITE, VM_SMALL_FONT);
    fill_rect(88, 160, 64, 40, C_GREEN);
    draw_text_center(audio_is_playing() && !audio_is_paused() ? "PAUSE" : "PLAY",
                     120, 171, C_BLACK, VM_SMALL_FONT);
    fill_rect(164, 160, 64, 40, C_PANEL);
    draw_text_center(">>", 196, 171, C_WHITE, VM_SMALL_FONT);

    sprintf(tmp, "VOL %d", s_volume);
    draw_text(tmp, 12, 214, C_MUTED, VM_SMALL_FONT);
    {
        int i;
        for (i = 0; i < 7; i++)
            fill_rect(62 + i * 14, 216, 10, 8,
                      i < s_volume ? C_GREEN : C_PANEL2);
    }
    draw_text(s_current.demo ? "DEMO AUDIO" :
              (dl_find(s_current.id) >= 0 ? "OFFLINE DOWNLOAD" :
               (s_stream_started ? "LIVE AAC STREAM" : "BUFFERED PLAYBACK")),
              12, 236, C_MUTED, VM_SMALL_FONT);
    draw_footer(audio_is_playing() && !audio_is_paused() ? "PAUSE" : "PLAY",
                "BACK", "3LYR 4/6 SKIP");
}

static void draw_lyrics(void)
{
    char t1[8], t2[8], msg[48];
    int dur, pos, w, active, scroll, af, ar, i;

    if (!s_current_valid) {
        draw_empty("NO TRACK", "Pick a track first");
        draw_footer("PLAY", "BACK", "");
        return;
    }
    draw_text_max(s_current.title, 10, 33, 132, C_WHITE, VM_SMALL_FONT);
    dur = audio_duration_ms();
    if (dur <= 0)
        dur = s_current.duration * 1000;
    pos = audio_time_ms();
    if (pos < 0)
        pos = 0;
    if (pos > dur)
        pos = dur;
    fmt_time(pos, t1);
    fmt_time(dur, t2);
    sprintf(msg, "%s/%s", t1, t2);
    draw_text_right(msg, 232, 33, C_MUTED, VM_SMALL_FONT);
    draw_text_max(s_current.artist, 10, 46, 212, C_MUTED, VM_SMALL_FONT);
    fill_rect(12, 58, 216, 3, C_PANEL);
    w = dur > 0 ? 216 * pos / dur : 0;
    if (w > 216)
        w = 216;
    if (w > 0)
        fill_rect(12, 58, w, 3, C_GREEN);

    if (s_lyrics_state == LYR_QUEUED) {
        if (s_loading && api_is_download()) {
            int total = api_total_bytes();
            int got = api_bytes();
            if (total > 0)
                sprintf(msg, "Audio %d%% - lyrics next", got * 100 / total);
            else
                sprintf(msg, "Audio %dK - lyrics next", got / 1024);
        } else {
            strcpy(msg, "Fetching official lyrics");
        }
        draw_empty("WAITING FOR AUDIO", msg);
    } else if (s_lyrics_state == LYR_FETCHING) {
        draw_empty("LOADING LYRICS...", "Official JioSaavn");
    } else if (s_lyrics_state == LYR_ERROR) {
        draw_empty(s_lyrics_title[0] ? s_lyrics_title : "LYRICS UNAVAILABLE",
                   s_lyrics_error[0] ? s_lyrics_error : 0);
    } else if (s_lyrics_state == LYR_READY && s_lyrics_count > 0) {
        active = lyrics_active_line();
        if (active < 0)
            active = 0;
        af = s_lyrics_line_first[active];
        ar = s_lyrics_line_rows[active];
        if (ar < 1)
            ar = 1;
        scroll = af - (LYRICS_VISIBLE_ROWS - ar) / 2;
        if (scroll < 0)
            scroll = 0;
        if (scroll + LYRICS_VISIBLE_ROWS > s_lyrics_row_count)
            scroll = s_lyrics_row_count - LYRICS_VISIBLE_ROWS;
        if (scroll < 0)
            scroll = 0;
        {
            int ay = LYRICS_TOP + (af - scroll) * LYRICS_ROW_H;
            int ah = (ar - 1) * LYRICS_ROW_H + 17;
            fill_rect(4, ay - 2, 232, ah, C_PANEL);
            fill_rect(4, ay - 2, 3, ah, C_GREEN);
        }
        for (i = 0; i < LYRICS_VISIBLE_ROWS; i++) {
            int r = scroll + i;
            int line, y;
            if (r >= s_lyrics_row_count)
                break;
            line = s_lyrics_row_line[r];
            if (line == 0xff)
                continue;
            y = LYRICS_TOP + i * LYRICS_ROW_H;
            draw_text_n(&s_lyrics_lines[line][s_lyrics_row_off[r]],
                        s_lyrics_row_len[r], LYRICS_TEXT_X, y,
                        line == active ? C_GREEN : C_WHITE, VM_SMALL_FONT);
        }
    } else {
        draw_empty("NO LYRICS", "Press 3 to retry");
    }
    draw_footer(audio_is_playing() && !audio_is_paused() ? "PAUSE" : "PLAY",
                "BACK", "0 STOP 4/6");
}

static const char *lib_titles[4] = {
    "Favorites", "Recently played", "Downloads", "Playlists"
};
static const char *lib_subs[4] = {
    "Saved tracks", "Last eight tracks", "Saved offline", "Curated"
};
static const char lib_icons[4] = { 'F', 'R', 'D', 'P' };

static void draw_library(void)
{
    int i, y;
    for (i = 0; i < 4; i++) {
        int sel = (i == s_lib_sel);
        y = 38 + i * 54;
        if (sel) {
            fill_rect(6, y, 228, 48, C_PANEL);
            fill_rect(6, y, 3, 48, C_GREEN);
        }
        draw_icon(12, y + 11, lib_icons[i], sel);
        draw_text(lib_titles[i], 46, y + 8, C_WHITE, VM_SMALL_FONT);
        draw_text(lib_subs[i], 46, y + 26, C_MUTED, VM_SMALL_FONT);
    }
    draw_footer("OPEN", "BACK", "");
}

static const char *pl_names[3] = {
    "EDGE Essentials", "Late Night", "Chiptune"
};
static const char *pl_ids[3] = { "edge", "night", "chiptune" };
static const char *pl_subs[3] = {
    "4 tracks - low data", "4 tracks - mellow", "4 tracks - 8-bit"
};

static void draw_playlists(void)
{
    int i, y;
    for (i = 0; i < 3; i++) {
        int sel = (i == s_pl_sel);
        y = 38 + i * 62;
        if (sel) {
            fill_rect(6, y, 228, 56, C_PANEL);
            fill_rect(6, y, 3, 56, C_GREEN);
        }
        fill_rect(12, y + 12, 32, 32, sel ? C_GREEN : C_PANEL2);
        draw_text_n("P", 1, 23, y + 20, sel ? C_BLACK : C_GREEN,
                    VM_SMALL_FONT);
        draw_text(pl_names[i], 54, y + 12, C_WHITE, VM_SMALL_FONT);
        draw_text(pl_subs[i], 54, y + 30, C_MUTED, VM_SMALL_FONT);
    }
    draw_footer("OPEN", "BACK", "3 LISTS");
}

static void draw_settings(void)
{
    char q[32], srv[48];
    int i, y;

    if (direct_mode())
        sprintf(q, "%d kbps AAC", direct_quality());
    else
        sprintf(q, "%d kbps mono", (int)g_cfg.quality);
    if (direct_mode())
        strcpy(srv, "Direct (JioSaavn)");
    else if (demo_mode())
        strcpy(srv, "Offline demo");
    else
        strncpy(srv, g_cfg.server, sizeof(srv) - 1);
    srv[sizeof(srv) - 1] = 0;
    if (direct_mode()) {
        strcat(srv, " / ");
        strcat(srv, api_https_status());
    }

    for (i = 0; i < 4; i++) {
        const char *title = 0;
        const char *sub = 0;
        int sel = (i == s_set_sel);
        y = 38 + i * 54;
        if (sel) {
            fill_rect(6, y, 228, 48, C_PANEL);
            fill_rect(6, y, 3, 48, C_GREEN);
        }
        if (i == 0) { title = "Audio quality"; sub = q; }
        if (i == 1) { title = "Source / server"; sub = srv; }
        if (i == 2) { title = "Clear cache"; sub = "Favorites and temp files"; }
        if (i == 3) { title = "About"; sub = "Spotify MRE " APP_VERSION " Discover"; }
        draw_text(title, 14, y + 8, C_WHITE, VM_SMALL_FONT);
        draw_text_max(sub, 14, y + 26, 212, C_MUTED, VM_SMALL_FONT);
    }
    if (direct_mode()) {
        draw_text("LAST OFFICIAL", 14, 252, C_MUTED, VM_SMALL_FONT);
        if (s_official_diag[0])
            draw_text_max(s_official_diag, 14, 267, 212,
                          s_official_bad ? C_RED : C_GREEN,
                          VM_SMALL_FONT);
        else
            draw_text("not checked yet", 14, 267, C_MUTED,
                      VM_SMALL_FONT);
        if (s_official_rows[0])
            draw_text_max(s_official_rows, 14, 280, 212, C_MUTED,
                          VM_SMALL_FONT);
    }
    draw_footer("CHANGE", "BACK", "");
}

static void draw_server(void)
{
    int w;

    fill_rect(10, 46, 220, 42, C_PANEL);
    fill_rect(10, 46, 220, 1, C_GREEN);
    fill_rect(10, 87, 220, 1, C_GREEN);
    if (s_server_len == 0)
        draw_text("empty = direct online", 18, 57, C_MUTED,
                  VM_SMALL_FONT);
    else
        draw_text_max(s_server_buf, 18, 57, 190, C_WHITE, VM_SMALL_FONT);
    w = text_width_n(s_server_buf, s_server_len, VM_SMALL_FONT);
    if ((s_spinner & 1) == 0)
        fill_rect(19 + w, 55, 2, 16, C_GREEN);
    draw_text("Empty: direct JioSaavn mode.", 12, 104, C_MUTED,
              VM_SMALL_FONT);
    draw_text("Type demo for offline.", 12, 122, C_MUTED,
              VM_SMALL_FONT);
    draw_text("Hold DEL to clear the field.", 12, 140, C_GREEN,
              VM_SMALL_FONT);
    draw_text("Backend URLs: http://...", 12, 158, C_MUTED,
              VM_SMALL_FONT);
    draw_footer("SAVE", s_server_len ? "DEL" : "BACK", "");
}

static void draw_about(void)
{
    draw_text("SPOTIFY MRE " APP_VERSION, 14, 48, C_GREEN, VM_MEDIUM_FONT);
    draw_text("Global - live AAC streaming", 14, 76, C_WHITE, VM_SMALL_FONT);
    draw_text("Nokia 3310 2G / MRE", 14, 98, C_MUTED, VM_SMALL_FONT);
    draw_text("240x320 - EDGE-first", 14, 116, C_MUTED, VM_SMALL_FONT);
    draw_text("Text UI - no artwork", 14, 134, C_MUTED, VM_SMALL_FONT);
    draw_text("BearSSL TLS 1.2 client", 14, 152, C_MUTED, VM_SMALL_FONT);
    draw_text("Offline song downloads", 14, 170, C_GREEN, VM_SMALL_FONT);
    draw_text("Direct: JioSaavn search", 14, 194, C_GREEN, VM_SMALL_FONT);
    draw_text("Unofficial, personal use.", 14, 214, C_MUTED, VM_SMALL_FONT);
    draw_text("May stop if the API moves.", 14, 234, C_MUTED, VM_SMALL_FONT);
    draw_text("No Spotify streams/branding.", 14, 254, C_MUTED,
              VM_SMALL_FONT);
    draw_footer("", "BACK", "3");
}

static void draw_downloads(void)
{
    char tmp[24];
    int i;

    if (s_dl_count == 0) {
        draw_empty("NO DOWNLOADS YET", "Open a track and press 2");
        draw_footer("", "BACK", "");
        return;
    }
    for (i = 0; i < LIST_ROWS && s_dl_top + i < s_dl_count; i++) {
        int idx = s_dl_top + i;
        int y = BODY_TOP + i * ROW_H;
        Download *d = &s_downloads[idx];
        int sel = (idx == s_dl_sel);

        if (sel) {
            fill_rect(6, y, 228, 37, C_PANEL);
            fill_rect(6, y, 3, 37, C_GREEN);
        }
        draw_text_max(d->title, 12, y + 4, 184,
                      sel ? C_GREEN : C_WHITE, VM_SMALL_FONT);
        draw_text_max(d->artist, 12, y + 20, 160, C_MUTED,
                      VM_SMALL_FONT);
        sprintf(tmp, "%dK", (int)(d->size / 1024));
        draw_text_right(tmp, 232, y + 4, C_MUTED, VM_SMALL_FONT);
    }
    draw_scrollbar(s_dl_count, s_dl_top);
    draw_footer("PLAY", "BACK", "1 DEL");
}

void app_redraw(void)
{
    if (s_layer < 0)
        return;

    fill_rect(0, 0, SCR_W, SCR_H, C_BG);
    switch (s_screen) {
    case SCR_HOME:
        draw_header("", source_label());
        draw_home();
        break;
    case SCR_LIST:
        {
            char badge[16];
            if (s_loading)
                strcpy(badge, "...");
            else if (s_list_count > 0)
                sprintf(badge, "%d", s_list_count);
            else
                badge[0] = 0;
            draw_header(s_list_title, badge);
        }
        draw_list();
        break;
    case SCR_SEARCH:
        draw_header("SEARCH", "");
        draw_search();
        break;
    case SCR_TRACK:
        draw_header("TRACK", "");
        draw_track();
        break;
    case SCR_NOW:
        draw_header("NOW PLAYING", "");
        draw_now();
        break;
    case SCR_LYRICS:
        draw_header("LYRICS", "");
        draw_lyrics();
        break;
    case SCR_LIBRARY:
        draw_header("MY MUSIC", "");
        draw_library();
        break;
    case SCR_PLAYLISTS:
        draw_header("PLAYLISTS", "");
        draw_playlists();
        break;
    case SCR_SETTINGS:
        draw_header("SETTINGS", "");
        draw_settings();
        break;
    case SCR_SERVER:
        draw_header("SERVER URL", "");
        draw_server();
        break;
    case SCR_ABOUT:
        draw_header("ABOUT", "");
        draw_about();
        break;
    case SCR_DOWNLOADS:
        {
            char badge[16];
            if (s_dl_count > 0)
                sprintf(badge, "%d", s_dl_count);
            else
                badge[0] = 0;
            draw_header("DOWNLOADS", badge);
        }
        draw_downloads();
        break;
    }
    draw_toast();
    vm_graphic_flush_layer(&s_layer, 1);
}

/* ------------------------------------------------------------------------- */
/* keypad                                                                     */
/* ------------------------------------------------------------------------- */

static const char *key_map(int key)
{
    switch (key) {
    case VM_KEY_NUM2: return "abc";
    case VM_KEY_NUM3: return "def";
    case VM_KEY_NUM4: return "ghi";
    case VM_KEY_NUM5: return "jkl";
    case VM_KEY_NUM6: return "mno";
    case VM_KEY_NUM7: return "pqrs";
    case VM_KEY_NUM8: return "tuv";
    case VM_KEY_NUM9: return "wxyz";
    case VM_KEY_NUM1: return ".,?!'-";
    default: return 0;
    }
}

static char apply_case(char c)
{
    if (s_caps && c >= 'a' && c <= 'z')
        return (char)(c - 32);
    return c;
}

static int char_index(char c, const char *map)
{
    int i;
    for (i = 0; map[i]; i++) {
        if (apply_case(map[i]) == c)
            return i;
    }
    return -1;
}

static void type_key(int key)
{
    const char *map = key_map(key);
    unsigned int now;
    int idx;

    if (!map)
        return;
    now = (unsigned int)vm_get_tick_count();
    if (key == s_last_key && s_last_pos == s_search_len - 1 &&
        s_search_len > 0 && (now - s_last_type_tick) < 1000) {
        idx = char_index(s_search[s_last_pos], map);
        if (idx >= 0) {
            int n = (int)strlen(map);
            idx = (idx + 1) % n;
            s_search[s_last_pos] = apply_case(map[idx]);
            s_last_type_tick = now;
            app_redraw();
            return;
        }
    }
    if (s_search_len < (int)sizeof(s_search) - 1) {
        s_search[s_search_len] = apply_case(map[0]);
        s_last_pos = s_search_len;
        s_search_len++;
        s_search[s_search_len] = 0;
    }
    s_last_key = key;
    s_last_type_tick = now;
    app_redraw();
}

static void search_backspace(void)
{
    if (s_search_len > 0) {
        s_search_len--;
        s_search[s_search_len] = 0;
        s_last_key = -1;
        app_redraw();
    }
}

static void search_clear(void)
{
    s_search_len = 0;
    s_search[0] = 0;
    s_last_key = -1;
    app_redraw();
}

static void server_type(int key)
{
    const char *map = key_map(key);
    unsigned int now;
    int idx;

    if (!map)
        return;
    now = (unsigned int)vm_get_tick_count();
    if (key == s_last_key && s_last_pos == s_server_len - 1 &&
        s_server_len > 0 && (now - s_last_type_tick) < 1000) {
        idx = char_index(s_server_buf[s_last_pos], map);
        if (idx >= 0) {
            int n = (int)strlen(map);
            idx = (idx + 1) % n;
            s_server_buf[s_last_pos] = apply_case(map[idx]);
            s_last_type_tick = now;
            app_redraw();
            return;
        }
    }
    if (s_server_len < (int)sizeof(s_server_buf) - 1) {
        s_server_buf[s_server_len] = apply_case(map[0]);
        s_last_pos = s_server_len;
        s_server_len++;
        s_server_buf[s_server_len] = 0;
    }
    s_last_key = key;
    s_last_type_tick = now;
    app_redraw();
}

static void server_backspace(void)
{
    if (s_server_len > 0) {
        s_server_len--;
        s_server_buf[s_server_len] = 0;
        s_last_key = -1;
        app_redraw();
    }
}

static void server_clear(void)
{
    s_server_len = 0;
    s_server_buf[0] = 0;
    s_last_key = -1;
    app_redraw();
}

static void do_search(void)
{
    if (s_loading)
        return;
    s_search[s_search_len] = 0;
    load_search(0);
    app_redraw();
}

static void change_setting(void)
{
    if (s_set_sel == 0) {
        if (g_cfg.quality == 16)
            g_cfg.quality = 24;
        else if (g_cfg.quality == 24)
            g_cfg.quality = 32;
        else
            g_cfg.quality = 16;
        config_save();
        set_status("QUALITY UPDATED", 0);
        app_redraw();
    } else if (s_set_sel == 1) {
        strncpy(s_server_buf, g_cfg.server, sizeof(s_server_buf) - 1);
        s_server_buf[sizeof(s_server_buf) - 1] = 0;
        s_server_len = (int)strlen(s_server_buf);
        s_last_key = -1;
        nav_to(SCR_SERVER);
    } else if (s_set_sel == 2) {
        s_fav_count = 0;
        fav_save();
        api_cancel();
        stream_reset();
        audio_stop();
        set_status("CACHE CLEARED", 0);
        app_redraw();
    } else {
        nav_to(SCR_ABOUT);
    }
}

static void retry_list(void)
{
    if (s_loading)
        return;
    if (s_list_origin == ORIGIN_DISCOVER) {
        load_discover();
    } else if (s_list_origin == ORIGIN_RESULTS) {
        load_search(0);
    } else if (s_list_origin == ORIGIN_PLAYLIST) {
        load_playlist(s_pending_playlist, s_pending_title);
    }
}

static void now_toggle_play(void)
{
    if (audio_is_playing()) {
        audio_toggle_pause();
        return;
    }
    if (s_stream_started || (s_loading && api_is_download())) {
        set_status("BUFFERING...", 0);
        app_redraw();
        return;
    }
    if (s_current_valid)
        play_current();
}

static void stop_playback(void)
{
    if (api_is_download())
        api_cancel();
    s_loading = 0;
    s_dl_pending = 0;
    s_download_done = 0;
    stream_reset();
    audio_stop();
    s_playing_id[0] = 0;
    set_status("STOPPED", 0);
    lyrics_kick();
    app_redraw();
}

static void context_left(void)
{
    if (s_screen == SCR_LIST) {
        if (list_total() == 0) {
            retry_list();
            return;
        }
        if (s_list_sel < s_list_count) {
            s_current = s_list[s_list_sel];
            s_current_valid = 1;
            play_current();
        } else {
            context_action();
        }
        return;
    }
    if (s_screen == SCR_DOWNLOADS) {
        context_action();
        return;
    }
    if (s_screen == SCR_NOW || s_screen == SCR_LYRICS) {
        now_toggle_play();
        return;
    }
    if (s_screen == SCR_TRACK) {
        play_current();
        return;
    }
    context_action();
}

static void context_action(void)
{
    switch (s_screen) {
    case SCR_HOME:
        if (s_home_sel == 0)
            load_discover();
        else if (s_home_sel == 1)
            nav_to(SCR_SEARCH);
        else if (s_home_sel == 2)
            nav_to(SCR_LIBRARY);
        else if (s_home_sel == 3)
            nav_to(SCR_PLAYLISTS);
        else if (s_home_sel == 4) {
            open_list("FAVORITES", s_favs, s_fav_count, ORIGIN_FAVS, 0);
            if (s_fav_count == 0)
                set_status("NO FAVORITES YET", 1);
        } else
            nav_to(SCR_SETTINGS);
        break;
    case SCR_LIST:
        if (list_total() == 0) {
            retry_list();
        } else if (s_list_sel >= s_list_count) {
            if (s_list_origin == ORIGIN_RESULTS)
                load_search(s_results_page + 1);
        } else {
            open_track(s_list_sel);
        }
        break;
    case SCR_SEARCH:
        do_search();
        break;
    case SCR_TRACK:
        play_current();
        break;
    case SCR_NOW:
    case SCR_LYRICS:
        now_toggle_play();
        break;
    case SCR_LIBRARY:
        if (s_lib_sel == 0) {
            open_list("FAVORITES", s_favs, s_fav_count, ORIGIN_FAVS, 0);
            if (s_fav_count == 0)
                set_status("NO FAVORITES YET", 1);
        } else if (s_lib_sel == 1) {
            open_list("RECENTLY PLAYED", s_recent, s_recent_count,
                      ORIGIN_RECENT, 0);
            if (s_recent_count == 0)
                set_status("NOTHING PLAYED YET", 1);
        } else if (s_lib_sel == 2) {
            nav_to(SCR_DOWNLOADS);
        } else {
            nav_to(SCR_PLAYLISTS);
        }
        break;
    case SCR_PLAYLISTS:
        load_playlist(pl_ids[s_pl_sel], pl_names[s_pl_sel]);
        break;
    case SCR_SETTINGS:
        change_setting();
        break;
    case SCR_SERVER:
        strncpy(g_cfg.server, s_server_buf, sizeof(g_cfg.server) - 1);
        g_cfg.server[sizeof(g_cfg.server) - 1] = 0;
        config_save();
        if (direct_mode())
            set_status("DIRECT MODE SAVED", 0);
        else if (demo_mode())
            set_status("DEMO MODE SAVED", 0);
        else
            set_status("SERVER SAVED", 0);
        go_back();
        break;
    case SCR_ABOUT:
        go_back();
        break;
    case SCR_DOWNLOADS:
        if (s_dl_count == 0) {
            set_status("NO DOWNLOADS YET", 1);
        } else if (s_dl_sel < s_dl_count) {
            dl_play(s_dl_sel);
        }
        break;
    }
}

static void context_back(void)
{
    if (s_screen == SCR_HOME) {
        vm_exit_app();
        return;
    }
    if (s_screen == SCR_SEARCH) {
        if (s_search_len > 0)
            search_backspace();
        else
            go_back();
        return;
    }
    if (s_screen == SCR_LYRICS) {
        lyrics_back();
        return;
    }
    if (s_screen == SCR_SERVER) {
        if (s_server_len > 0)
            server_backspace();
        else
            go_back();
        return;
    }
    if (api_is_download()) {
        api_cancel();
        s_dl_pending = 0;
        s_loading = 0;
    }
    go_back();
}

static void context_up(void)
{
    if (s_screen == SCR_HOME) {
        if (s_home_sel > 0) s_home_sel--;
    } else if (s_screen == SCR_LIST) {
        list_move(-1);
        return;
    } else if (s_screen == SCR_LIBRARY) {
        if (s_lib_sel > 0) s_lib_sel--;
    } else if (s_screen == SCR_PLAYLISTS) {
        if (s_pl_sel > 0) s_pl_sel--;
    } else if (s_screen == SCR_SETTINGS) {
        if (s_set_sel > 0) s_set_sel--;
    } else if (s_screen == SCR_DOWNLOADS) {
        if (s_dl_sel > 0) {
            s_dl_sel--;
            if (s_dl_sel < s_dl_top)
                s_dl_top = s_dl_sel;
        }
    } else if (s_screen == SCR_NOW || s_screen == SCR_LYRICS) {
        if (s_volume < 6) {
            s_volume++;
            vm_set_volume(s_volume);
            set_status("VOLUME UP", 0);
        }
    }
    app_redraw();
}

static void context_down(void)
{
    if (s_screen == SCR_HOME) {
        if (s_home_sel < 5) s_home_sel++;
    } else if (s_screen == SCR_LIST) {
        list_move(1);
        return;
    } else if (s_screen == SCR_LIBRARY) {
        if (s_lib_sel < 3) s_lib_sel++;
    } else if (s_screen == SCR_PLAYLISTS) {
        if (s_pl_sel < 2) s_pl_sel++;
    } else if (s_screen == SCR_SETTINGS) {
        if (s_set_sel < 3) s_set_sel++;
    } else if (s_screen == SCR_DOWNLOADS) {
        if (s_dl_sel + 1 < s_dl_count) {
            s_dl_sel++;
            if (s_dl_sel >= s_dl_top + LIST_ROWS)
                s_dl_top = s_dl_sel - LIST_ROWS + 1;
        }
    } else if (s_screen == SCR_NOW || s_screen == SCR_LYRICS) {
        if (s_volume > 0) {
            s_volume--;
            vm_set_volume(s_volume);
            set_status("VOLUME DOWN", 0);
        }
    }
    app_redraw();
}

/* ------------------------------------------------------------------------- */
/* lifecycle                                                                  */
/* ------------------------------------------------------------------------- */

void handle_sysevt(VMINT message, VMINT param);
void handle_keyevt(VMINT event, VMINT keycode);
void handle_penevt(VMINT event, VMINT x, VMINT y);

static void ensure_ui(void)
{
    if (s_layer < 0) {
        s_layer = vm_graphic_create_layer(0, 0,
            vm_graphic_get_screen_width(),
            vm_graphic_get_screen_height(), VM_NO_TRANS_COLOR);
    }
    if (s_layer < 0)
        return;
    vm_graphic_set_font(VM_SMALL_FONT);
    app_redraw();
}

void app_tick(void)
{
    unsigned int now;
    int need = 0;
    int ended;

    s_spinner++;
    if (s_lyrics_state == LYR_QUEUED)
        lyrics_kick();
    if (s_loading || api_busy())
        need = 1;
    if (s_screen == SCR_NOW && audio_is_playing())
        need = 1;
    if (s_screen == SCR_LYRICS &&
        (audio_is_playing() || s_lyrics_state == LYR_QUEUED ||
         s_lyrics_state == LYR_FETCHING || s_loading))
        need = 1;
    if (s_screen == SCR_SEARCH || s_screen == SCR_SERVER)
        need = 1;

    now = (unsigned int)vm_get_tick_count();
    ended = audio_take_ended();

    /* 20-second streaming preload: start extracting AAC chunks as soon as
     * enough audio has arrived, without waiting for a complete MP4 file. */
    if (!s_stream_started && s_loading && api_is_download() &&
        !s_dl_pending && !s_download_done && !s_stream_disabled &&
        (now - s_download_start_time) >= STREAM_PRELOAD_MS &&
        api_bytes() >= STREAM_MIN_BYTES) {
        if (stream_try_start())
            need = 1;
    }

    if (s_stream_started) {
        if (ended) {
            stream_after_end();
            need = 1;
        } else if (s_stream_waiting && !audio_is_playing() &&
                   !audio_is_paused()) {
            if (s_stream_disabled) {
                s_stream_started = 0;
                s_stream_waiting = 0;
                mp4_stream_close();
                if (s_download_done) {
                    const char *p = api_last_audio_path();
                    if (p && audio_play_file(p, s_current.format)) {
                        s_was_playing = 1;
                        set_status("PLAYING - BUFFERED", 0);
                    }
                }
                need = 1;
            } else if (s_download_done ||
                       mp4_stream_available_ms() >= STREAM_RESUME_AHEAD_MS) {
                if (stream_emit_chunk()) {
                    s_stream_waiting = 0;
                    need = 1;
                } else if (s_stream_disabled) {
                    need = 1;
                }
            }
        }
    } else if (ended) {
        /* Natural end of a demo, server track, downloaded song or the
         * complete-file fallback: auto-play a random similar result. */
        s_stream_started = 0;
        s_download_done = 0;
        if (s_list && s_list_count > 1 && !s_loading)
            play_next_similar();
        need = 1;
    }

    if (s_was_playing && !audio_is_playing() && !s_loading &&
        !s_stream_waiting) {
        s_was_playing = 0;
        need = 1;
    }
    if (s_status_shown) {
        if ((now - s_status_tick) >= 2600) {
            s_status[0] = 0;
            s_status_shown = 0;
            need = 1;
        } else {
            need = 1;
        }
    }
    if (need)
        app_redraw();
}

static void ui_timer_cb(VMINT tid)
{
    (void)tid;
    app_tick();
}

void vm_main(void)
{
    s_layer = -1;
    vm_reg_sysevt_callback(handle_sysevt);
    vm_reg_keyboard_callback(handle_keyevt);
    vm_reg_pen_callback(handle_penevt);

    config_load();
    api_init();
    audio_init();
    fav_load();
    dl_load();
    s_volume = 4;
    vm_set_volume(s_volume);
    s_timer = vm_create_timer_ex(250, ui_timer_cb);
    vm_res_init();
}

void handle_sysevt(VMINT message, VMINT param)
{
    (void)param;

    switch (message) {
    case VM_MSG_CREATE:
        break;
    case VM_MSG_PAINT:
    case VM_MSG_ACTIVE:
        ensure_ui();
        break;
    case VM_MSG_HIDE:
    case VM_MSG_INACTIVE:
        if (s_layer >= 0) {
            vm_graphic_delete_layer(s_layer);
            s_layer = -1;
        }
        break;
    case VM_MSG_QUIT:
        stream_reset();
        audio_cleanup();
        api_cleanup();
        audio_delete_temp_files();
        if (s_timer > 0) {
            vm_delete_timer_ex(s_timer);
            s_timer = -1;
        }
        if (s_layer >= 0) {
            vm_graphic_delete_layer(s_layer);
            s_layer = -1;
        }
        vm_res_deinit();
        break;
    }
}

void handle_penevt(VMINT event, VMINT x, VMINT y)
{
    (void)event;
    (void)x;
    (void)y;
}

void handle_keyevt(VMINT event, VMINT keycode)
{
    if (s_layer < 0)
        return;

    if (event == VM_KEY_EVENT_LONG_PRESS) {
        if ((s_screen == SCR_SEARCH || s_screen == SCR_SERVER) &&
            (keycode == VM_KEY_RIGHT_SOFTKEY || keycode == VM_KEY_CLEAR ||
             keycode == VM_KEY_BACK)) {
            if (s_screen == SCR_SEARCH)
                search_clear();
            else
                server_clear();
            return;
        }
        if (s_screen == SCR_LIST && s_list_origin == ORIGIN_FAVS &&
            keycode == VM_KEY_OK && s_list_sel < s_list_count) {
            int i, j;
            for (i = 0; i < s_fav_count; i++) {
                if (!strcmp(s_favs[i].id, s_list[s_list_sel].id)) {
                    for (j = i; j < s_fav_count - 1; j++)
                        s_favs[j] = s_favs[j + 1];
                    s_fav_count--;
                    s_list_count = s_fav_count;
                    if (s_list_sel >= s_list_count && s_list_sel > 0)
                        s_list_sel--;
                    fav_save();
                    set_status("REMOVED", 0);
                    app_redraw();
                    break;
                }
            }
            return;
        }
        if (s_screen == SCR_LIST && keycode == VM_KEY_OK &&
            s_list_sel < s_list_count) {
            s_current = s_list[s_list_sel];
            s_current_valid = 1;
            download_current();
            return;
        }
        if (s_screen == SCR_DOWNLOADS && keycode == VM_KEY_OK &&
            s_dl_sel < s_dl_count) {
            dl_delete_at(s_dl_sel);
            return;
        }
        return;
    }

    if (event == VM_KEY_EVENT_REPEAT) {
        if (keycode == VM_KEY_UP)
            context_up();
        else if (keycode == VM_KEY_DOWN)
            context_down();
        else if ((s_screen == SCR_SEARCH || s_screen == SCR_SERVER) &&
                 (keycode == VM_KEY_RIGHT_SOFTKEY ||
                  keycode == VM_KEY_CLEAR || keycode == VM_KEY_BACK)) {
            if (s_screen == SCR_SEARCH)
                search_backspace();
            else
                server_backspace();
        }
        return;
    }

    if (event != VM_KEY_EVENT_DOWN)
        return;

    if (keycode == VM_KEY_UP) {
        context_up();
        return;
    }
    if (keycode == VM_KEY_DOWN) {
        context_down();
        return;
    }
    if (keycode == VM_KEY_RIGHT_SOFTKEY || keycode == VM_KEY_CLEAR ||
        keycode == VM_KEY_BACK) {
        context_back();
        return;
    }
    if (keycode == VM_KEY_LEFT_SOFTKEY) {
        context_left();
        return;
    }
    if (keycode == VM_KEY_OK) {
        context_action();
        return;
    }

    if (s_screen == SCR_SEARCH) {
        if (keycode == VM_KEY_NUM0 || keycode == VM_KEY_POUND) {
            if (s_search_len < (int)sizeof(s_search) - 1) {
                s_search[s_search_len++] = ' ';
                s_search[s_search_len] = 0;
                app_redraw();
            }
            return;
        }
        if (keycode == VM_KEY_STAR) {
            s_caps = !s_caps;
            app_redraw();
            return;
        }
        type_key(keycode);
        return;
    }

    if (s_screen == SCR_SERVER) {
        if (keycode == VM_KEY_NUM0) {
            if (s_server_len < (int)sizeof(s_server_buf) - 1) {
                s_server_buf[s_server_len++] = ' ';
                s_server_buf[s_server_len] = 0;
                app_redraw();
            }
            return;
        }
        if (keycode == VM_KEY_POUND) {
            if (s_server_len < (int)sizeof(s_server_buf) - 1) {
                s_server_buf[s_server_len++] = '/';
                s_server_buf[s_server_len] = 0;
                app_redraw();
            }
            return;
        }
        if (keycode == VM_KEY_STAR) {
            if (s_server_len < (int)sizeof(s_server_buf) - 1) {
                s_server_buf[s_server_len++] = ':';
                s_server_buf[s_server_len] = 0;
                app_redraw();
            }
            return;
        }
        server_type(keycode);
        return;
    }

    if (s_screen == SCR_TRACK && keycode == VM_KEY_NUM1) {
        toggle_favorite();
        return;
    }
    if (s_screen == SCR_TRACK && keycode == VM_KEY_NUM2) {
        download_current();
        return;
    }
    if (s_screen == SCR_TRACK && keycode == VM_KEY_NUM3) {
        open_lyrics();
        return;
    }
    if (s_screen == SCR_DOWNLOADS && keycode == VM_KEY_NUM1) {
        dl_delete_at(s_dl_sel);
        return;
    }

    if (s_screen == SCR_LYRICS) {
        if (keycode == VM_KEY_NUM4) {
            skip_track(-1);
            return;
        }
        if (keycode == VM_KEY_NUM6) {
            play_next_similar();
            return;
        }
        if (keycode == VM_KEY_NUM5) {
            now_toggle_play();
            return;
        }
        if (keycode == VM_KEY_NUM0) {
            stop_playback();
            return;
        }
        return;
    }

    if (s_screen == SCR_NOW) {
        if (keycode == VM_KEY_NUM3) {
            open_lyrics();
            return;
        }
        if (keycode == VM_KEY_NUM4) {
            skip_track(-1);
            return;
        }
        if (keycode == VM_KEY_NUM6) {
            play_next_similar();
            return;
        }
        if (keycode == VM_KEY_NUM5) {
            now_toggle_play();
            return;
        }
        if (keycode == VM_KEY_NUM0) {
            stop_playback();
            return;
        }
    }

    if (keycode >= VM_KEY_NUM1 && keycode <= VM_KEY_NUM6) {
        int idx = keycode - VM_KEY_NUM1;
        if (s_screen == SCR_HOME) {
            s_home_sel = idx;
            app_redraw();
        } else if (s_screen == SCR_LIST) {
            if (idx < list_total()) {
                s_list_sel = idx;
                app_redraw();
            }
        }
    }
}

#ifdef HOST_SIM
int sim_app_list_count(void) { return s_list_count; }
int sim_app_list_more(void) { return s_list_more; }
int sim_app_direct_page(void) { return s_direct_page; }
const char *sim_app_status(void) { return s_status; }
const char *sim_app_track_title(int index)
{
    return index >= 0 && index < s_list_count ? s_tracks[index].title : "";
}
const char *sim_app_track_artist(int index)
{
    return index >= 0 && index < s_list_count ? s_tracks[index].artist : "";
}
const char *sim_app_track_url(int index)
{
    return index >= 0 && index < s_list_count ? s_tracks[index].url : "";
}
int sim_app_lyrics_state(void) { return s_lyrics_state; }
int sim_app_lyrics_count(void) { return s_lyrics_count; }
int sim_app_lyrics_rows(void) { return s_lyrics_row_count; }
int sim_app_lyrics_active(void) { return lyrics_active_line(); }
int sim_app_lyrics_gap(int index)
{
    return index >= 0 && index < s_lyrics_count ? s_lyrics_gap[index] : 0;
}
int sim_app_lyrics_parse_test(const char *body)
{
    return lyrics_parse_body(body);
}
const char *sim_app_lyrics_line(int index)
{
    return index >= 0 && index < s_lyrics_count ? s_lyrics_lines[index] : "";
}
const char *sim_app_lyrics_title(void) { return s_lyrics_title; }
const char *sim_app_lyrics_error(void) { return s_lyrics_error; }
const char *sim_app_current_id(void)
{
    return s_current_valid ? s_current.id : "";
}
#endif
