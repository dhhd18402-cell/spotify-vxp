#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <sys/stat.h>

#include "vmsys.h"
#include "vmio.h"
#include "vmgraph.h"
#include "vmchset.h"
#include "vmstdlib.h"
#include "vmtimer.h"
#include "vm4res.h"
#include "vmhttp.h"
#include "vmssl.h"
#include "vmsock.h"
#include "vmbitstream.h"
#include "vmmm.h"

#include "host_api.h"
#include "font3x5.h"

#define SIM_W 240
#define SIM_H 320

static VMUINT16 fb[SIM_W * SIM_H];
static VMUINT16 cur_color = 0xFFFF;
static font_size_t cur_font = VM_SMALL_FONT;
static int sim_ms;
static int exit_called;

static void (*sysevt_cb)(VMINT, VMINT);
static vm_key_handler_t key_cb;
static vm_pen_handler_t pen_cb;
#define MAX_TIMERS 8
static VM_TIMERPROC_T timer_cb[MAX_TIMERS];
static int timer_used[MAX_TIMERS];

static void *http_hook;
static void *http_state;
static http_data_receiver http_recv;
static const unsigned char *http_body;
static int http_len;
static int http_pos;
static int http_pending;
static int http_stream_mode;
static VMINT http_handle = 1;

/* Deferred fake response for vm_asyn_http_req.  The real API is
 * asynchronous, so deliver it from sim_tick(), not from the call site. */
static const unsigned char *async_body;
static int async_len;
static int async_code;
static int async_ready;
static char async_content_range[80];

static int audio_playing;
static int audio_paused;
static int audio_time;
static int audio_chunk_ms;
static int audio_auto_end;
static int audio_aac_chunks;
static int audio_file_plays;
static void (*audio_cb)(VMINT);

static int fs_used[16];
static FILE *fs_file[16];

void sim_tick_ms(int ms) { sim_ms += ms; }

void sim_sysevt(VMINT msg, VMINT param)
{
    if (sysevt_cb) sysevt_cb(msg, param);
}

void sim_key(VMINT event, VMINT key)
{
    sim_ms += 120;
    if (key_cb) key_cb(event, key);
}

static int tcp_throttle;
static int tcp_credit;

void sim_tick(void)
{
    int i;
    sim_ms += 500;
    tcp_credit = tcp_throttle;
    for (i = 0; i < MAX_TIMERS; i++)
        if (timer_used[i] && timer_cb[i])
            timer_cb[i](i + 1);

    if (http_pending && async_ready && http_hook) {
        http_session_t session;
        void (*hook)(VMINT, void *) = (void (*)(VMINT, void *))http_hook;

        memset(&session, 0, sizeof(session));
        session.res_code = async_code;
        session.nresbody = async_len;
        session.resbody = (VMUINT8 *)async_body;
        if (async_content_range[0]) {
            snprintf((char *)session.resbuf, sizeof(session.resbuf),
                     "Content-Type: application/octet-stream\r\n"
                     "Content-Range: %s\r\n", async_content_range);
            session.nresbuf = (int)strlen((char *)session.resbuf);
        }
        http_pending = 0;
        async_ready = 0;
        hook(0, &session);
    }
}

int sim_exit_called(void) { return exit_called; }

/* ---------------- graphics ---------------- */

static unsigned short glyph_for(char c)
{
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    if (c < 32 || c > 90) c = '?';
    return font3x5[(int)c - 32];
}

static int font_scale(void) { return cur_font == VM_MEDIUM_FONT ? 3 : 2; }

static void put_pixel(int x, int y, VMUINT16 c)
{
    if (x >= 0 && x < SIM_W && y >= 0 && y < SIM_H)
        fb[y * SIM_W + x] = c;
}

VMINT vm_graphic_get_screen_width(void) { return SIM_W; }
VMINT vm_graphic_get_screen_height(void) { return SIM_H; }
VMINT vm_graphic_get_bits_per_pixel(void) { return 1; }

