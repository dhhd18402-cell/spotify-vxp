/* Raw TCP HTTP client for Nokia S30+ MRE.
 *
 * The stock MRE async HTTP stack (vm_asyn_http_req) is accepted by the
 * runtime but never delivers data on this phone.  Opera Mini, which does
 * work, bypasses that stack completely: it resolves with
 * vm_soc_get_host_by_name and talks to the network with vm_tcp_connect /
 * vm_tcp_read / vm_tcp_write, using the default APN and WAP proxy settings
 * returned by vm_get_default_apn_info.  This client uses the same path.
 *
 * Plain HTTP remains the default for the Worker mirrors and the India
 * Discover catalogue.  International song searches use JioSaavn's official
 * api.php first over HTTPS.  v24 no longer uses the firmware's obsolete
 * vm_ssl stack: an embedded BearSSL TLS 1.2 client drives the same raw
 * vm_tcp_* sockets, connects to jiosaavn.com (GoDaddy RSA certificate) with
 * SNI and sends Host: www.jiosaavn.com.  The classic search response
 * encrypts media URLs with DES-ECB (key "38346591");
 * api_decrypt_media_url() base64-decodes and decrypts them to plain HTTP
 * audio URLs on the Saavn CDN.
 */
#include <string.h>

#include "vmsys.h"
#include "vmtimer.h"
#include "vmio.h"
#include "vmchset.h"
#include "vmstdlib.h"
#include "vmsock.h"
#include "vmhttp.h"
#include "vmssl.h"

#include "app.h"
#include "inflate.h"

#ifndef HOST_SIM
/* Embedded BearSSL TLS 1.2 client.  The firmware's vm_ssl stack is the old
 * TLS 1.0/1.1 implementation and cannot handshake with modern CDNs; BearSSL
 * runs TLS over the same raw vm_tcp_* sockets instead.  As in peanut.vxp's
 * bearssl_impl.c, neutralise C99 'inline' so the amalgamated declarations
 * match the implementation definitions. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#define inline
#include "bearssl.h"
#include "certificates.h"
#undef inline
#pragma GCC diagnostic pop
#endif

#define NET_JSON_MAX        (80 * 1024)
#define NET_AUDIO_MAX       (6 * 1024 * 1024)
/* JioSaavn's HTTPS responses carry ~2.1 KB of Set-Cookie/CSP headers, so the
 * old 2 KB buffer rejected the official search with HEADER TOO LARGE right
 * after a successful BearSSL handshake. */
#define NET_HEADER_MAX      8192
#define NET_REQUEST_MAX     512
#define NET_READ_CHUNK      512
#define NET_CHUNK_BUF       512

#define NET_JSON_TIMEOUT    60000
#define NET_AUDIO_TIMEOUT   900000
#define NET_CONNECT_TIMEOUT 12000
#define NET_SEND_TIMEOUT    10000
#define NET_TLS_TIMEOUT     60000
#define NET_JSON_IDLE       30000
#define NET_AUDIO_IDLE      45000
#define NET_ASYNC_JSON_TIMEOUT  60000
#define NET_ASYNC_AUDIO_TIMEOUT 120000
#define NET_TICK_MS         250

typedef enum {
    ST_IDLE = 0,
    ST_RESOLVING,
    ST_CONNECTING,
    ST_SENDING,
    ST_RECEIVING,
    ST_ASYNC
} NetState;

typedef struct {
    unsigned char use_proxy;
    unsigned char apn;
    unsigned char literal;
    char host[24];
    int port;
} NetAttempt;

static int s_active;
static int s_is_audio;
static int s_is_https;
static int s_state;
static VMINT s_sock;
static VMINT s_timer;
static unsigned int s_start_tick;
static unsigned int s_last_tick;
static unsigned int s_connect_tick;

static char s_url[256];
static char s_host[96];
static char s_path[256];
static int s_port;
static char s_request[NET_REQUEST_MAX];
static int s_request_len;
static int s_request_gzip;
static int s_request_sent;
static char s_connect_host[96];
static int s_connect_port;
static int s_use_proxy;

static char s_header[NET_HEADER_MAX + 1];
static int s_header_len;
static int s_header_done;
static char s_body[NET_JSON_MAX + 1];
static char s_decoded[NET_JSON_MAX + 1];
static int s_body_len;
static int s_gzip;
static int s_expected;
static int s_status;
static int s_total;
static int s_eof;
static int s_stable;
static int s_chunked;
static int s_chunk_state;    /* 0=size line, 1=data, 2=data CRLF, 3=trailer */
static int s_chunk_left;
static int s_chunk_line_len;
static char s_chunk_line[40];
static unsigned char s_chunk_buf[NET_CHUNK_BUF];
static int s_chunk_buf_len;

static int s_error;
static char s_error_msg[40];
static char s_https_status[20] = "TLS ...";
static char s_audio_path[40];
static char s_audio_name[20];
static VMFILE s_file;
static int s_finish_pending;
static int s_finish_ok;

static api_json_cb s_json_cb;
static api_audio_cb s_audio_cb;

static NetAttempt s_attempts[5];
static int s_attempt_count;
static int s_attempt_idx;
static int s_attempt_failed;
static vm_apn_info_ext s_apn_info;
static vm_soc_dns_result s_dns;
static VMUINT s_dns_a;
static int s_ip_variant;
static int s_connect_by_name;
static int s_absolute_request;
static int s_connect_timeout;

/* Fallback to the stock MRE asynchronous HTTP stack.  The raw TCP path is
 * preferred (Opera Mini uses it), but some phones only allow name
 * resolution through this stack. */
static int s_async_tried;
static int s_async_active;
static VMINT s_async_handle;
static int s_async_got;
static int s_async_total;
static int s_async_fallback_raw;
static char s_async_stage[12];

#ifndef HOST_SIM
/* BearSSL runs half-duplex: the request is sent first, then the response is
 * read.  One shared 16 KB record buffer keeps RAM use reasonable. */
static br_ssl_client_context s_tls;
static br_x509_minimal_context s_x509;
static unsigned char s_tls_iobuf[BR_SSL_BUFSIZE_MONO];
static int s_tls_ready;
static int s_tls_req_sent;
#endif

static void net_poll(void);
static int net_start_attempt(int idx);
static void net_finish(int ok);
static void net_handle_finish(void);
static void net_attempt_failed(const char *msg);
static void net_fatal(const char *msg);
static void net_close_socket(void);
static void net_send(void);
static void net_read(void);
static int net_feed(const unsigned char *data, int n);
static int net_feed_body(const unsigned char *data, int n);
static int net_body_write(const unsigned char *data, int n);
static int net_parse_header(void);
static int net_chunk_flush(void);
static void net_eof(void);
static void net_start_connect(void);
static void net_format_ip(VMUINT a, int variant);
static void net_resolve(void);
static void net_tcp_cb(VMINT handle, VMINT event);
#ifdef HOST_SIM
static void net_ssl_cb(VMINT handle, VMINT event);
static int net_start_ssl(void);
#else
static unsigned long net_days_since_0(int y, int m, int d);
static const char *net_tls_error_msg(int err);
static int net_tls_start(void);
static void net_tls_step(void);
#endif
static VMINT net_dns_cb(vm_soc_dns_result *result);
static int net_parse_url(const char *url);
static int net_build_request(void);
static int net_open_audio(void);
static void net_delete_audio(void);
static void net_set_error(const char *msg);
static void net_set_http_error(int code);
static int net_ci_prefix(const char *s, const char *prefix);
static int net_ci_contains(const char *s, const char *needle);
static void net_async_start(void);
static int net_async_submit(int first);
static void net_async_cb(VMINT bResponse, void *pSession);
static void net_async_notify(VMINT state, VMINT param, void *session);
static void net_async_fail(const char *msg);
static int net_async_range_total(http_session_t *session);

static int to_ucs2(const char *ascii, VMINT16 *out, int bytes)
{
    return vm_ascii_to_ucs2((VMWSTR)out, bytes, (VMSTR)ascii);
}

void api_init(void)
{
    memset(&s_apn_info, 0, sizeof(s_apn_info));
    memset(&s_dns, 0, sizeof(s_dns));
    s_url[0] = 0;
    s_host[0] = 0;
    s_path[0] = 0;
    s_is_https = 0;
    s_header[0] = 0;
    s_body[0] = 0;
    s_decoded[0] = 0;
    s_gzip = 0;
    s_error_msg[0] = 0;
    s_audio_path[0] = 0;
    s_audio_name[0] = 0;
    s_sock = -1;
    s_timer = -1;
    s_file = -1;
    s_active = 0;
    s_state = ST_IDLE;
    s_async_tried = 0;
    s_async_active = 0;
    s_async_handle = -1;
    s_async_fallback_raw = 0;
    s_async_stage[0] = 0;
#ifndef HOST_SIM
    s_tls_ready = 0;
    s_tls_req_sent = 0;
#endif
}

int api_busy(void) { return s_active; }
int api_bytes(void) { return s_is_audio ? s_total : s_body_len; }
int api_total_bytes(void) { return s_expected; }
int api_is_download(void) { return s_is_audio; }
const char *api_audio_path(void)
{
    if (!s_is_audio || !s_active || !s_audio_path[0])
        return 0;
    return s_audio_path;
}
const char *api_last_audio_path(void)
{
    return s_audio_path[0] ? s_audio_path : 0;
}
int api_audio_live(void)
{
    return s_active && s_is_audio && s_file >= 0 && s_total > 0;
}
int api_audio_sync(void)
{
    if (!s_active || !s_is_audio || s_file < 0)
        return 0;
    return vm_file_commit(s_file) == 0;
}
int api_audio_read_at(unsigned int off, void *buf, unsigned int len)
{
    VMINT pos;
    VMUINT nread = 0;
    VMINT rc;
    int ok;

    if (!api_audio_live() || !buf || len == 0)
        return 0;
    if (off > (unsigned int)s_total || len > (unsigned int)s_total - off)
        return 0;
    pos = vm_file_tell(s_file);
    if (pos < 0)
        return 0;
    if (vm_file_seek(s_file, (VMINT)off, BASE_BEGIN) != 0)
        return 0;
    rc = vm_file_read(s_file, buf, len, &nread);
    ok = (rc > 0 && nread == len);
    vm_file_seek(s_file, pos, BASE_BEGIN);
    return ok;
}
const char *api_error(void) { return s_error_msg; }
const char *api_https_status(void) { return s_https_status; }

static void net_set_error(const char *msg)
{
    s_error = 1;
    strncpy(s_error_msg, msg, sizeof(s_error_msg) - 1);
    s_error_msg[sizeof(s_error_msg) - 1] = 0;
}

