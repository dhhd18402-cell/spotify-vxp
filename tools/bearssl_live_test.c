/* Host-only check that the embedded BearSSL client + Spotify's trust
 * anchors can complete TLS 1.2 with jiosaavn.com and fetch the official
 * "shape of you" search response. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netdb.h>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#define inline
#include "bearssl.h"
#include "certificates.h"
#undef inline
#pragma GCC diagnostic pop

void br_mre_get_entropy(unsigned char *out, size_t len)
{
    FILE *f = fopen("/dev/urandom", "rb");
    if (f) {
        if (fread(out, 1, len, f) == len) {
            fclose(f);
            return;
        }
        fclose(f);
    }
    for (size_t i = 0; i < len; i++)
        out[i] = (unsigned char)(rand() & 255);
}

static unsigned long days_since_0(int y, int m, int d)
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

int main(int argc, char **argv)
{
    const char *host = argc > 1 ? argv[1] : "jiosaavn.com";
    const char *req =
        "GET /api.php?__call=search.getResults&q=shape%20of%20you"
        "&_format=json&_marker=0&limit=2 HTTP/1.1\r\n"
        "Host: www.jiosaavn.com\r\n"
        "User-Agent: SpotifyMRE/1.0\r\n"
        "Accept: application/json\r\n"
        "Connection: close\r\n\r\n";
    struct addrinfo hints, *res = NULL;
    int fd;
    static br_ssl_client_context tls;
    static br_x509_minimal_context x509;
    static unsigned char iobuf[BR_SSL_BUFSIZE_MONO];
    static char resp[131072];
    size_t reqlen = strlen(req), reqsent = 0, resplen = 0;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, "443", &hints, &res) != 0) {
        perror("getaddrinfo");
        return 1;
    }
    fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd < 0 || connect(fd, res->ai_addr, res->ai_addrlen) != 0) {
        perror("connect");
        return 1;
    }
    freeaddrinfo(res);
    {
        struct timeval tv = { 20, 0 };
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    }

    br_ssl_client_init_full(&tls, &x509, TAs, TAs_NUM);
    br_ssl_engine_set_buffer(&tls.eng, iobuf, sizeof(iobuf), 0);
    br_x509_minimal_set_time(&x509, days_since_0(2026, 12, 18), 12 * 3600);
    if (!br_ssl_client_reset(&tls, host, 0)) {
        fprintf(stderr, "reset failed: err=%d\n",
                br_ssl_engine_last_error(&tls.eng));
        return 2;
    }

    for (;;) {
        unsigned st = br_ssl_engine_current_state(&tls.eng);
        if (st & BR_SSL_CLOSED)
            break;
        if (st & BR_SSL_SENDREC) {
            size_t len = 0;
            unsigned char *b = br_ssl_engine_sendrec_buf(&tls.eng, &len);
            ssize_t n = send(fd, b, len, 0);
            if (n <= 0) {
                perror("send");
                break;
            }
            br_ssl_engine_sendrec_ack(&tls.eng, (size_t)n);
            continue;
        }
        if (st & BR_SSL_SENDAPP) {
            if (reqsent < reqlen) {
                size_t len = 0;
                unsigned char *b = br_ssl_engine_sendapp_buf(&tls.eng, &len);
                size_t n = reqlen - reqsent < len ? reqlen - reqsent : len;
                memcpy(b, req + reqsent, n);
                br_ssl_engine_sendapp_ack(&tls.eng, n);
                reqsent += n;
                if (reqsent >= reqlen)
                    br_ssl_engine_flush(&tls.eng, 1);
                continue;
            }
        }
        if (st & BR_SSL_RECVAPP) {
            size_t len = 0;
            unsigned char *b = br_ssl_engine_recvapp_buf(&tls.eng, &len);
            size_t n = len;
            if (n > sizeof(resp) - 1 - resplen)
                n = sizeof(resp) - 1 - resplen;
            memcpy(resp + resplen, b, n);
            br_ssl_engine_recvapp_ack(&tls.eng, n);
            resplen += n;
            continue;
        }
        if (st & BR_SSL_RECVREC) {
            size_t len = 0;
            unsigned char *b = br_ssl_engine_recvrec_buf(&tls.eng, &len);
            ssize_t n = recv(fd, b, len, 0);
            if (n > 0) {
                br_ssl_engine_recvrec_ack(&tls.eng, (size_t)n);
                continue;
            }
            break;
        }
        break;
    }
    close(fd);
    resp[resplen] = 0;
    printf("bytes=%zu tls_error=%d\n", resplen,
           br_ssl_engine_last_error(&tls.eng));
    printf("%.160s\n", resp);
    printf("has_200=%s has_ed_sheeran=%s has_results_json=%s has_encrypted_url=%s\n",
           strstr(resp, "HTTP/1.1 200") ? "YES" : "NO",
           strstr(resp, "Ed Sheeran") ? "YES" : "NO",
           strstr(resp, "\"results\"") ? "YES" : "NO",
           strstr(resp, "encrypted_media_url") ? "YES" : "NO");
    return strstr(resp, "HTTP/1.1 200") && strstr(resp, "Ed Sheeran") ? 0 : 3;
}