VMINT vm_graphic_create_layer(VMINT x, VMINT y, VMINT w, VMINT h, VMINT tc)
{ (void)x; (void)y; (void)w; (void)h; (void)tc; return 0; }
VMINT vm_graphic_delete_layer(VMINT h) { (void)h; return 0; }
VMINT vm_graphic_flush_layer(VMINT *h, VMINT n) { (void)h; (void)n; return 0; }
VM_GDI_RESULT vm_graphic_setcolor(vm_graphic_color *c)
{ if (c) cur_color = (VMUINT16)c->vm_color_565; return 0; }
void vm_graphic_set_font(font_size_t s) { cur_font = s; }
VMINT vm_graphic_get_character_height(void) { return font_scale() * 5; }

void vm_graphic_fill_rect_ex(VMINT h, VMINT x, VMINT y, VMINT w, VMINT ht)
{
    int i, j;
    (void)h;
    for (j = 0; j < ht; j++)
        for (i = 0; i < w; i++)
            put_pixel(x + i, y + j, cur_color);
}

VM_GDI_RESULT vm_graphic_textout_to_layer(VMINT h, VMINT x, VMINT y,
                                         VMWSTR s, VMINT len)
{
    int n = 0, sc = font_scale();
    (void)h;
    while (s && s[n] && (len < 0 || n < len)) {
        unsigned short g = glyph_for((char)s[n]);
        int row, col;
        for (row = 0; row < 5; row++)
            for (col = 0; col < 3; col++)
                if (g & (1 << (row * 3 + col))) {
                    int px, py;
                    for (py = 0; py < sc; py++)
                        for (px = 0; px < sc; px++)
                            put_pixel(x + col * sc + px, y + row * sc + py,
                                      cur_color);
                }
        x += 4 * sc;
        n++;
    }
    return 0;
}

VMINT vm_graphic_get_string_width(VMWSTR s)
{
    int n = 0, sc = font_scale();
    while (s && s[n]) n++;
    return n ? n * 4 * sc - sc : 0;
}

void sim_write_bmp(const char *path)
{
    FILE *f = fopen(path, "wb");
    unsigned char hdr[54];
    int i, j;
    if (!f) return;
    memset(hdr, 0, sizeof(hdr));
    hdr[0] = 'B'; hdr[1] = 'M';
    unsigned int row = (SIM_W * 3 + 3) & ~3u;
    unsigned int size = 54 + row * SIM_H;
    hdr[2] = size & 255; hdr[3] = (size >> 8) & 255;
    hdr[4] = (size >> 16) & 255; hdr[5] = (size >> 24) & 255;
    hdr[10] = 54; hdr[14] = 40;
    hdr[18] = SIM_W & 255; hdr[19] = (SIM_W >> 8) & 255;
    hdr[22] = SIM_H & 255; hdr[23] = (SIM_H >> 8) & 255;
    hdr[26] = 1; hdr[28] = 24;
    hdr[34] = row * SIM_H & 255; hdr[35] = ((row * SIM_H) >> 8) & 255;
    hdr[36] = ((row * SIM_H) >> 16) & 255; hdr[37] = ((row * SIM_H) >> 24) & 255;
    fwrite(hdr, 1, 54, f);
    for (j = SIM_H - 1; j >= 0; j--) {
        for (i = 0; i < SIM_W; i++) {
            VMUINT16 c = fb[j * SIM_W + i];
            unsigned char bgr[3];
            bgr[0] = (unsigned char)((c & 31) * 255 / 31);
            bgr[1] = (unsigned char)(((c >> 5) & 63) * 255 / 63);
            bgr[2] = (unsigned char)(((c >> 11) & 31) * 255 / 31);
            fwrite(bgr, 1, 3, f);
        }
        for (i = SIM_W * 3; i < (int)row; i++) fputc(0, f);
    }
    fclose(f);
}

/* ---------------- text ---------------- */

VMINT vm_ascii_to_ucs2(VMWSTR dst, VMINT size, VMSTR src)
{
    int i = 0, max = size / 2;
    if (max <= 0) return -1;
    while (src[i] && i + 1 < max) { dst[i] = (VMWCHAR)(unsigned char)src[i]; i++; }
    dst[i] = 0;
    return 0;
}