static void net_set_http_error(int code)
{
    char msg[20];
    int n = 0;

    if (code <= 0) {
        net_set_error("HTTP ERROR");
        return;
    }
    msg[n++] = 'H';
    msg[n++] = 'T';
    msg[n++] = 'T';
    msg[n++] = 'P';
    msg[n++] = ' ';
    if (code >= 100)
        msg[n++] = (char)('0' + (code / 100) % 10);
    msg[n++] = (char)('0' + (code / 10) % 10);
    msg[n++] = (char)('0' + code % 10);
    msg[n] = 0;
    net_set_error(msg);
}

static int net_ci_prefix(const char *s, const char *prefix)
{
    while (*prefix) {
        char a = *s++;
        char b = *prefix++;
        if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
        if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
        if (a != b)
            return 0;
    }
    return 1;
}

static int net_ci_contains(const char *s, const char *needle)
{
    const char *p;
    int n = (int)strlen(needle);

    if (n <= 0)
        return 1;
    for (p = s; *p; p++) {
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
        if (i == n)
            return 1;
    }
    return 0;
}

static int net_parse_url(const char *url)
{
    const char *p;
    const char *h;
    int n;
    int port;

    if (!url)
        return 0;
    strncpy(s_url, url, sizeof(s_url) - 1);
    s_url[sizeof(s_url) - 1] = 0;
    s_is_https = 0;
    if (!strncmp(url, "https://", 8)) {
        s_is_https = 1;
        p = url + 8;
        port = 443;
    } else if (!strncmp(url, "http://", 7)) {
        p = url + 7;
        port = 80;
    } else {
        net_set_error("BAD URL");
        return 0;
    }
    h = p;
    while (*p && *p != '/' && *p != ':')
        p++;
    n = (int)(p - h);
    if (n <= 0 || n >= (int)sizeof(s_host)) {
        net_set_error("BAD URL");
        return 0;
    }
    memcpy(s_host, h, (size_t)n);
    s_host[n] = 0;

    if (*p == ':') {
        port = 0;
        p++;
        while (*p >= '0' && *p <= '9') {
            port = port * 10 + (*p - '0');
            p++;
        }
        if (port <= 0 || port > 65535) {
            net_set_error("BAD URL");
            return 0;
        }
    }
    if (*p == '/') {
        if (strlen(p) >= sizeof(s_path)) {
            net_set_error("URL TOO LONG");
            return 0;
        }
        strcpy(s_path, p);
    } else {
        strcpy(s_path, "/");
    }
    s_port = port;
    return 1;
}

/* The official JioSaavn API is normally reached as www.jiosaavn.com, but
 * that name currently serves an ECDSA-only TLS endpoint.  jiosaavn.com
 * reaches the same API origin with an RSA certificate; HTTP/1.1 still needs
 * the canonical www virtual host in the Host header. */
static const char *net_request_host(void)
{
    if (!strcmp(s_host, "jiosaavn.com"))
        return "www.jiosaavn.com";
    return s_host;
}

static int net_build_request(void)
{
    int n = 0;
    const char *req_host = net_request_host();

    /* Direct connections use origin-form, exactly like gpt.vxp.  A WAP
     * proxy needs the absolute URI form, so keep both request shapes. */
    if (s_absolute_request) {
        if (s_port != 80)
            n = sprintf(s_request, "GET http://%s:%d%s HTTP/1.1\r\n",
                        s_host, s_port, s_path);
        else
            n = sprintf(s_request, "GET http://%s%s HTTP/1.1\r\n",
                        s_host, s_path);
    } else {
        n = sprintf(s_request, "GET %s HTTP/1.1\r\n", s_path);
    }

    if (s_port != 80 && !(s_is_https && s_port == 443))
        n += sprintf(s_request + n, "Host: %s:%d\r\n", req_host, s_port);
    else
        n += sprintf(s_request + n, "Host: %s\r\n", req_host);
    n += sprintf(s_request + n, "User-Agent: SpotifyMRE/1.0\r\n");
    n += sprintf(s_request + n, "Accept: %s\r\n",
                 s_is_audio ? "*/*" : "application/json");
    /* Ask JSON endpoints for gzip: JioSaavn/Workers/iTunes all honour it and
     * a 19-28 KB JSON reply shrinks to ~0.7-3.5 KB on the wire, which matters
     * far more than the tiny inflate cost on EDGE.  Audio stays identity. */
    n += sprintf(s_request + n, "Accept-Encoding: %s\r\n",
                 (s_is_audio || !s_request_gzip) ? "identity" : "gzip");
    if (s_use_proxy)
        n += sprintf(s_request + n, "Proxy-Connection: close\r\n");
    n += sprintf(s_request + n, "Connection: close\r\n");
    n += sprintf(s_request + n, "\r\n");

    if (n <= 0 || n >= (int)sizeof(s_request)) {
        net_set_error("URL TOO LONG");
        return 0;
    }
    s_request_len = n;
    return 1;
}

static void add_attempt(int use_proxy, int apn, int literal,
                        const char *host, int port)
{
    NetAttempt *a;

    if (s_attempt_count >= (int)(sizeof(s_attempts) / sizeof(s_attempts[0])))
        return;
    a = &s_attempts[s_attempt_count++];
    a->use_proxy = (unsigned char)use_proxy;
    a->apn = (unsigned char)apn;
    a->literal = (unsigned char)literal;
    a->host[0] = 0;
    a->port = port;
    if (literal && host) {
        strncpy(a->host, host, sizeof(a->host) - 1);
        a->host[sizeof(a->host) - 1] = 0;
    }
}

static int net_proxy_valid(void)
{
    if (!s_apn_info.proxy_ip[0])
        return 0;
    if (!strcmp(s_apn_info.proxy_ip, "0.0.0.0"))
        return 0;
    if (!strcmp(s_apn_info.proxy_ip, "000.000.000.000"))
        return 0;
    return 1;
}

static void net_prepare_attempts(void)
{
    int have_proxy = 0;
    int proxy_port = 0;

    s_attempt_count = 0;
    s_attempt_idx = 0;
    s_connect_by_name = 0;
    s_absolute_request = 0;
    if (s_is_https) {
        /* BearSSL drives raw TCP, so HTTPS can use the same literal-IP
         * fallback as HTTP.  Keep the hostname first (SNI is still s_host),
         * then pin the current JioSaavn origin A records.  This bypasses a
         * broken/unreachable MRE DNS path on the phone without changing the
         * Host header or certificate check. */
        add_attempt(0, VM_TCP_APN_CMNET, 0, 0, 443);
        if (!strcmp(s_host, "jiosaavn.com")) {
            add_attempt(0, VM_TCP_APN_CMNET, 1, "20.157.202.72", 443);
        } else if (!strcmp(s_host, "www.jiosaavn.com")) {
            add_attempt(0, VM_TCP_APN_CMNET, 1, "23.212.164.88", 443);
            add_attempt(0, VM_TCP_APN_CMNET, 1, "23.212.164.90", 443);
        }
        return;
    }
    memset(&s_apn_info, 0, sizeof(s_apn_info));
    if (vm_get_default_apn_info(&s_apn_info) == 0) {
        s_apn_info.proxy_ip[sizeof(s_apn_info.proxy_ip) - 1] = 0;
        have_proxy = net_proxy_valid();
        proxy_port = (int)s_apn_info.proxy_port;
        if (proxy_port <= 0 || proxy_port > 65535)
            proxy_port = 80;
    }

    /* 1. gpt.vxp's proven path: hostname straight to vm_tcp_connect. */
    add_attempt(0, VM_TCP_APN_CMNET, 0, 0, 80);

    /* 2. Skip DNS if the API host resolves but the MRE resolver hangs.
     * Current Cloudflare A records differ per Worker; Cloudflare routes by
     * the Host header, so pin each host to its own current pair. */
    if (!strcmp(s_host, "jiosaavn-api.uranophilelab.workers.dev")) {
        add_attempt(0, VM_TCP_APN_CMNET, 1, "104.21.90.212", 80);
        add_attempt(0, VM_TCP_APN_CMNET, 1, "172.67.161.106", 80);
    } else if (!strcmp(s_host,
                        "unofficial-jiosaavn-api.shreejaybhay26.workers.dev")) {
        add_attempt(0, VM_TCP_APN_CMNET, 1, "104.21.1.221", 80);
        add_attempt(0, VM_TCP_APN_CMNET, 1, "172.67.128.26", 80);
    }

    /* The audio CDN is served by Akamai, not Cloudflare.  On some Vi/2G
     * sessions the hostname connect or DNS lookup picks a bad edge and the
     * single audio attempt times out even though the Worker API worked.
     * Keep the hostname as attempt 1, then retry the two current A records
     * before falling back to the carrier proxy.  Akamai routes by the Host
     * header, so the certificate-free HTTP request still selects the right
     * virtual host. */
    if (!strcmp(s_host, "aac.saavncdn.com")) {
        add_attempt(0, VM_TCP_APN_CMNET, 1, "103.216.204.10", 80);
        add_attempt(0, VM_TCP_APN_CMNET, 1, "103.216.204.26", 80);
    }

    /* 3. Some Vi/2G profiles block direct TCP but allow the carrier WAP
     * proxy.  The proxy needs absolute-form GET; net_build_request()
     * switches to it when this attempt is active. */
    if (have_proxy) {
        add_attempt(1, VM_TCP_APN_CMNET, 1, s_apn_info.proxy_ip, proxy_port);
        add_attempt(1, VM_TCP_APN_CMWAP, 1, s_apn_info.proxy_ip, proxy_port);
    }
}

