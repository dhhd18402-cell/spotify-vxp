/* Persistent settings: E:\SPOTIFY.CFG, falling back to C:\. */
#include <string.h>

#include "vmsys.h"
#include "vmio.h"
#include "vmchset.h"

#include "app.h"

Config g_cfg;

static int to_ucs2(const char *ascii, VMINT16 *out, int bytes)
{
    return vm_ascii_to_ucs2((VMWSTR)out, bytes, (VMSTR)ascii);
}

static const char *cfg_paths[] = { "E:\\SPOTIFY.CFG", "C:\\SPOTIFY.CFG" };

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

static void trim_in_place(char *s)
{
    int i = 0;
    int n;

    while (s[i] == ' ' || s[i] == '\t')
        i++;
    if (i > 0)
        memmove(s, s + i, strlen(s + i) + 1);
    n = (int)strlen(s);
    while (n > 0) {
        char c = s[n - 1];
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n')
            break;
        s[--n] = 0;
    }
}

/* Accept "Direct"/"direct" as the empty default and canonicalise a
 * case-insensitive "demo".  Old configs often contain a leftover URL or
 * a trailing space from the on-phone editor. */
static void normalize_server(void)
{
    trim_in_place(g_cfg.server);
    if (ci_equal(g_cfg.server, "demo"))
        strcpy(g_cfg.server, "demo");
    else if (ci_equal(g_cfg.server, "direct"))
        g_cfg.server[0] = 0;
}

void config_load(void)
{
    int i;

    g_cfg.server[0] = 0;
    g_cfg.quality = 32;

    for (i = 0; i < 2; i++) {
        VMINT16 wpath[64];
        VMFILE h;
        char buf[192];
        VMUINT got = 0;
        int n;

        if (to_ucs2(cfg_paths[i], wpath, (int)sizeof(wpath)) != 0)
            continue;
        h = vm_file_open((VMWSTR)wpath, MODE_READ, 1);
        if (h < 0)
            continue;
        memset(buf, 0, sizeof(buf));
        vm_file_read(h, buf, sizeof(buf) - 1, &got);
        vm_file_close(h);
        buf[got] = 0;
        n = (int)got;

        {
            int p = 0;
            while (p < n) {
                int e = p;
                while (e < n && buf[e] != '\n' && buf[e] != '\r')
                    e++;
                if (e > p) {
                    char line[128];
                    int len = e - p;
                    if (len > (int)sizeof(line) - 1)
                        len = (int)sizeof(line) - 1;
                    memcpy(line, buf + p, (size_t)len);
                    line[len] = 0;
                    if (!strncmp(line, "server=", 7)) {
                        strncpy(g_cfg.server, line + 7,
                                sizeof(g_cfg.server) - 1);
                        g_cfg.server[sizeof(g_cfg.server) - 1] = 0;
                    } else if (!strncmp(line, "quality=", 8)) {
                        int q = 0;
                        const char *s = line + 8;
                        while (*s >= '0' && *s <= '9')
                            q = q * 10 + (*s++ - '0');
                        if (q == 16 || q == 24 || q == 32)
                            g_cfg.quality = (unsigned char)q;
                    }
                }
                p = e + 1;
            }
        }
        normalize_server();
        return;
    }
}

void config_save(void)
{
    int i;

    normalize_server();
    for (i = 0; i < 2; i++) {
        VMINT16 wpath[64];
        VMFILE h;
        char buf[160];
        int n;
        VMUINT written = 0;

        if (to_ucs2(cfg_paths[i], wpath, (int)sizeof(wpath)) != 0)
            continue;
        h = vm_file_open((VMWSTR)wpath, MODE_CREATE_ALWAYS_WRITE, 1);
        if (h < 0)
            continue;
        n = 0;
        if (g_cfg.server[0]) {
            int sl = (int)strlen(g_cfg.server);
            memcpy(buf, "server=", 7);
            n = 7;
            if (sl > 140)
                sl = 140;
            memcpy(buf + n, g_cfg.server, (size_t)sl);
            n += sl;
            buf[n++] = '\n';
        }
        memcpy(buf + n, "quality=", 8);
        n += 8;
        if (g_cfg.quality >= 100)
            buf[n++] = (char)('0' + g_cfg.quality / 100);
        buf[n++] = (char)('0' + (g_cfg.quality / 10) % 10);
        buf[n++] = (char)('0' + g_cfg.quality % 10);
        buf[n++] = '\n';
        vm_file_write(h, buf, (VMUINT)n, &written);
        vm_file_commit(h);
        vm_file_close(h);
        return;
    }
}