VMINT vm_ucs2_to_ascii(VMSTR dst, VMINT size, VMWSTR src)
{
    int i = 0;
    if (size <= 0) return -1;
    while (src[i] && i + 1 < size) { dst[i] = (char)src[i]; i++; }
    dst[i] = 0;
    return 0;
}

VMINT vm_wstrlen(VMWSTR s)
{
    int n = 0;
    while (s && s[n]) n++;
    return n;
}

int vm_vsprintf(char *buf, const char *fmt, va_list args)
{
    return vsnprintf(buf, 512, fmt, args);
}

int vm_sprintf(char *buf, const char *fmt, ...)
{
    va_list ap;
    int r;
    va_start(ap, fmt);
    r = vsnprintf(buf, 512, fmt, ap);
    va_end(ap);
    return r;
}

/* ---------------- system ---------------- */

void vm_reg_sysevt_callback(void (*f)(VMINT, VMINT)) { sysevt_cb = f; }
void vm_reg_keyboard_callback(vm_key_handler_t h) { key_cb = h; }
void vm_reg_pen_callback(vm_pen_handler_t h) { pen_cb = h; }
VMINT vm_get_tick_count(void) { return sim_ms; }
void vm_exit_app(void) { exit_called = 1; }

VMINT vm_create_timer_ex(VMUINT32 ms, VM_TIMERPROC_T cb)
{
    int i;
    (void)ms;
    for (i = 0; i < MAX_TIMERS; i++) {
        if (!timer_used[i]) {
            timer_used[i] = 1;
            timer_cb[i] = cb;
            return i + 1;
        }
    }
    return -1;
}
VMINT vm_delete_timer_ex(VMINT id)
{
    if (id > 0 && id <= MAX_TIMERS) {
        timer_used[id - 1] = 0;
        timer_cb[id - 1] = 0;
    }
    return 0;
}

VMINT32 vm_res_init(void) { return 0; }
VMINT32 vm_res_deinit(void) { return 0; }

/* ---------------- files ---------------- */

static void fs_name(VMWSTR w, char *out, int max)
{
    char ascii[260];
    int i = 0, n;
    while (w[i] && i < 259) { ascii[i] = (char)w[i]; i++; }
    ascii[i] = 0;
    n = (int)strlen(ascii);
    while (n > 0 && ascii[n - 1] != '\\' && ascii[n - 1] != ':' && ascii[n - 1] != '/') n--;
    mkdir("out", 0777);
    mkdir("out/fs", 0777);
    snprintf(out, max, "out/fs/%s", ascii + n);
}

VMFILE vm_file_open(VMWSTR filename, VMUINT mode, VMUINT binary)
{
    char path[320];
    const char *m = "rb";
    int i;
    (void)binary;
    fs_name(filename, path, sizeof(path));
    if (mode == MODE_READ) m = "rb";
    else if (mode == MODE_WRITE) m = "r+b";
    else if (mode == MODE_CREATE_ALWAYS_WRITE) m = "w+b";
    else if (mode == MODE_APPEND) m = "ab";
    for (i = 0; i < 16; i++) {
        if (!fs_used[i]) {
            fs_file[i] = fopen(path, m);
            if (!fs_file[i]) return -1;
            fs_used[i] = 1;
            return i;
        }
    }
    return -1;
}

void vm_file_close(VMFILE h)
{
    if (h >= 0 && h < 16 && fs_used[h]) { fclose(fs_file[h]); fs_used[h] = 0; }
}

VMINT vm_file_read(VMFILE h, void *buf, VMUINT len, VMUINT *nread)
{
    size_t n;
    if (h < 0 || h >= 16 || !fs_used[h]) return -1;
    n = fread(buf, 1, len, fs_file[h]);
    if (nread) *nread = (VMUINT)n;
    /* Nokia's vm_file_read() returns the number of bytes read (>0) on
     * success and 0 at EOF/error.  vm_file_write() follows the same
     * convention.  The MRE emulator used to return 0 on success, which
     * hid inverted checks in the app. */
    return (VMINT)n;
}