static int net_start_attempt(int idx)
{
    unsigned int now;

    if (idx < 0 || idx >= s_attempt_count)
        return 0;

    s_attempt_idx = idx;
    s_state = ST_CONNECTING;
    s_header_len = 0;
    s_header[0] = 0;
    s_header_done = 0;
    s_body_len = 0;
    s_body[0] = 0;
    s_gzip = 0;
    s_expected = -1;
    s_status = 0;
    s_total = 0;
    s_eof = 0;
    s_stable = 0;
    s_chunked = 0;
    s_chunk_state = 0;
    s_chunk_left = 0;
    s_chunk_line_len = 0;
    s_chunk_buf_len = 0;
    s_request_sent = 0;
    s_error = 0;
    s_error_msg[0] = 0;
    s_attempt_failed = 0;
    /* Never keep a stale TLS OK from an earlier request on screen while a
     * new attempt is still connecting or handshaking. */
    if (s_is_https)
        strcpy(s_https_status, "TLS ...");

    s_use_proxy = s_attempts[idx].use_proxy;
    s_absolute_request = s_use_proxy;
    if (s_is_https)
        s_connect_timeout = s_attempts[idx].literal ? 8000 : 25000;
    else
        s_connect_timeout = (idx == 0) ? NET_CONNECT_TIMEOUT : 7000;
    s_apn_info.proxy_ip[sizeof(s_apn_info.proxy_ip) - 1] = 0;
    s_dns_a = 0;
    s_ip_variant = 0;

    if (!net_build_request())
        return 0;

    if (s_is_audio) {
        net_delete_audio();
        if (!net_open_audio())
            return 0;
    }

    now = (unsigned int)vm_get_tick_count();
    s_start_tick = now;
    s_last_tick = now;
    s_connect_tick = now;

#ifdef HOST_SIM
    if (s_is_https)
        return net_start_ssl();
#else
    /* Match the phone-proven peanut-vxp ordering: initialise BearSSL (and
     * its entropy seed file) before starting the TCP connect, not inside
     * the VM's CONNECTED callback. */
    if (s_is_https && !net_tls_start())
        return 0;
#endif

    if (s_attempts[idx].literal) {
        strncpy(s_connect_host, s_attempts[idx].host,
                sizeof(s_connect_host) - 1);
        s_connect_host[sizeof(s_connect_host) - 1] = 0;
        s_connect_port = s_attempts[idx].port;
        s_connect_by_name = 0;
        net_start_connect();
    } else {
        strncpy(s_connect_host, s_host, sizeof(s_connect_host) - 1);
        s_connect_host[sizeof(s_connect_host) - 1] = 0;
        s_connect_port = s_port;
        /* UstadMobile's working socket example gives vm_tcp_connect() the
         * host name directly.  Let the MRE stack resolve it first; if that
         * fails, fall back to vm_soc_get_host_by_name(). */
        s_connect_by_name = 1;
        net_start_connect();
    }

    return 1;
}

static void net_format_ip(VMUINT a, int variant)
{
    if (!variant) {
        sprintf(s_connect_host, "%u.%u.%u.%u",
                (unsigned)((a >> 24) & 255),
                (unsigned)((a >> 16) & 255),
                (unsigned)((a >> 8) & 255),
                (unsigned)(a & 255));
    } else {
        sprintf(s_connect_host, "%u.%u.%u.%u",
                (unsigned)(a & 255),
                (unsigned)((a >> 8) & 255),
                (unsigned)((a >> 16) & 255),
                (unsigned)((a >> 24) & 255));
    }
}

static void net_resolve(void)
{
    VMINT rc;

    s_state = ST_RESOLVING;
    s_connect_by_name = 0;
    s_connect_tick = (unsigned int)vm_get_tick_count();
    s_dns_a = 0;
    s_ip_variant = 0;
    memset(&s_dns, 0, sizeof(s_dns));
    rc = vm_soc_get_host_by_name((VMINT)s_attempts[s_attempt_idx].apn,
                                 (const VMCHAR *)s_connect_host,
                                 &s_dns, net_dns_cb);
    if (rc == VM_E_SOC_SUCCESS) {
        if (s_dns.num <= 0) {
            net_attempt_failed("DNS FAIL");
            return;
        }
        s_dns_a = s_dns.address[0];
        net_format_ip(s_dns_a, 0);
        net_start_connect();
    } else if (rc != VM_E_SOC_WOULDBLOCK) {
        net_attempt_failed("DNS FAIL");
    }
}

static VMINT net_dns_cb(vm_soc_dns_result *result)
{
    if (!s_active || s_state != ST_RESOLVING)
        return 0;
    if (!result || result->num <= 0) {
        net_attempt_failed("DNS FAIL");
        return 0;
    }
    s_dns_a = result->address[0];
    net_format_ip(s_dns_a, 0);
    net_start_connect();
    return 0;
}

#ifdef HOST_SIM
static int net_start_ssl(void)
{
    vm_ssl_cntx ctx;
    VMINT handle;
    static VMCHAR ssl_ua[] = "SpotifyMRE/1.0";

    if (!vm_ssl_is_support()) {
        strcpy(s_https_status, "TLS NO");
        net_set_error("TLS UNSUPPORTED");
        return 0;
    }
    strcpy(s_https_status, "TLS ...");
    memset(&ctx, 0, sizeof(ctx));
    ctx.host = s_host;
    ctx.port = s_port;
    ctx.connection_callback = net_ssl_cb;
    /* The search query is not a secret, and an old phone may not have a
     * current root store.  Encryption still protects the response in
     * transit; certificate pinning is not practical here. */
    ctx.authmod = VM_SSL_VERIFY_NONE;
    ctx.ua = ssl_ua;
    handle = vm_ssl_connect(&ctx);
    if (handle < 0) {
        strcpy(s_https_status, "TLS FAIL");
        net_set_error("TLS CONNECT FAIL");
        return 0;
    }
    s_sock = handle;
    return 1;
}
#else
static unsigned long net_days_since_0(int y, int m, int d)
{
    static const int cum[12] = {
        0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334
    };
    unsigned long days;

    y--;
    days = 365UL * (unsigned long)(y + 1) + (unsigned long)(y / 4)
           - (unsigned long)(y / 100) + (unsigned long)(y / 400);
    y++;
    days += (unsigned long)(cum[m - 1] + d - 1);
    if (m > 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0))
        days++;
    return days;
}

static const char *net_tls_error_msg(int err)
{
    if (err == BR_ERR_X509_EXPIRED || err == BR_ERR_X509_BAD_TIME ||
        err == BR_ERR_X509_TIME_UNKNOWN)
        return "TLS TIME";
    if (err >= BR_ERR_X509_OK && err <= BR_ERR_X509_NOT_TRUSTED)
        return "TLS CERT";
    if (err == BR_ERR_NO_RANDOM)
        return "TLS RANDOM";
    if (err == BR_ERR_TOO_LARGE)
        return "TLS LARGE";
    return "TLS FAIL";
}

static int net_tls_start(void)
{
    vm_time_t t;
    int year, mon, day, hour, min, sec;

    br_ssl_client_init_full(&s_tls, &s_x509, TAs, TAs_NUM);
    br_ssl_engine_set_buffer(&s_tls.eng, s_tls_iobuf, sizeof(s_tls_iobuf), 0);

    memset(&t, 0, sizeof(t));
    if (vm_get_time(&t) != 0 || t.year < 2026 ||
        t.mon < 1 || t.mon > 12 || t.day < 1 || t.day > 31 ||
        (t.year == 2026 && (t.mon < 12 || (t.mon == 12 && t.day < 17)))) {
        /* The RTC on many phones is never set.  Use a date inside the
         * current JioSaavn certificate validity window in that case.  A
         * phone clock that is set to a later year is trusted. */
        year = 2026;
        mon = 12;
        day = 17;
        hour = 12;
        min = 0;
        sec = 0;
    } else {
        year = t.year;
        mon = t.mon;
        day = t.day;
        hour = t.hour;
        min = t.min;
        sec = t.sec;
        if (hour < 0 || hour > 23) hour = 12;
        if (min < 0 || min > 59) min = 0;
        if (sec < 0 || sec > 59) sec = 0;
    }
    br_x509_minimal_set_time(&s_x509, net_days_since_0(year, mon, day),
                             (unsigned long)(hour * 3600 + min * 60 + sec));

    s_tls_ready = 0;
    s_tls_req_sent = 0;
    strcpy(s_https_status, "TLS ...");

    if (!br_ssl_client_reset(&s_tls, s_host, 0)) {
        int err = br_ssl_engine_last_error(&s_tls.eng);
        strcpy(s_https_status, "TLS FAIL");
        net_set_error(net_tls_error_msg(err));
        return 0;
    }
    return 1;
}

/* Drive the BearSSL engine until it would block, the transfer completes, or
 * an error occurs.  Adapted from the proven peanut.vxp net.c client. */
static void net_tls_step(void)
{
    if (!s_active || s_sock < 0)
        return;

    for (;;) {
        unsigned st;

        if (!s_active || s_finish_pending)
            return;
        st = br_ssl_engine_current_state(&s_tls.eng);

        if (st & BR_SSL_CLOSED) {
            int err = br_ssl_engine_last_error(&s_tls.eng);
            if (err == 0)
                net_eof();
            else {
                strcpy(s_https_status, "TLS FAIL");
                net_attempt_failed(net_tls_error_msg(err));
            }
            return;
        }

        if (st & BR_SSL_SENDREC) {
            size_t len = 0;
            unsigned char *b = br_ssl_engine_sendrec_buf(&s_tls.eng, &len);
            VMINT n;
            if (!b || len == 0)
                break;
            n = vm_tcp_write(s_sock, b, (VMINT)len);
            if (n > 0) {
                br_ssl_engine_sendrec_ack(&s_tls.eng, (size_t)n);
                s_last_tick = (unsigned int)vm_get_tick_count();
                continue;
            } else if (n == 0) {
                br_ssl_engine_sendrec_ack(&s_tls.eng, len);
                s_last_tick = (unsigned int)vm_get_tick_count();
                continue;
            } else if (n == VM_E_SOC_WOULDBLOCK) {
                break;
            } else {
                net_attempt_failed("SEND FAIL");
                return;
            }
        }

        if (st & BR_SSL_SENDAPP) {
            if (!s_tls_req_sent) {
                size_t len = 0;
                unsigned char *b = br_ssl_engine_sendapp_buf(&s_tls.eng, &len);
                if (b && len > 0) {
                    size_t remain = (size_t)(s_request_len - s_request_sent);
                    size_t n = remain < len ? remain : len;
                    memcpy(b, s_request + s_request_sent, n);
                    br_ssl_engine_sendapp_ack(&s_tls.eng, n);
                    s_request_sent += (int)n;
                    s_last_tick = (unsigned int)vm_get_tick_count();
                    if (!s_tls_ready) {
                        s_tls_ready = 1;
                        strcpy(s_https_status, "TLS OK");
                    }
                    if (s_request_sent >= s_request_len) {
                        s_tls_req_sent = 1;
                        br_ssl_engine_flush(&s_tls.eng, 1);
                    }
                    continue;
                }
            }
        }

        if (st & BR_SSL_RECVAPP) {
            size_t len = 0;
            unsigned char *b = br_ssl_engine_recvapp_buf(&s_tls.eng, &len);
            if (b && len > 0) {
                unsigned char tmp[NET_READ_CHUNK];
                size_t n = len > sizeof(tmp) ? sizeof(tmp) : len;
                memcpy(tmp, b, n);
                br_ssl_engine_recvapp_ack(&s_tls.eng, n);
                s_last_tick = (unsigned int)vm_get_tick_count();
                if (!net_feed(tmp, (int)n))
                    return;
                if (!s_active || s_finish_pending)
                    return;
                continue;
            }
        }

        if (st & BR_SSL_RECVREC) {
            size_t len = 0;
            unsigned char *b = br_ssl_engine_recvrec_buf(&s_tls.eng, &len);
            VMINT n;
            if (!b || len == 0)
                break;
            n = vm_tcp_read(s_sock, b, (VMINT)len);
            if (n > 0) {
                br_ssl_engine_recvrec_ack(&s_tls.eng, (size_t)n);
                s_last_tick = (unsigned int)vm_get_tick_count();
                continue;
            } else if (n == 0 || n == VM_E_SOC_WOULDBLOCK) {
                break;
            } else if (n == VM_TCP_READ_EOF) {
                if (s_tls_req_sent)
                    net_eof();
                else
                    net_attempt_failed("CONNECTION LOST");
                return;
            } else {
                net_attempt_failed("READ FAIL");
                return;
            }
        }
        break;
    }

    if (s_active && !s_finish_pending && s_state == ST_SENDING &&
        s_tls_req_sent) {
        unsigned st = br_ssl_engine_current_state(&s_tls.eng);
        if (!(st & (BR_SSL_SENDREC | BR_SSL_CLOSED))) {
            s_state = ST_RECEIVING;
            s_last_tick = (unsigned int)vm_get_tick_count();
            /* Give the response body its own full JSON timeout instead of
             * counting the TCP connect and TLS handshake against it. */
            s_start_tick = s_last_tick;
        }
    }
}
#endif

