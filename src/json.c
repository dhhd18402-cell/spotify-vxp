/* Small bounded JSON reader for the compact catalogue responses. */
#include <string.h>

#include "app.h"

static const char *skip_ws(const char *p)
{
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
        p++;
    return p;
}

static const char *find_key(const char *obj, const char *key)
{
    int klen = (int)strlen(key);
    const char *p = obj;

    while ((p = strchr(p, '"')) != 0) {
        if (!strncmp(p + 1, key, (size_t)klen) && p[1 + klen] == '"') {
            p = skip_ws(p + 2 + klen);
            if (*p == ':')
                return skip_ws(p + 1);
            return 0;
        }
        p++;
    }
    return 0;
}

int json_get_string(const char *obj, const char *key, char *out, int max)
{
    const char *p = find_key(obj, key);
    int n = 0;

    if (!p || *p != '"')
        return 0;
    p++;
    while (*p && *p != '"' && n < max - 1) {
        if (*p == '\\') {
            p++;
            if (*p == 'n' || *p == 'r' || *p == 't')
                out[n++] = ' ';
            else if (*p == 'u') {
                int i;
                for (i = 0; i < 4 && p[1]; i++)
                    p++;
                out[n++] = '?';
            } else if (*p) {
                out[n++] = *p;
            }
        } else {
            out[n++] = *p;
        }
        if (*p)
            p++;
    }
    out[n] = 0;
    return 1;
}

int json_get_int(const char *obj, const char *key, int *out)
{
    const char *p = find_key(obj, key);
    int sign = 1, n = 0, any = 0;

    if (!p)
        return 0;
    if (*p == '"') {
        /* JioSaavn's classic api.php returns duration/play_count as
         * quoted strings, while the Worker mirrors use JSON numbers. */
        p++;
        if (*p == '-') {
            sign = -1;
            p++;
        }
        while (*p >= '0' && *p <= '9') {
            n = n * 10 + (*p - '0');
            any = 1;
            p++;
        }
        if (!any || *p != '"')
            return 0;
        *out = n * sign;
        return 1;
    }
    if (*p == '-') {
        sign = -1;
        p++;
    }
    while (*p >= '0' && *p <= '9') {
        n = n * 10 + (*p - '0');
        any = 1;
        p++;
    }
    if (!any)
        return 0;
    *out = n * sign;
    return 1;
}

const char *json_find_array(const char *body, const char *key)
{
    const char *p = find_key(body, key);
    if (!p)
        return 0;
    p = skip_ws(p);
    if (*p != '[')
        return 0;
    return p + 1;
}

const char *json_next_object(const char *p, char *buf, int max)
{
    int depth = 0;
    int in_string = 0;
    int esc = 0;
    int n = 0;
    const char *start = 0;

    if (!p)
        return 0;
    while (*p) {
        char c = *p;
        if (!start) {
            if (c == ']')
                return 0;
            if (c == '{') {
                start = p;
                depth = 1;
                in_string = 0;
                esc = 0;
                n = 0;
                if (n < max - 1)
                    buf[n++] = c;
            }
            p++;
            continue;
        }

        if (n < max - 1)
            buf[n++] = c;
        if (in_string) {
            if (esc)
                esc = 0;
            else if (c == '\\')
                esc = 1;
            else if (c == '"')
                in_string = 0;
        } else if (c == '"') {
            in_string = 1;
        } else if (c == '{') {
            depth++;
        } else if (c == '}') {
            depth--;
            if (depth == 0) {
                buf[n] = 0;
                return p + 1;
            }
        }
        p++;
    }
    return 0;
}