VMINT vm_file_write(VMFILE h, void *buf, VMUINT len, VMUINT *written)
{
    size_t n;
    if (h < 0 || h >= 16 || !fs_used[h]) return -1;
    n = fwrite(buf, 1, len, fs_file[h]);
    if (written) *written = (VMUINT)n;
    return (VMINT)n;
}

VMINT vm_file_commit(VMFILE h)
{
    if (h >= 0 && h < 16 && fs_used[h]) fflush(fs_file[h]);
    return 0;
}

VMUINT vm_get_disk_free_space(VMWSTR drv_name)
{
    /* Host simulation: plenty of room on both drives. */
    if (drv_name && (drv_name[0] == 'C' || drv_name[0] == 'c'))
        return 8u * 1024u * 1024u;
    return 64u * 1024u * 1024u;
}

VMINT vm_file_getfilesize(VMFILE h, VMUINT *size)
{
    long pos, end;
    if (h < 0 || h >= 16 || !fs_used[h]) return -1;
    pos = ftell(fs_file[h]);
    fseek(fs_file[h], 0, SEEK_END);
    end = ftell(fs_file[h]);
    fseek(fs_file[h], pos, SEEK_SET);
    if (size) *size = (VMUINT)end;
    return 0;
}

VMINT vm_file_seek(VMFILE h, VMINT off, VMINT base)
{
    int b = SEEK_SET;
    if (base == BASE_CURR) b = SEEK_CUR;
    else if (base == BASE_END) b = SEEK_END;
    if (h < 0 || h >= 16 || !fs_used[h]) return -1;
    return fseek(fs_file[h], off, b);
}

VMINT vm_file_tell(VMFILE h)
{
    if (h < 0 || h >= 16 || !fs_used[h]) return -1;
    return (VMINT)ftell(fs_file[h]);
}

VMINT vm_file_delete(VMWSTR filename)
{
    char path[320];
    fs_name(filename, path, sizeof(path));
    return remove(path) == 0 ? 0 : -1;
}

/* ---------------- HTTP ---------------- */

VMINT vm_asyn_http_req(asyn_http_req_t *req, void (*hook)(VMINT, void *),
                       void (*state)(VMINT, VMINT, void *))
{
    (void)req;
    http_hook = (void *)hook;
    http_state = (void *)state;
    http_pending = 1;
    http_pos = 0;
    return ASYN_HTTP_REQ_ACCEPT_SUCCESS;
}

VMINT vm_get_asyn_http_req_handle(asyn_http_req_t *req, VMINT *handle)
{
    (void)req;
    if (handle) *handle = http_handle;
    return VM_GET_AHH_SUCCESS;
}

VMINT vm_cancel_asyn_http_req(VMINT handle) { (void)handle; http_pending = 0; return 0; }
void vm_cancel_all_http_sessions(void) { http_pending = 0; }
int get_http_head(http_session_t *session, const char *name, char *value)
{
    const char *p;
    size_t n;

    if (!session || !name || !value)
        return -1;
    value[0] = 0;
    p = (const char *)session->resbuf;
    n = strlen(name);
    while (*p) {
        const char *eol = strstr(p, "\r\n");
        if (!eol)
            break;
        if ((size_t)(eol - p) > n && !strncmp(p, name, n) && p[n] == ':') {
            const char *v = p + n + 1;
            while (*v == ' ')
                v++;
            snprintf(value, 100, "%.*s", (int)(eol - v), v);
            return 0;
        }
        p = eol + 2;
    }
    return -1;
}
void vm_http_free_handle(VMINT handle) { (void)handle; }
VMINT vm_http_reg_receiver(VMINT handle, http_data_receiver r)
{ (void)handle; http_recv = r; return 0; }
void vm_enable_proxy(VMINT use) { (void)use; }

VMINT vm_http_recv_data(VMINT handle, VMUINT8 *data, VMINT len)
{
    int n;
    (void)handle;
    if (!http_body || http_pos >= http_len) return 0;
    n = http_len - http_pos;
    if (n > len) n = len;
    memcpy(data, http_body + http_pos, n);
    http_pos += n;
    return n;
}