static void net_start_connect(void)
{
    VMINT handle;

    s_state = ST_CONNECTING;
    s_connect_tick = (unsigned int)vm_get_tick_count();
    s_sock = -1;
    handle = vm_tcp_connect(s_connect_host, (VMINT)s_connect_port,
                            (VMINT)s_attempts[s_attempt_idx].apn,
                            net_tcp_cb);
    if (s_sock < 0) {
        if (handle < 0) {
            if (s_connect_by_name) {
                net_resolve();
                return;
            }
            net_attempt_failed("CONNECT FAIL");
            return;
        }
        s_sock = handle;
    }
}

static void net_send(void)
{
    if (!s_active || s_state != ST_SENDING || s_sock < 0)
        return;

    while (s_request_sent < s_request_len) {
        VMINT n;
        if (s_is_https)
            n = vm_ssl_write(s_sock,
                             (const VMUINT8 *)(s_request + s_request_sent),
                             s_request_len - s_request_sent);
        else
            n = vm_tcp_write(s_sock, s_request + s_request_sent,
                             s_request_len - s_request_sent);
        if (n > 0) {
            s_request_sent += (int)n;
            s_last_tick = (unsigned int)vm_get_tick_count();
        } else if (n == 0) {
            /* The MRE TCP API documents any non-negative value as success;
             * the whole write is accepted in this case. */
            s_request_sent = s_request_len;
        } else if (n == VM_E_SOC_WOULDBLOCK) {
            return;
        } else {
            net_attempt_failed("SEND FAIL");
            return;
        }
    }
    s_state = ST_RECEIVING;
    s_last_tick = (unsigned int)vm_get_tick_count();
}

static void net_read(void)
{
    unsigned char buf[NET_READ_CHUNK];

    if (!s_active || s_sock < 0)
        return;

    while (s_active && !s_header_done) {
        VMINT n = s_is_https
                    ? vm_ssl_read(s_sock, (VMUINT8 *)buf, (VMINT)sizeof(buf))
                    : vm_tcp_read(s_sock, buf, (VMINT)sizeof(buf));
        if (n > 0) {
            s_last_tick = (unsigned int)vm_get_tick_count();
            if (!net_feed(buf, (int)n))
                return;
        } else if (n == 0) {
            return;
        } else if (n == VM_TCP_READ_EOF) {
            net_eof();
            return;
        } else if (n == VM_E_SOC_WOULDBLOCK) {
            return;
        } else {
            net_attempt_failed("READ FAIL");
            return;
        }
    }

    while (s_active) {
        VMINT n = s_is_https
                    ? vm_ssl_read(s_sock, (VMUINT8 *)buf, (VMINT)sizeof(buf))
                    : vm_tcp_read(s_sock, buf, (VMINT)sizeof(buf));
        if (n > 0) {
            s_last_tick = (unsigned int)vm_get_tick_count();
            if (!net_feed(buf, (int)n))
                return;
        } else if (n == 0) {
            return;
        } else if (n == VM_TCP_READ_EOF) {
            net_eof();
            return;
        } else if (n == VM_E_SOC_WOULDBLOCK) {
            return;
        } else {
            net_attempt_failed("READ FAIL");
            return;
        }
    }
}

static int net_feed(const unsigned char *data, int n)
{
    int i = 0;

    if (!s_header_done) {
        while (i < n) {
            if (s_header_len >= NET_HEADER_MAX - 1) {
                net_fatal("HEADER TOO LARGE");
                return 0;
            }
            s_header[s_header_len++] = (char)data[i++];
            s_header[s_header_len] = 0;
            if (s_header_len >= 4 &&
                s_header[s_header_len - 4] == '\r' &&
                s_header[s_header_len - 3] == '\n' &&
                s_header[s_header_len - 2] == '\r' &&
                s_header[s_header_len - 1] == '\n') {
                if (!net_parse_header())
                    return 0;
                s_header_done = 1;
                break;
            }
        }
        if (!s_header_done)
            return 1;
    }
    if (i < n)
        return net_feed_body(data + i, n - i);
    return 1;
}

static int net_parse_header(void)
{
    char *p;
    int code = 0;

    if (!s_header_done) {
        /* s_header already contains the terminating CRLFCRLF. */
    }
    if (strncmp(s_header, "HTTP/", 5) != 0) {
        net_fatal("BAD RESPONSE");
        return 0;
    }
    {
        char *q = s_header + 5;
        while (*q && *q != ' ')
            q++;
        while (*q == ' ')
            q++;
        while (*q >= '0' && *q <= '9') {
            code = code * 10 + (*q - '0');
            q++;
        }
    }
    if (code < 100 || code > 599) {
        net_fatal("BAD RESPONSE");
        return 0;
    }
    s_status = code;
    if (code < 200 || code >= 300) {
        net_set_http_error(code);
        /* Cloudflare rate-limits direct requests with 429 and some WAP
         * gateways return 403.  Try the next transport before giving up. */
        if (code == 403 || code == 429 || code == 503) {
            net_attempt_failed(s_error_msg);
            return 0;
        }
        net_fatal(s_error_msg);
        return 0;
    }

    p = strstr(s_header, "\r\n");
    if (!p) {
        net_fatal("BAD RESPONSE");
        return 0;
    }
    p += 2;
    while (p && *p && strncmp(p, "\r\n", 2) != 0) {
        char *e = strstr(p, "\r\n");
        int len;
        if (!e)
            break;
        len = (int)(e - p);
        if (net_ci_prefix(p, "content-length:")) {
            int v = 0;
            char *q = p + 15;
            while (q < e && (*q == ' ' || *q == '\t'))
                q++;
            while (q < e && *q >= '0' && *q <= '9') {
                v = v * 10 + (*q - '0');
                q++;
            }
            if (v >= 0)
                s_expected = v;
        } else if (net_ci_prefix(p, "transfer-encoding:") &&
                   net_ci_contains(p, "chunked")) {
            s_chunked = 1;
            s_expected = -1;
        } else if (net_ci_prefix(p, "content-encoding:")) {
            const char *q = p + 17;

            while (q < e && (*q == ' ' || *q == '\t'))
                q++;
            if (!s_is_audio &&
                (net_ci_prefix(q, "gzip") || net_ci_prefix(q, "x-gzip"))) {
                s_gzip = 1;
            } else if (!net_ci_prefix(q, "identity")) {
                net_fatal("ENCODING");
                return 0;
            }
        }
        p = e + 2;
        (void)len;
    }
    return 1;
}

static int net_feed_body(const unsigned char *data, int n)
{
    int i;

    if (!s_chunked) {
        if (!net_body_write(data, n))
            return 0;
    } else {
        for (i = 0; i < n; i++) {
            unsigned char c = data[i];
            if (s_chunk_state == 0) {
                if (c == '\n') {
                    int v = 0;
                    int j = 0;
                    while (j < s_chunk_line_len &&
                           s_chunk_line[j] != ';' &&
                           s_chunk_line[j] != ' ' &&
                           s_chunk_line[j] != '\r') {
                        char ch = s_chunk_line[j++];
                        if (ch >= '0' && ch <= '9')
                            v = v * 16 + (ch - '0');
                        else if (ch >= 'a' && ch <= 'f')
                            v = v * 16 + (ch - 'a' + 10);
                        else if (ch >= 'A' && ch <= 'F')
                            v = v * 16 + (ch - 'A' + 10);
                        else {
                            v = -1;
                            break;
                        }
                    }
                    s_chunk_line_len = 0;
                    if (v < 0) {
                        net_fatal("BAD CHUNK");
                        return 0;
                    }
                    s_chunk_left = v;
                    if (v == 0) {
                        s_chunk_state = 3;
                        s_chunk_line_len = 0;
                    } else {
                        s_chunk_state = 1;
                    }
                } else if (c != '\r') {
                    if (s_chunk_line_len >= (int)sizeof(s_chunk_line) - 1) {
                        net_fatal("BAD CHUNK");
                        return 0;
                    }
                    s_chunk_line[s_chunk_line_len++] = (char)c;
                }
            } else if (s_chunk_state == 1) {
                s_chunk_buf[s_chunk_buf_len++] = c;
                s_chunk_left--;
                if (s_chunk_buf_len >= (int)sizeof(s_chunk_buf) ||
                    s_chunk_left == 0) {
                    if (!net_chunk_flush())
                        return 0;
                }
                if (s_chunk_left == 0)
                    s_chunk_state = 2;
            } else if (s_chunk_state == 2) {
                if (c == '\n')
                    s_chunk_state = 0;
            } else if (s_chunk_state == 3) {
                if (c == '\n') {
                    if (s_chunk_line_len == 0) {
                        net_finish(1);
                        return 0;
                    }
                    s_chunk_line_len = 0;
                } else if (c != '\r') {
                    s_chunk_line_len++;
                }
            }
        }
    }

    if (!s_active)
        return 0;
    if (!s_chunked && s_expected >= 0) {
        int got = s_is_audio ? s_total : s_body_len;
        if (got >= s_expected) {
            net_finish(1);
            return 0;
        }
    }
    return 1;
}

static int net_chunk_flush(void)
{
    if (s_chunk_buf_len > 0) {
        if (!net_body_write(s_chunk_buf, s_chunk_buf_len))
            return 0;
        s_chunk_buf_len = 0;
    }
    return 1;
}

static int net_body_write(const unsigned char *data, int n)
{
    if (n <= 0)
        return 1;

    if (s_is_audio) {
        VMUINT written = 0;
        if (s_total + n > NET_AUDIO_MAX) {
            net_fatal("AUDIO TOO LARGE");
            return 0;
        }
        /* vm_file_write returns the number of bytes written (>0) on
         * success and 0 on error.  Comparing the return value against 0
         * treated every successful write as a failure. */
        if (s_file < 0 ||
            vm_file_write(s_file, (void *)data, (VMUINT)n, &written) <= 0 ||
            (int)written != n) {
            net_fatal("WRITE FAILED");
            return 0;
        }
        s_total += n;
    } else {
        if (s_body_len + n > NET_JSON_MAX - 1) {
            net_fatal("RESPONSE TOO LARGE");
            return 0;
        }
        memcpy(s_body + s_body_len, data, (size_t)n);
        s_body_len += n;
        s_body[s_body_len] = 0;
    }
    return 1;
}

static void net_eof(void)
{
    s_eof = 1;
    if (s_chunked && s_chunk_state != 3) {
        net_attempt_failed("INCOMPLETE");
        return;
    }
    if (s_expected >= 0) {
        int got = s_is_audio ? s_total : s_body_len;
        if (got < s_expected) {
            net_attempt_failed("INCOMPLETE");
            return;
        }
    }
    if (s_is_audio ? (s_total <= 0) : (s_body_len <= 0)) {
        net_attempt_failed("NO DATA");
        return;
    }
    net_finish(1);
}

static void net_tcp_cb(VMINT handle, VMINT event)
{
    if (!s_active)
        return;

    if (event == VM_TCP_EVT_CONNECTED) {
        unsigned int now = (unsigned int)vm_get_tick_count();

        s_sock = handle;
        s_connect_tick = now;
        /* Start the TLS handshake budget now, not when the TCP connect
         * began, or a slow 2G DNS/connect eats most of NET_TLS_TIMEOUT. */
        s_last_tick = now;
#ifndef HOST_SIM
        if (s_is_https) {
            s_state = ST_SENDING;
            net_tls_step();
        } else
#endif
        {
            s_state = ST_SENDING;
            net_send();
        }
    } else if (event == VM_TCP_EVT_CAN_WRITE) {
        s_sock = handle;
#ifndef HOST_SIM
        if (s_is_https) {
            if (s_state == ST_CONNECTING)
                s_state = ST_SENDING;
            net_tls_step();
        } else
#endif
        {
            if (s_state == ST_CONNECTING) {
                s_sock = handle;
                s_state = ST_SENDING;
            }
            if (s_state == ST_SENDING)
                net_send();
        }
    } else if (event == VM_TCP_EVT_CAN_READ) {
        s_sock = handle;
#ifndef HOST_SIM
        if (s_is_https) {
            if (s_state == ST_CONNECTING)
                s_state = ST_SENDING;
            net_tls_step();
        } else
#endif
        {
            if (s_state == ST_SENDING)
                net_send();
            if (s_active && (s_state == ST_SENDING || s_state == ST_RECEIVING)) {
                s_state = ST_RECEIVING;
                net_read();
            }
        }
    } else if (event == VM_TCP_EVT_HOST_NOT_FOUND) {
        if (s_connect_by_name)
            net_resolve();
        else
            net_attempt_failed("CONNECT FAIL");
    } else if (event == VM_TCP_EVT_PIPE_BROKEN ||
               event == VM_TCP_EVT_PIPE_CLOSED) {
#ifndef HOST_SIM
        if (s_is_https) {
            /* The server closes the connection right after the last TLS
             * record.  Drain whatever BearSSL still holds before calling
             * EOF, or a chunked response is reported as INCOMPLETE even
             * though every byte already reached the phone. */
            if (s_sock >= 0 && s_state != ST_CONNECTING && !s_finish_pending)
                net_tls_step();
            if (s_active && !s_finish_pending) {
                if (s_state == ST_RECEIVING || s_header_done)
                    net_eof();
                else
                    net_attempt_failed("CONNECTION LOST");
            }
        } else
#endif
        {
            if (s_state == ST_RECEIVING || s_header_done)
                net_eof();
            else
                net_attempt_failed("CONNECTION LOST");
        }
    }

    if (s_active && s_finish_pending)
        net_handle_finish();
}

#ifdef HOST_SIM
static void net_ssl_cb(VMINT handle, VMINT event)
{
    if (!s_active)
        return;

    if (event == VM_SSL_EVT_CONNECTED) {
        s_sock = handle;
        s_state = ST_SENDING;
        s_connect_tick = (unsigned int)vm_get_tick_count();
        strcpy(s_https_status, "TLS OK");
        net_send();
    } else if (event == VM_SSL_EVT_CAN_WRITE) {
        if (s_state == ST_CONNECTING) {
            s_sock = handle;
            s_state = ST_SENDING;
        }
        if (s_state == ST_SENDING)
            net_send();
    } else if (event == VM_SSL_EVT_CAN_READ) {
        if (s_state == ST_CONNECTING) {
            s_sock = handle;
            s_state = ST_SENDING;
            net_send();
        } else if (s_state == ST_SENDING) {
            net_send();
        }
        if (s_active && (s_state == ST_SENDING || s_state == ST_RECEIVING)) {
            s_state = ST_RECEIVING;
            net_read();
        }
    } else if (event == VM_SSL_EVT_HOST_NOT_FOUND) {
        net_attempt_failed("CONNECT FAIL");
    } else if (event == VM_SSL_EVT_PIPE_BROKEN ||
               event == VM_SSL_EVT_PIPE_CLOSED) {
        if (s_state == ST_RECEIVING || s_header_done)
            net_eof();
        else
            net_attempt_failed("CONNECTION LOST");
    } else if (event == VM_SSL_EVT_HANDSHAKE_FAILED) {
        strcpy(s_https_status, "TLS FAIL");
        net_attempt_failed("TLS HANDSHAKE");
    } else if (event == VM_SSL_EVT_CERTIFICATE_VALIDATION_FAILED) {
        strcpy(s_https_status, "TLS FAIL");
        net_attempt_failed("TLS CERT");
    }

    if (s_active && s_finish_pending)
        net_handle_finish();
}
#endif

static int net_open_audio(void)
{
    static const char roots[] = { 'E', 'C' };
    int i;

    if (!s_audio_name[0])
        return 0;
    for (i = 0; i < (int)sizeof(roots); i++) {
        char ascii[48];
        VMINT16 wpath[64];

        sprintf(ascii, "%c:\\%s", roots[i], s_audio_name);
        if (to_ucs2(ascii, wpath, (int)sizeof(wpath)) != 0)
            continue;
        s_file = vm_file_open((VMWSTR)wpath, MODE_CREATE_ALWAYS_WRITE, 1);
        if (s_file >= 0) {
            strncpy(s_audio_path, ascii, sizeof(s_audio_path) - 1);
            s_audio_path[sizeof(s_audio_path) - 1] = 0;
            return 1;
        }
    }
    net_fatal("NO STORAGE");
    return 0;
}

static void net_delete_audio(void)
{
    VMINT16 wpath[64];

    if (s_file >= 0) {
        vm_file_close(s_file);
        s_file = -1;
    }
    if (!s_audio_path[0])
        return;
    if (to_ucs2(s_audio_path, wpath, (int)sizeof(wpath)) == 0)
        vm_file_delete((VMWSTR)wpath);
    s_audio_path[0] = 0;
}

static void net_close_socket(void)
{
    if (s_sock >= 0) {
#ifdef HOST_SIM
        if (s_is_https)
            vm_ssl_close(s_sock);
        else
            vm_tcp_close(s_sock);
#else
        /* BearSSL rides on a raw TCP socket, so HTTPS also closes with
         * vm_tcp_close(); vm_ssl_close() is only used by the host stub. */
        vm_tcp_close(s_sock);
#endif
        s_sock = -1;
    }
}

static void net_attempt_failed(const char *msg)
{
    if (!s_active)
        return;
    if (!s_async_tried) {
        /* The raw socket could not even resolve/connect.  Let the phone's
         * own HTTP stack try before giving up; this is the path used by
         * RDZDX's mre_http_get demo. */
        s_async_tried = 1;
        s_async_fallback_raw = 0;
        s_attempt_failed = 0;
        s_finish_pending = 0;
        net_close_socket();
        /* A failed raw download may have left a partial file.  Start the
         * HTTP-stack fallback from a clean file, not by appending to it. */
        if (s_is_audio)
            net_delete_audio();
        s_total = 0;
        net_async_start();
        return;
    }
    if (msg && msg[0]) {
        char detail[40];
        char combined[64];

        if (s_attempt_count > 1 && s_attempt_idx >= 0)
            sprintf(detail, "%d/%d %s", s_attempt_idx + 1,
                    s_attempt_count, msg);
        else
            strncpy(detail, msg, sizeof(detail) - 1);
        detail[sizeof(detail) - 1] = 0;

        if (s_async_stage[0]) {
            sprintf(combined, "%s %s", s_async_stage, detail);
            net_set_error(combined);
        } else {
            net_set_error(detail);
        }
    }
    s_attempt_failed = 1;
    s_finish_pending = 1;
    s_finish_ok = 0;
    net_close_socket();
    if (s_is_audio)
        net_delete_audio();
}

static void net_fatal(const char *msg)
{
    if (msg && msg[0])
        net_set_error(msg);
    s_attempt_failed = 0;
    s_finish_pending = 1;
    s_finish_ok = 0;
    net_close_socket();
}

static void net_async_start(void)
{
    if (!s_active || s_async_active)
        return;

    if (s_is_audio && s_file < 0 && !net_open_audio()) {
        s_async_active = 0;
        s_state = ST_IDLE;
        return;
    }

    s_async_active = 1;
    s_async_handle = -1;
    s_async_stage[0] = 0;
    s_async_got = 0;
    s_async_total = -1;
    s_state = ST_ASYNC;
    s_total = 0;
    s_last_tick = (unsigned int)vm_get_tick_count();
    s_start_tick = s_last_tick;
    net_async_submit(1);
}