/* ---------------- raw TCP (the path the real app uses) ---------------- */

static void (*tcp_cb)(VMINT, VMINT);
static VMINT tcp_handle = 1;
static int tcp_active;
static int tcp_eof;
static unsigned char tcp_buf[4 * 1024 * 1024];
static int tcp_len;
static int tcp_pos;
static char http_request[1024];
static int http_request_len;

static void sim_request_reset(void)
{
    http_request_len = 0;
    http_request[0] = 0;
}

static void sim_request_append(const void *buf, int len)
{
    int room = (int)sizeof(http_request) - 1 - http_request_len;

    if (!buf || len <= 0 || room <= 0)
        return;
    if (len > room)
        len = room;
    memcpy(http_request + http_request_len, buf, (size_t)len);
    http_request_len += len;
    http_request[http_request_len] = 0;
}

int sim_request_has(const char *text)
{
    return text && strstr(http_request, text) != 0;
}

VMINT vm_get_apn_info(vm_apn_info_ext *info)
{
    if (!info) return -1;
    memset(info, 0, sizeof(*info));
    info->apn_info_id = 1;
    strcpy(info->apn_no_proxy, "internet");
    return 0;
}

VMINT vm_get_default_apn_info(vm_apn_info_ext *info)
{
    return vm_get_apn_info(info);
}

VMINT vm_soc_get_host_by_name(VMINT apn, const VMCHAR *host,
                              vm_soc_dns_result *result,
                              VMINT (*callback)(vm_soc_dns_result *))
{
    (void)apn; (void)host; (void)callback;
    if (!result) return VM_E_SOC_INVAL;
    memset(result, 0, sizeof(*result));
    result->address[0] = 0x7F000001;
    result->num = 1;
    return VM_E_SOC_SUCCESS;
}

VMINT vm_tcp_connect(const char *host, const VMINT port, const VMINT apn,
                     void (*callback)(VMINT, VMINT))
{
    (void)host; (void)port; (void)apn;
    if (!callback) return VM_E_SOC_INVAL;
    tcp_handle++;
    tcp_cb = callback;
    tcp_active = 1;
    tcp_eof = 0;
    tcp_len = 0;
    tcp_pos = 0;
    sim_request_reset();
    tcp_cb(tcp_handle, VM_TCP_EVT_CONNECTED);
    return tcp_handle;
}

void vm_tcp_close(VMINT handle)
{
    (void)handle;
    tcp_active = 0;
    tcp_cb = 0;
}

VMINT vm_tcp_write(VMINT handle, void *buf, VMINT len)
{
    (void)handle;
    if (!tcp_active) return VM_E_SOC_ERROR;
    sim_request_append(buf, len);
    return len;
}

VMINT vm_tcp_read(VMINT handle, void *buf, VMINT len)
{
    int n;
    (void)handle;
    if (!tcp_active) return VM_TCP_READ_EOF;
    if (tcp_pos >= tcp_len)
        return tcp_eof ? VM_TCP_READ_EOF : VM_E_SOC_WOULDBLOCK;
    n = tcp_len - tcp_pos;
    if (n > len) n = len;
    if (tcp_throttle > 0) {
        if (tcp_credit <= 0)
            return VM_E_SOC_WOULDBLOCK;
        if (n > tcp_credit)
            n = tcp_credit;
        tcp_credit -= n;
    }
    memcpy(buf, tcp_buf + tcp_pos, (size_t)n);
    tcp_pos += n;
    return n;
}

void sim_http_throttle(int bytes_per_tick)
{
    tcp_throttle = bytes_per_tick;
    tcp_credit = bytes_per_tick;
}

int sim_http_pending(void) { return tcp_active; }

/* ---------------- fake TLS ----------------
 * The desktop simulator has no MediaTek TLS stack.  Reuse the canned TCP
 * transport so the HTTPS state machine and parser are exercised.  This
 * does not prove that the phone firmware can complete a real handshake. */
static void (*ssl_app_cb)(VMINT, VMINT);