static int net_async_submit(int first)
{
    asyn_http_req_t req;
    http_head_t heads[3];
    http_request_t *req_http;
    VMINT rc;
    VMINT handle = -1;
    int nhead = 0;

    if (!s_active || !s_async_active)
        return 0;

    req_http = (http_request_t *)vm_calloc(sizeof(http_request_t));
    if (!req_http)
        return 0;

    memset(req_http, 0, sizeof(*req_http));
    strncpy(req_http->url, s_url, sizeof(req_http->url) - 1);

    if (s_is_audio) {
        int end = 65535;
        if (!first) {
            end = s_async_got + 65535;
            if (s_async_total > 0 && end >= s_async_total)
                end = s_async_total - 1;
        }
        strncpy(heads[0].name, "Range",
                sizeof(heads[0].name) - 1);
        if (first)
            strncpy(heads[0].value, "bytes=0-65535",
                    sizeof(heads[0].value) - 1);
        else
            sprintf(heads[0].value, "bytes=%d-%d", s_async_got, end);
        nhead = 3;
        strncpy(heads[1].name, "User-Agent",
                sizeof(heads[1].name) - 1);
        strncpy(heads[1].value, "SpotifyMRE/1.0",
                sizeof(heads[1].value) - 1);
        strncpy(heads[2].name, "Accept",
                sizeof(heads[2].name) - 1);
        strncpy(heads[2].value, "*/*",
                sizeof(heads[2].value) - 1);
    } else {
        nhead = 2;
        strncpy(heads[0].name, "User-Agent",
                sizeof(heads[0].name) - 1);
        strncpy(heads[0].value, "SpotifyMRE/1.0",
                sizeof(heads[0].value) - 1);
        strncpy(heads[1].name, "Accept",
                sizeof(heads[1].name) - 1);
        strncpy(heads[1].value, "application/json",
                sizeof(heads[1].value) - 1);
    }

    req.req_method = GET;
    req.use_proxy = HTTP_USE_CMNET_PRIORITY;
    req.http_request = req_http;
    req_http->nhead = nhead;
    req_http->heads = heads;

    /* Each 64 KB range request gets its own timeout.  Do not let a long
     * multi-chunk download trip the 45-second limit halfway through. */
    s_start_tick = (unsigned int)vm_get_tick_count();
    s_last_tick = s_start_tick;

    rc = vm_asyn_http_req(&req, net_async_cb, net_async_notify);
    if (rc == ASYN_HTTP_REQ_ACCEPT_SUCCESS)
        rc = vm_get_asyn_http_req_handle(&req, &handle);
    vm_free(req_http);
    if (rc != ASYN_HTTP_REQ_ACCEPT_SUCCESS) {
        s_async_active = 0;
        s_state = ST_IDLE;
        sprintf(s_async_stage, "AR%d", (int)rc);
        net_async_fail("HTTP REQ FAIL");
        return 0;
    }
    s_async_handle = handle;
    return 1;
}

static int net_async_range_total(http_session_t *session)
{
    char value[100];
    char *p;
    int total = 0;

    if (!session || get_http_head(session, "Content-Range", value) != 0)
        return -1;
    p = strchr(value, '/');
    if (!p)
        return -1;
    p++;
    while (*p >= '0' && *p <= '9') {
        total = total * 10 + (*p - '0');
        p++;
    }
    return total > 0 ? total : -1;
}

static void net_async_cb(VMINT bResponse, void *pSession)
{
    http_session_t *session = (http_session_t *)pSession;
    int n;

    if (!s_active || !s_async_active)
        return;
    s_async_handle = -1;

    if (bResponse != 0 || !session) {
        strcpy(s_async_stage, "ACB");
        net_async_fail("HTTP FAIL");
        return;
    }
    if (session->res_code < 200 || session->res_code >= 300) {
        sprintf(s_async_stage, "AH%d", (int)session->res_code);
        s_async_fallback_raw = 0;
        net_set_http_error(session->res_code);
        net_async_fail(s_error_msg);
        return;
    }

    n = session->nresbody;
    if (n <= 0 || !session->resbody) {
        strcpy(s_async_stage, "AND");
        net_async_fail("NO DATA");
        return;
    }

    if (s_is_audio) {
        VMUINT written = 0;
        int total;

        if (session->res_code == 200 && s_async_got > 0) {
            /* The server stopped honouring Range.  Reject the full-body
             * response instead of appending it to the partial file. */
            strcpy(s_async_stage, "ARG");
            net_async_fail("RANGE FAIL");
            return;
        }

        if (s_file < 0 || n > NET_AUDIO_MAX ||
            s_async_got + n > NET_AUDIO_MAX ||
            vm_file_write(s_file, session->resbody, (VMUINT)n, &written) <= 0 ||
            (int)written != n) {
            strcpy(s_async_stage, "AWR");
            s_async_fallback_raw = 0;
            net_async_fail("WRITE FAILED");
            return;
        }
        s_async_got += n;
        s_total = s_async_got;

        if (session->res_code == 206) {
            total = net_async_range_total(session);
            if (total < 0) {
                strcpy(s_async_stage, "ARG");
                net_async_fail("RANGE FAIL");
                return;
            }
            s_async_total = total;
            if (s_async_got < s_async_total) {
                if (!net_async_submit(0))
                    return;
                return;
            }
        }

        s_async_active = 0;
        net_finish(1);
        return;
    }

    if (n > NET_JSON_MAX - 1) {
        strcpy(s_async_stage, "ABIG");
        s_async_fallback_raw = 0;
        net_async_fail("RESPONSE TOO LARGE");
        return;
    }
    memcpy(s_body, session->resbody, (size_t)n);
    s_body_len = n;
    s_body[n] = 0;
    s_async_active = 0;
    net_finish(1);
}

static void net_async_notify(VMINT state, VMINT param, void *session)
{
    (void)state;
    (void)param;
    (void)session;
}

static void net_async_fail(const char *msg)
{
    if (!s_active)
        return;
    if (msg && msg[0])
        net_set_error(msg);
    if (s_async_handle >= 0) {
        vm_cancel_asyn_http_req(s_async_handle);
        s_async_handle = -1;
    }
    s_async_active = 0;
    s_attempt_failed = 0;
    s_finish_pending = 0;
    net_close_socket();

    if (s_async_fallback_raw) {
        /* Let the raw socket path have one turn if the stock HTTP stack
         * cannot complete the request.  This keeps both proven transports
         * available on different carrier APNs. */
        s_async_fallback_raw = 0;
        s_error = 0;
        s_error_msg[0] = 0;
        if (s_is_audio)
            net_delete_audio();
        s_total = 0;
        if (!net_start_attempt(0)) {
            if (!s_finish_pending)
                net_fatal(s_error_msg[0] ? s_error_msg : "REQUEST FAILED");
            net_handle_finish();
        }
        return;
    }

    s_finish_pending = 1;
    s_finish_ok = 0;
}

static void net_finish(int ok)
{
    api_json_cb jcb = s_json_cb;
    api_audio_cb acb = s_audio_cb;
    int audio = s_is_audio;
    int total = s_total;

    if (!s_active)
        return;
    s_active = 0;
    s_finish_pending = 0;
    s_finish_ok = 0;

    if (s_timer > 0) {
        vm_delete_timer_ex(s_timer);
        s_timer = -1;
    }
    if (s_async_active && s_async_handle >= 0)
        vm_cancel_asyn_http_req(s_async_handle);
    s_async_active = 0;
    s_async_handle = -1;
    net_close_socket();

    s_json_cb = 0;
    s_audio_cb = 0;

    if (audio) {
        if (s_file >= 0) {
            if (ok) {
                vm_file_commit(s_file);
            }
            vm_file_close(s_file);
            s_file = -1;
        }
        if (!ok) {
            net_delete_audio();
        }
        if (ok && total > 0) {
            if (acb)
                acb(1, s_audio_path, total);
        } else {
            if (!s_error)
                net_set_error("DOWNLOAD FAILED");
            if (acb)
                acb(0, 0, 0);
        }
        return;
    }

    s_body[s_body_len] = 0;
    if (ok && s_body_len > 0 && s_gzip && !audio) {
        int decoded_len = 0;
        int looks_gzip = s_body_len >= 2 &&
                         (unsigned char)s_body[0] == 0x1f &&
                         (unsigned char)s_body[1] == 0x8b;

        if (!looks_gzip) {
            /* Some WAP proxies decode the payload but leave the
             * Content-Encoding header in place. */
            if (jcb)
                jcb(1, s_body);
            return;
        }
        if (!gzip_inflate((const unsigned char *)s_body, s_body_len,
                          (unsigned char *)s_decoded,
                          NET_JSON_MAX - 1, &decoded_len) ||
            decoded_len <= 0) {
            net_set_error("GZIP FAIL");
            if (jcb)
                jcb(0, 0);
            return;
        }
        s_decoded[decoded_len] = 0;
        if (jcb)
            jcb(1, s_decoded);
        return;
    }
    if (ok && s_body_len > 0) {
        if (jcb)
            jcb(1, s_body);
    } else {
        if (!s_error)
            net_set_error("NO DATA");
        if (jcb)
            jcb(0, 0);
    }
}

static void net_handle_finish(void)
{
    if (!s_finish_pending)
        return;
    if (!s_finish_ok && s_attempt_failed &&
        s_attempt_idx + 1 < s_attempt_count) {
        s_finish_pending = 0;
        s_attempt_idx++;
        if (!net_start_attempt(s_attempt_idx))
            net_finish(0);
        return;
    }
    net_finish(s_finish_ok);
}

static void net_poll(void)
{
    unsigned int now;
    unsigned int limit;

    if (!s_active)
        return;
    if (s_finish_pending) {
        net_handle_finish();
        return;
    }

    now = (unsigned int)vm_get_tick_count();
    limit = s_is_audio ? NET_AUDIO_IDLE : NET_JSON_IDLE;

    if (s_state == ST_ASYNC) {
        unsigned int async_limit = s_is_audio ? NET_ASYNC_AUDIO_TIMEOUT :
                                                NET_ASYNC_JSON_TIMEOUT;
        if ((now - s_start_tick) >= async_limit) {
            strcpy(s_async_stage, "ATO");
            net_async_fail("TIMEOUT");
        }
        return;
    }
    if (s_state == ST_RESOLVING || s_state == ST_CONNECTING) {
        if ((now - s_connect_tick) >= (unsigned int)s_connect_timeout) {
            if (s_is_https)
                strcpy(s_https_status, "TLS FAIL");
            net_attempt_failed(s_state == ST_RESOLVING ?
                               "DNS TIMEOUT" : "CONNECT TIMEOUT");
        }
        return;
    }
    if (s_state == ST_SENDING) {
#ifndef HOST_SIM
        if (s_is_https) {
            if (!s_tls_ready) {
                if ((now - s_last_tick) >= NET_TLS_TIMEOUT) {
                    strcpy(s_https_status, "TLS FAIL");
                    net_attempt_failed("TLS TIMEOUT");
                    return;
                }
            } else if ((now - s_last_tick) >= NET_SEND_TIMEOUT) {
                net_attempt_failed("SEND TIMEOUT");
                return;
            }
            net_tls_step();
        } else
#endif
        {
            if ((now - s_last_tick) >= NET_SEND_TIMEOUT) {
                net_attempt_failed("SEND TIMEOUT");
                return;
            }
            net_send();
        }
    } else if (s_state == ST_RECEIVING) {
        if ((now - s_last_tick) >= limit) {
            net_attempt_failed("TIMEOUT");
            return;
        }
        if ((now - s_start_tick) >=
            (unsigned int)(s_is_audio ? NET_AUDIO_TIMEOUT : NET_JSON_TIMEOUT)) {
            net_attempt_failed("TIMEOUT");
            return;
        }
#ifndef HOST_SIM
        if (s_is_https)
            net_tls_step();
        else
#endif
            net_read();
        if (!s_active)
            return;
        if (!s_is_audio && s_header_done && s_body_len > 0 &&
            s_expected < 0 && !s_chunked) {
            s_stable++;
            if (s_stable >= 8) {
                net_finish(1);
                return;
            }
        } else {
            s_stable = 0;
        }
    }

    if (s_finish_pending)
        net_handle_finish();
}