static void ssl_bridge_cb(VMINT handle, VMINT event)
{
    if (!ssl_app_cb)
        return;
    if (event == VM_TCP_EVT_CAN_READ)
        ssl_app_cb(handle, VM_SSL_EVT_CAN_READ);
    else if (event == VM_TCP_EVT_CONNECTED)
        ssl_app_cb(handle, VM_SSL_EVT_CONNECTED);
    else if (event == VM_TCP_EVT_PIPE_CLOSED ||
             event == VM_TCP_EVT_PIPE_BROKEN)
        ssl_app_cb(handle, VM_SSL_EVT_PIPE_CLOSED);
    else
        ssl_app_cb(handle, event);
}

VMINT vm_ssl_is_support(void) { return 1; }

VMINT vm_ssl_connect(const vm_ssl_cntx *ctx)
{
    if (!ctx || !ctx->connection_callback)
        return VM_E_SOC_INVAL;
    ssl_app_cb = ctx->connection_callback;
    tcp_handle++;
    tcp_active = 1;
    tcp_eof = 0;
    tcp_len = 0;
    tcp_pos = 0;
    sim_request_reset();
    tcp_cb = ssl_bridge_cb;
    ssl_app_cb(tcp_handle, VM_SSL_EVT_CONNECTED);
    return tcp_handle;
}

VMINT vm_ssl_write(VMINT handle, const VMUINT8 *buf, VMINT len)
{
    (void)handle;
    if (!tcp_active)
        return VM_E_SOC_ERROR;
    sim_request_append(buf, len);
    return len;
}

VMINT vm_ssl_read(VMINT handle, VMUINT8 *buf, VMINT len)
{
    return vm_tcp_read(handle, buf, len);
}

VMINT vm_ssl_close(VMINT handle)
{
    (void)handle;
    tcp_active = 0;
    tcp_cb = 0;
    ssl_app_cb = 0;
    return 0;
}

static void tcp_queue_response(int code, const char *reason,
                               const void *body, int len)
{
    char head[160];
    int hlen;

    if (!tcp_active || !tcp_cb) return;
    hlen = snprintf(head, sizeof(head),
                    "HTTP/1.0 %d %s\r\n"
                    "Content-Type: application/octet-stream\r\n"
                    "Content-Length: %d\r\n"
                    "Connection: close\r\n\r\n",
                    code, reason, len);
    if (hlen < 0) return;
    if (hlen + len > (int)sizeof(tcp_buf)) return;
    memcpy(tcp_buf, head, (size_t)hlen);
    if (len > 0 && body)
        memcpy(tcp_buf + hlen, body, (size_t)len);
    tcp_len = hlen + len;
    tcp_pos = 0;
    tcp_eof = 1;
    tcp_cb(tcp_handle, VM_TCP_EVT_CAN_READ);
}

static void async_queue_response(int code, const void *body, int len)
{
    async_body = (const unsigned char *)body;
    async_len = len;
    async_code = code;
    async_ready = 1;
    async_content_range[0] = 0;
}

static void sim_http_response(int code, const char *body)
{
    const char *reason = "OK";
    int len = body ? (int)strlen(body) : 0;
    if (code >= 500) reason = "Server Error";
    else if (code >= 400) reason = "Not Found";
    tcp_queue_response(code, reason, body, len);
    async_queue_response(code, body, len);
}

void sim_http_json(const char *body)
{
    sim_http_response(200, body);
}

void sim_http_status(int code, const char *body)
{
    sim_http_response(code, body);
}

void sim_http_stream(const void *body, int len)
{
    tcp_queue_response(200, "OK", body, len);
    async_queue_response(200, body, len);
}

/* ---------------- audio ---------------- */

static int sim_bitstream;

VMINT vm_bitstream_audio_open_pcm(VMINT *handle,
                                  vm_bitstream_pcm_audio_cfg_struct *cfg,
                                  void (*cb)(VMINT, VMINT))
{
    (void)cfg; (void)cb;
    if (!handle) return VM_BITSTREAM_FAILED;
    sim_bitstream = 1;
    *handle = 1;
    return VM_BITSTREAM_SUCCEED;
}

VMINT vm_bitstream_audio_put_data(VMINT handle, VMUINT8 *buf, VMUINT len,
                                  VMUINT *written)
{
    (void)handle; (void)buf;
    if (written) *written = len;
    return VM_BITSTREAM_SUCCEED;
}

VMINT vm_bitstream_audio_start(VMINT handle, vm_bitstream_audio_start_param *p)
{
    (void)handle; (void)p;
    audio_playing = 1;
    audio_paused = 0;
    audio_time = 0;
    return VM_BITSTREAM_SUCCEED;
}

VMINT vm_bitstream_audio_close(VMINT handle)
{
    (void)handle;
    sim_bitstream = 0;
    return VM_BITSTREAM_SUCCEED;
}

VMINT vm_bitstream_audio_finished(VMINT handle)
{
    (void)handle;
    return VM_BITSTREAM_SUCCEED;
}

VMINT vm_bitstream_audio_stop(VMINT handle)
{
    (void)handle;
    audio_playing = 0;
    return VM_BITSTREAM_SUCCEED;
}

VMINT vm_bitstream_audio_get_buffer_status(VMINT handle,
                                           vm_bitstream_audio_buffer_status *status)
{
    (void)handle;
    if (!status)
        return VM_BITSTREAM_FAILED;
    status->total_buf_size = 65536;
    status->free_buf_size = 4096;
    return VM_BITSTREAM_SUCCEED;
}

VMINT vm_bitstream_audio_get_play_time(VMINT handle, VMUINT *current_time)
{
    (void)handle;
    if (!current_time)
        return VM_BITSTREAM_FAILED;
    *current_time = (VMUINT)audio_time;
    return VM_BITSTREAM_SUCCEED;
}

static int host_name_has_ext(VMWSTR filename, const char *ext)
{
    int n = 0, i, j, elen;
    if (!filename) return 0;
    while (filename[n] && n < 260) n++;
    elen = (int)strlen(ext);
    for (i = 0; i + elen <= n; i++) {
        int match = 1;
        for (j = 0; j < elen; j++) {
            int c = (int)filename[i + j];
            int e = (unsigned char)ext[j];
            if (c >= 'a' && c <= 'z') c -= 32;
            if (e >= 'a' && e <= 'z') e -= 32;
            if (c != e) { match = 0; break; }
        }
        if (match) return 1;
    }
    return 0;
}

VMINT vm_audio_play_file_ex(VMWSTR filename, VMUINT start, VMUINT path,
                            void (*cb)(VMINT))
{
    (void)start; (void)path;
    if (getenv("SIM_FAIL_3GP") && host_name_has_ext(filename, ".3GP"))
        return VM_AUDIO_FAILED;
    audio_playing = 1;
    audio_paused = 0;
    audio_time = 0;
    audio_chunk_ms = 0;
    audio_file_plays++;
    audio_cb = cb;
    return VM_AUDIO_SUCCEED;
}

VMINT vm_audio_play_file(VMWSTR filename, void (*cb)(VMINT))
{
    (void)filename;
    return vm_audio_play_file_ex(filename, 0, VM_DEVICE_SPEAKER2, cb);
}

VMINT vm_audio_play_bytes(void *data, VMUINT len, VMUINT8 format,
                          VMUINT start, VMUINT path, void (*cb)(VMINT))
{
    (void)data; (void)start; (void)path;
    audio_playing = 1;
    audio_paused = 0;
    audio_time = 0;
    if (format == VM_FORMAT_AAC) {
        /* Simulated 96 kbps ADTS stream: 12 KB/s. */
        audio_chunk_ms = (int)(len / 12);
        audio_aac_chunks++;
    } else {
        audio_chunk_ms = 30000;
    }
    audio_cb = cb;
    return VM_AUDIO_SUCCEED;
}

VMINT vm_audio_play_bytes_no_block(void *data, VMUINT len, VMUINT8 format,
                                   VMUINT path, void (*cb)(VMINT))
{
    return vm_audio_play_bytes(data, len, format, 0, path, cb);
}