static void net_timer_cb(VMINT tid)
{
    (void)tid;
    net_poll();
}

static int net_start_timer(void)
{
    if (s_timer > 0)
        return 1;
    s_timer = vm_create_timer_ex(NET_TICK_MS, net_timer_cb);
    return s_timer > 0;
}

static void net_stop_timer(void)
{
    if (s_timer > 0) {
        vm_delete_timer_ex(s_timer);
        s_timer = -1;
    }
}

void api_cancel(void)
{
    if (!s_active && s_sock < 0 && s_timer < 0 && s_file < 0)
        return;

    s_active = 0;
    s_state = ST_IDLE;
    s_finish_pending = 0;
    s_finish_ok = 0;
    if (s_async_active && s_async_handle >= 0)
        vm_cancel_asyn_http_req(s_async_handle);
    s_async_active = 0;
    s_async_handle = -1;
    s_async_fallback_raw = 0;
    net_stop_timer();
    net_close_socket();
    if (s_file >= 0) {
        vm_file_close(s_file);
        s_file = -1;
    }
    if (s_audio_path[0])
        net_delete_audio();
    s_json_cb = 0;
    s_audio_cb = 0;
}

void api_cleanup(void)
{
    api_cancel();
}

int api_get(const char *path, api_json_cb cb)
{
    return api_get_ex(path, cb, 1);
}

int api_get_ex(const char *path, api_json_cb cb, int gzip)
{
    if (!path || !cb)
        return 0;
    if (s_active)
        api_cancel();

    s_is_audio = 0;
    s_json_cb = cb;
    s_audio_cb = 0;
    s_request_gzip = gzip ? 1 : 0;
    s_error = 0;
    s_error_msg[0] = 0;
    s_active = 1;
    s_state = ST_IDLE;
    s_sock = -1;
    s_attempt_count = 0;
    s_attempt_idx = 0;
    s_attempt_failed = 0;
    s_finish_pending = 0;
    s_finish_ok = 0;
    s_async_tried = 0;
    s_async_active = 0;
    s_async_handle = -1;
    s_async_fallback_raw = 0;
    s_async_stage[0] = 0;

    if (!net_parse_url(path)) {
        s_active = 0;
        cb(0, 0);
        return 0;
    }
    if (!net_start_timer()) {
        s_active = 0;
        net_set_error("NO TIMER");
        cb(0, 0);
        return 0;
    }

    net_prepare_attempts();

    /* Copy gpt.vxp's working network layer: raw TCP, CMNET, no async
     * HTTP stack and no WAP proxy.  HTTPS uses the same state machine with
     * vm_ssl_read()/vm_ssl_write() in place of the TCP calls. */
    s_async_tried = 1;
    s_async_fallback_raw = 0;
    if (!net_start_attempt(0)) {
        if (!s_finish_pending)
            net_fatal(s_error_msg[0] ? s_error_msg : "REQUEST FAILED");
        net_handle_finish();
    } else if (s_finish_pending) {
        net_handle_finish();
    }
    return s_active ? 1 : 0;
}

static int api_download_common(const char *path, api_audio_cb cb)
{
    if (!path || !cb || !s_audio_name[0])
        return 0;
    if (s_active)
        api_cancel();

    s_is_audio = 1;
    s_json_cb = 0;
    s_audio_cb = cb;
    s_error = 0;
    s_error_msg[0] = 0;
    s_active = 1;
    s_state = ST_IDLE;
    s_sock = -1;
    s_attempt_count = 0;
    s_attempt_idx = 0;
    s_attempt_failed = 0;
    s_finish_pending = 0;
    s_finish_ok = 0;
    s_async_tried = 0;
    s_async_active = 0;
    s_async_handle = -1;
    s_async_fallback_raw = 0;
    s_async_stage[0] = 0;

    if (!net_parse_url(path)) {
        s_active = 0;
        cb(0, 0, 0);
        return 0;
    }
    if (s_is_https) {
        s_active = 0;
        net_set_error("HTTPS AUDIO UNSUPPORTED");
        cb(0, 0, 0);
        return 0;
    }
    if (!net_start_timer()) {
        s_active = 0;
        net_set_error("NO TIMER");
        cb(0, 0, 0);
        return 0;
    }
    net_prepare_attempts();

    /* Same gpt.vxp path for audio: raw TCP / CMNET / no proxy. */
    s_async_tried = 1;
    s_async_fallback_raw = 0;
    if (!net_start_attempt(0)) {
        if (!s_finish_pending)
            net_fatal(s_error_msg[0] ? s_error_msg : "REQUEST FAILED");
        net_handle_finish();
    } else if (s_finish_pending) {
        net_handle_finish();
    }
    return s_active ? 1 : 0;
}

int api_download(const char *path, const char *ext, api_audio_cb cb)
{
    if (!ext || strlen(ext) != 3)
        return 0;
    strcpy(s_audio_name, "SPOTTMP.");
    strncat(s_audio_name, ext, sizeof(s_audio_name) - 9);
    return api_download_common(path, cb);
}

/* Save a download under a caller-chosen 8.3 name such as SPOTDL01.3gp.
 * The file is created on E: and falls back to C:.  The callback receives
 * the actual path. */
int api_download_to(const char *url, const char *name, api_audio_cb cb)
{
    int n;

    if (!name || !name[0])
        return 0;
    n = (int)strlen(name);
    if (n >= (int)sizeof(s_audio_name) || strchr(name, '\\') ||
        strchr(name, '/') || strchr(name, ':'))
        return 0;
    strncpy(s_audio_name, name, sizeof(s_audio_name) - 1);
    s_audio_name[sizeof(s_audio_name) - 1] = 0;
    return api_download_common(url, cb);
}


/* URL encoding for PocketBot API */
static int url_encode_mode(const char *src, char *dst, int max, int space_plus)
{
    static const char hex[] = "0123456789ABCDEF";
    int n = 0;

    while (*src && n < max - 4) {
        unsigned char c = (unsigned char)*src++;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.') {
            dst[n++] = (char)c;
        } else if (c == ' ' && space_plus) {
            dst[n++] = '+';
        } else if (c == ' ') {
            dst[n++] = '%';
            dst[n++] = '2';
            dst[n++] = '0';
        } else {
            dst[n++] = '%';
            dst[n++] = hex[c >> 4];
            dst[n++] = hex[c & 15];
        }
    }
    dst[n] = 0;
    return n;
}

static int url_encode(const char *src, char *dst, int max)
{
    return url_encode_mode(src, dst, max, 1);
}



/* PocketBot API - z87.ai recommendations */
int api_get_recommendations(const char *seed_track, const char *seed_artist, int limit, api_json_cb cb)
{
    char url[256];
    int n;

    if (!seed_track && !seed_artist)
        return 0;
    if (limit <= 0) limit = 5;
    if (limit > 10) limit = 10;

    n = snprintf(url, sizeof(url), "https://z87.ai/api/music/suggest?limit=%d&mode=similar&pool=popular", limit);
    if (seed_artist) {
        char enc[128];
        url_encode(seed_artist, enc, sizeof(enc));
        strncat(url, "&artists=", sizeof(url) - n - 1);
        strncat(url, enc, sizeof(url) - n - strlen(enc) - 1);
    }
    if (seed_track) {
        char enc[128];
        url_encode(seed_track, enc, sizeof(enc));
        strncat(url, "&songs=", sizeof(url) - n - 1);
        strncat(url, enc, sizeof(url) - n - strlen(enc) - 1);
    }
    strncat(url, "&mode=similar&pool=popular", sizeof(url) - n - 1);

    return api_get_ex(url, cb, 1);
}

int api_get_next_song(const char *seed_track_id, const char *seed_artist, api_json_cb cb)
{
    return api_get_recommendations(seed_track_id, seed_artist, 5, cb);
}

/* Decode standard or URL-safe base64 into out.  Returns the byte count, or
 * 0 on overflow/invalid length.  Newlines and other whitespace are skipped. */
static int des_b64_decode(const char *s, unsigned char *out, int out_max)
{
    unsigned int bits = 0;
    unsigned int acc = 0;
    int n = 0;

    while (s && *s) {
        unsigned char c = (unsigned char)*s++;
        unsigned int v;

        if (c >= 'A' && c <= 'Z') v = (unsigned int)(c - 'A');
        else if (c >= 'a' && c <= 'z') v = (unsigned int)(c - 'a' + 26);
        else if (c >= '0' && c <= '9') v = (unsigned int)(c - '0' + 52);
        else if (c == '+' || c == '-') v = 62;
        else if (c == '/' || c == '_') v = 63;
        else if (c == '=') break;
        else continue;
        acc = (acc << 6) | v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (n >= out_max)
                return 0;
            out[n++] = (unsigned char)((acc >> bits) & 0xFF);
        }
    }
    return n;
}

/* Standard DES tables used by a small self-contained DES-ECB decryptor.
 * The classic JioSaavn API encrypts encrypted_media_url with DES-ECB and key
 * "38346591".  Doing the cipher here avoids depending on the firmware's
 * optional vm_des module: on phones where vm_des_decrypt() is missing or
 * fails, every live official search row lost its only media URL and the
 * whole page was dropped as "0 covers rejected". */
static const unsigned char des_ip[64] = {
    58, 50, 42, 34, 26, 18, 10, 2, 60, 52, 44, 36, 28, 20, 12, 4,
    62, 54, 46, 38, 30, 22, 14, 6, 64, 56, 48, 40, 32, 24, 16, 8,
    57, 49, 41, 33, 25, 17, 9, 1, 59, 51, 43, 35, 27, 19, 11, 3,
    61, 53, 45, 37, 29, 21, 13, 5, 63, 55, 47, 39, 31, 23, 15, 7
};
static const unsigned char des_fp[64] = {
    40, 8, 48, 16, 56, 24, 64, 32, 39, 7, 47, 15, 55, 23, 63, 31,
    38, 6, 46, 14, 54, 22, 62, 30, 37, 5, 45, 13, 53, 21, 61, 29,
    36, 4, 44, 12, 52, 20, 60, 28, 35, 3, 43, 11, 51, 19, 59, 27,
    34, 2, 42, 10, 50, 18, 58, 26, 33, 1, 41, 9, 49, 17, 57, 25
};
static const unsigned char des_e[48] = {
    32, 1, 2, 3, 4, 5, 4, 5, 6, 7, 8, 9,
    8, 9, 10, 11, 12, 13, 12, 13, 14, 15, 16, 17,
    16, 17, 18, 19, 20, 21, 20, 21, 22, 23, 24, 25,
    24, 25, 26, 27, 28, 29, 28, 29, 30, 31, 32, 1
};
static const unsigned char des_p[32] = {
    16, 7, 20, 21, 29, 12, 28, 17, 1, 15, 23, 26, 5, 18, 31, 10,
    2, 8, 24, 14, 32, 27, 3, 9, 19, 13, 30, 6, 22, 11, 4, 25
};
static const unsigned char des_pc1[56] = {
    57, 49, 41, 33, 25, 17, 9, 1, 58, 50, 42, 34, 26, 18,
    10, 2, 59, 51, 43, 35, 27, 19, 11, 3, 60, 52, 44, 36,
    63, 55, 47, 39, 31, 23, 15, 7, 62, 54, 46, 38, 30, 22,
    14, 6, 61, 53, 45, 37, 29, 21, 13, 5, 28, 20, 12, 4
};
static const unsigned char des_pc2[48] = {
    14, 17, 11, 24, 1, 5, 3, 28, 15, 6, 21, 10,
    23, 19, 12, 4, 26, 8, 16, 7, 27, 20, 13, 2,
    41, 52, 31, 37, 47, 55, 30, 40, 51, 45, 33, 48,
    44, 49, 39, 56, 34, 53, 46, 42, 50, 36, 29, 32
};
static const unsigned char des_shifts[16] = {
    1, 1, 2, 2, 2, 2, 2, 2, 1, 2, 2, 2, 2, 2, 2, 1
};
static const unsigned char des_sbox[8][64] = {
    { 14, 4, 13, 1, 2, 15, 11, 8, 3, 10, 6, 12, 5, 9, 0, 7,
      0, 15, 7, 4, 14, 2, 13, 1, 10, 6, 12, 11, 9, 5, 3, 8,
      4, 1, 14, 8, 13, 6, 2, 11, 15, 12, 9, 7, 3, 10, 5, 0,
      15, 12, 8, 2, 4, 9, 1, 7, 5, 11, 3, 14, 10, 0, 6, 13 },
    { 15, 1, 8, 14, 6, 11, 3, 4, 9, 7, 2, 13, 12, 0, 5, 10,
      3, 13, 4, 7, 15, 2, 8, 14, 12, 0, 1, 10, 6, 9, 11, 5,
      0, 14, 7, 11, 10, 4, 13, 1, 5, 8, 12, 6, 9, 3, 2, 15,
      13, 8, 10, 1, 3, 15, 4, 2, 11, 6, 7, 12, 0, 5, 14, 9 },
    { 10, 0, 9, 14, 6, 3, 15, 5, 1, 13, 12, 7, 11, 4, 2, 8,
      13, 7, 0, 9, 3, 4, 6, 10, 2, 8, 5, 14, 12, 11, 15, 1,
      13, 6, 4, 9, 8, 15, 3, 0, 11, 1, 2, 12, 5, 10, 14, 7,
      1, 10, 13, 0, 6, 9, 8, 7, 4, 15, 14, 3, 11, 5, 2, 12 },
    { 7, 13, 14, 3, 0, 6, 9, 10, 1, 2, 8, 5, 11, 12, 4, 15,
      13, 8, 11, 5, 6, 15, 0, 3, 4, 7, 2, 12, 1, 10, 14, 9,
      10, 6, 9, 0, 12, 11, 7, 13, 15, 1, 3, 14, 5, 2, 8, 4,
      3, 15, 0, 6, 10, 1, 13, 8, 9, 4, 5, 11, 12, 7, 2, 14 },
    { 2, 12, 4, 1, 7, 10, 11, 6, 8, 5, 3, 15, 13, 0, 14, 9,
      14, 11, 2, 12, 4, 7, 13, 1, 5, 0, 15, 10, 3, 9, 8, 6,
      4, 2, 1, 11, 10, 13, 7, 8, 15, 9, 12, 5, 6, 3, 0, 14,
      11, 8, 12, 7, 1, 14, 2, 13, 6, 15, 0, 9, 10, 4, 5, 3 },
    { 12, 1, 10, 15, 9, 2, 6, 8, 0, 13, 3, 4, 14, 7, 5, 11,
      10, 15, 4, 2, 7, 12, 9, 5, 6, 1, 13, 14, 0, 11, 3, 8,
      9, 14, 15, 5, 2, 8, 12, 3, 7, 0, 4, 10, 1, 13, 11, 6,
      4, 3, 2, 12, 9, 5, 15, 10, 11, 14, 1, 7, 6, 0, 8, 13 },
    { 4, 11, 2, 14, 15, 0, 8, 13, 3, 12, 9, 7, 5, 10, 6, 1,
      13, 0, 11, 7, 4, 9, 1, 10, 14, 3, 5, 12, 2, 15, 8, 6,
      1, 4, 11, 13, 12, 3, 7, 14, 10, 15, 6, 8, 0, 5, 9, 2,
      6, 11, 13, 8, 1, 4, 10, 7, 9, 5, 0, 15, 14, 2, 3, 12 },
    { 13, 2, 8, 4, 6, 15, 11, 1, 10, 9, 3, 14, 5, 0, 12, 7,
      1, 15, 13, 8, 10, 3, 7, 4, 12, 5, 6, 11, 0, 14, 9, 2,
      7, 11, 4, 1, 9, 12, 14, 2, 0, 6, 10, 13, 15, 3, 5, 8,
      2, 1, 14, 7, 4, 10, 8, 13, 15, 12, 9, 0, 3, 5, 6, 11 }
};

static unsigned long long des_perm(unsigned long long in, int inbits,
                                   const unsigned char *tbl, int n)
{
    unsigned long long out = 0;
    int i;

    for (i = 0; i < n; i++)
        out = (out << 1) | ((in >> (inbits - tbl[i])) & 1ULL);
    return out;
}

static void des_make_subkeys(const unsigned char key[8],
                             unsigned long long sk[16])
{
    unsigned long long k = 0, pc1, cd;
    unsigned int c, d;
    int i, sh;

    for (i = 0; i < 8; i++)
        k = (k << 8) | key[i];
    pc1 = des_perm(k, 64, des_pc1, 56);
    c = (unsigned int)((pc1 >> 28) & 0x0FFFFFFFULL);
    d = (unsigned int)(pc1 & 0x0FFFFFFFULL);
    for (i = 0; i < 16; i++) {
        sh = des_shifts[i];
        c = ((c << sh) | (c >> (28 - sh))) & 0x0FFFFFFF;
        d = ((d << sh) | (d >> (28 - sh))) & 0x0FFFFFFF;
        cd = ((unsigned long long)c << 28) | d;
        sk[i] = des_perm(cd, 56, des_pc2, 48);
    }
}

static void des_decrypt_block(const unsigned char in[8],
                              const unsigned long long sk[16],
                              unsigned char out[8])
{
    unsigned long long b = 0, pre, y, x, er;
    unsigned int l, r, f, s, g;
    int i, j;

    for (i = 0; i < 8; i++)
        b = (b << 8) | in[i];
    b = des_perm(b, 64, des_ip, 64);
    l = (unsigned int)(b >> 32);
    r = (unsigned int)(b & 0xFFFFFFFFULL);
    for (i = 15; i >= 0; i--) {
        er = des_perm(r, 32, des_e, 48);
        x = er ^ sk[i];
        s = 0;
        for (j = 0; j < 8; j++) {
            g = (unsigned int)((x >> (42 - 6 * j)) & 0x3FULL);
            s = (s << 4) |
                des_sbox[j][(((g & 0x20) >> 4) | (g & 1)) * 16 +
                             ((g >> 1) & 0x0F)];
        }
        f = (unsigned int)des_perm((unsigned long long)s, 32, des_p, 32);
        s = l ^ f;
        l = r;
        r = s;
    }
    pre = ((unsigned long long)r << 32) | l;
    y = des_perm(pre, 64, des_fp, 64);
    for (i = 0; i < 8; i++)
        out[i] = (unsigned char)(y >> (56 - 8 * i));
}

/* Decrypt a classic JioSaavn encrypted_media_url:
 *   base64 -> DES-ECB with key "38346591" -> PKCS#5 unpad -> ASCII URL.
 * The caller converts the resulting https:// CDN URL to http://. */
int api_decrypt_media_url(const char *enc_url, char *out, int out_size)
{
    static const unsigned char des_key[8] = {
        51, 56, 51, 52, 54, 53, 57, 49
    };
    unsigned char raw[256], block[8];
    unsigned long long sk[16];
    int raw_len, len, pad, i;

    if (!enc_url || !out || out_size < 1)
        return 0;
    out[0] = 0;
    raw_len = des_b64_decode(enc_url, raw, (int)sizeof(raw));
    if (raw_len < 8 || (raw_len % 8) != 0)
        return 0;
    des_make_subkeys(des_key, sk);
    for (i = 0; i < raw_len; i += 8) {
        des_decrypt_block(raw + i, sk, block);
        memcpy(raw + i, block, 8);
    }
    len = raw_len;
    /* PKCS#5 padding: 1..8 bytes, each equal to the pad length. */
    if (len > 0) {
        pad = raw[len - 1];
        if (pad >= 1 && pad <= 8 && pad <= len) {
            int okpad = 1;
            for (i = 0; i < pad; i++) {
                if (raw[len - 1 - i] != pad) {
                    okpad = 0;
                    break;
                }
            }
            if (okpad)
                len -= pad;
        }
    }
    if (len <= 0)
        return 0;
    if (len > out_size - 1)
        len = out_size - 1;
    memcpy(out, raw, (size_t)len);
    out[len] = 0;
    return 1;
}