VMINT vm_audio_pause(void (*cb)(VMINT))
{
    (void)cb;
    if (!audio_playing) return VM_AUDIO_FAILED;
    audio_paused = 1;
    return VM_AUDIO_SUCCEED;
}

VMINT vm_audio_resume(void (*cb)(VMINT))
{
    (void)cb;
    if (!audio_playing) return VM_AUDIO_FAILED;
    audio_paused = 0;
    return VM_AUDIO_SUCCEED;
}

VMINT vm_audio_stop(void (*cb)(VMINT))
{
    audio_playing = 0;
    audio_paused = 0;
    if (cb) cb(VM_AUDIO_RESULT_STOP);
    return VM_AUDIO_SUCCEED;
}

VMINT vm_audio_get_time(void) { return audio_time; }
VMINT vm_audio_duration(VMWSTR filename) { (void)filename; return 12000; }
void vm_set_volume(VMINT v) { (void)v; }
void *vm_malloc(int size) { return malloc((size_t)size); }
void vm_free(void *p) { free(p); }
void *vm_calloc(int size) { return calloc(1, (size_t)size); }
static VMINT host_sym_entry(char *symbol)
{
    (void)symbol;
    return 1;
}
VMINT (*vm_get_sym_entry)(char *symbol) = host_sym_entry;

void sim_audio_advance(int ms)
{
    if (!audio_playing || audio_paused)
        return;
    audio_time += ms;
    if (audio_auto_end && audio_chunk_ms > 0 &&
        audio_time >= audio_chunk_ms) {
        audio_playing = 0;
        audio_paused = 0;
        if (audio_cb)
            audio_cb(VM_AUDIO_RESULT_END_OF_FILE);
    }
}

void sim_audio_end(void)
{
    audio_playing = 0;
    audio_paused = 0;
    if (audio_cb) audio_cb(VM_AUDIO_RESULT_END_OF_FILE);
}

void sim_audio_auto_end(int on)
{
    audio_auto_end = on != 0;
}

void sim_audio_reset_counts(void)
{
    audio_aac_chunks = 0;
    audio_file_plays = 0;
}

int sim_aac_chunks(void) { return audio_aac_chunks; }
int sim_file_plays(void) { return audio_file_plays; }
int sim_audio_playing_now(void) { return audio_playing; }

/* Host-only reference DES-ECB decryptor (key "38346591") that shells out to
 * the openssl CLI so the host simulator can exercise the real classic
 * JioSaavn encrypted_media_url path.  The phone build uses the firmware's
 * vm_des_set_key / vm_des_decrypt from the MRE SDK. */
VMINT vm_des_set_key(VMUINT8 key[8])
{
    static const unsigned char expected[8] = {
        '3', '8', '3', '4', '6', '5', '9', '1'
    };

    if (!key || memcmp(key, expected, 8) != 0)
        return -1;
    return 0;
}

VMUINT8 *vm_des_decrypt(VMINT handle, VMUINT8 *input, VMINT input_len,
                        VMINT *output_len)
{
    static VMUINT8 out[256];
    static const char *inpath = "out/fs/host_des.bin";
    char cmd[320];
    FILE *f;
    size_t n;

    if (output_len)
        *output_len = 0;
    if (handle < 0 || !input || input_len <= 0 ||
        input_len >= (VMINT)sizeof(out))
        return 0;
    f = fopen(inpath, "wb");
    if (!f)
        return 0;
    if (fwrite(input, 1, (size_t)input_len, f) != (size_t)input_len) {
        fclose(f);
        return 0;
    }
    fclose(f);
    snprintf(cmd, sizeof(cmd),
             "openssl enc -des-ecb -d -nopad -provider legacy "
             "-provider default -K 3338333436353931 -in %s 2>/dev/null",
             inpath);
    f = popen(cmd, "r");
    if (!f)
        return 0;
    n = fread(out, 1, sizeof(out), f);
    pclose(f);
    remove(inpath);
    if (n == 0)
        return 0;
    if (output_len)
        *output_len = (VMINT)n;
    return out;
}
