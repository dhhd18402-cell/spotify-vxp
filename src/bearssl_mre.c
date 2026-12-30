/* MRE hooks required by the embedded BearSSL TLS 1.2 client.
 *
 * BearSSL's RNG seeding calls br_mre_get_entropy() (the amalgamated
 * ssl_engine.hpp is patched to use it).  newlib also needs a
 * _gettimeofday() syscall hook because BearSSL's X.509 code references
 * time().  Both are implemented from MRE timers, IMEI, RTC and a small
 * persisted seed file, matching the proven peanut.vxp approach. */
#include <string.h>

#include "vmsys.h"
#include "vmio.h"
#include "vmchset.h"

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#define inline
#include "bearssl.h"
#undef inline
#pragma GCC diagnostic pop

static br_sha256_context s_ent_ctx;
static int s_ent_ready;

static int to_ucs2(const char *ascii, VMINT16 *out, int bytes)
{
    return vm_ascii_to_ucs2((VMWSTR)out, bytes, (VMSTR)ascii);
}

static void ent_update(const void *data, size_t len)
{
    br_sha256_update(&s_ent_ctx, data, len);
}

static void ent_tick(void)
{
    VMINT t = vm_get_tick_count();
    ent_update(&t, sizeof(t));
}

static const char *s_seed_paths[] = {
    "E:\\SPOTIFTLS.SEED",
    "C:\\SPOTIFTLS.SEED"
};

static void ent_save_seed(void)
{
    unsigned char h[32];
    br_sha256_context c = s_ent_ctx;
    int i;

    br_sha256_update(&c, "save", 4);
    br_sha256_out(&c, h);
    for (i = 0; i < 2; i++) {
        VMINT16 wpath[64];
        VMFILE f;
        VMUINT n = 0;

        if (to_ucs2(s_seed_paths[i], wpath, (int)sizeof(wpath)) != 0)
            continue;
        f = vm_file_open((VMWSTR)wpath, MODE_CREATE_ALWAYS_WRITE, 1);
        if (f < 0)
            continue;
        vm_file_write(f, h, sizeof(h), &n);
        vm_file_close(f);
        break;
    }
}

static void ent_init(void)
{
    unsigned char h[32];
    VMSTR imei;
    vm_time_t t;
    int i;

    br_sha256_init(&s_ent_ctx);
    s_ent_ready = 1;

    for (i = 0; i < 2; i++) {
        VMINT16 rpath[64];
        VMFILE f;
        VMUINT n = 0;

        if (to_ucs2(s_seed_paths[i], rpath, (int)sizeof(rpath)) != 0)
            continue;
        f = vm_file_open((VMWSTR)rpath, MODE_READ, 1);
        if (f >= 0) {
            if (vm_file_read(f, h, sizeof(h), &n) >= 0 && n > 0)
                ent_update(h, n);
            vm_file_close(f);
            break;
        }
    }
    imei = vm_get_imei();
    if (imei)
        ent_update(imei, strlen((const char *)imei));
    if (vm_get_time(&t) == 0)
        ent_update(&t, sizeof(t));
    for (i = 0; i < 64; i++)
        ent_tick();
    ent_save_seed();
}

void br_mre_get_entropy(unsigned char *out, size_t len)
{
    unsigned char h[32];
    br_sha256_context c;
    vm_time_t t;
    int i;

    if (!s_ent_ready)
        ent_init();

    if (vm_get_time(&t) == 0)
        ent_update(&t, sizeof(t));
    for (i = 0; i < 32; i++)
        ent_tick();

    while (len > 0) {
        size_t n = len < sizeof(h) ? len : sizeof(h);
        c = s_ent_ctx;
        br_sha256_out(&c, h);
        ent_update(h, sizeof(h));
        memcpy(out, h, n);
        out += n;
        len -= n;
    }
    ent_save_seed();
}

static unsigned long mre_days_since_0(int y, int m, int d)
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

/* BearSSL's X.509 engine has a fallback reference to time() when no
 * validation date is set.  We always set one, but newlib still needs the
 * syscall hook at link time.  Answer it from the phone's RTC. */
struct newlib_timeval {
    long long tv_sec;
    long tv_usec;
};

int _gettimeofday(struct newlib_timeval *tv, void *tz)
{
    vm_time_t t;
    (void)tz;
    if (!tv)
        return 0;
    if (vm_get_time(&t) != 0 || t.year < 1970 || t.year > 9999 ||
        t.mon < 1 || t.mon > 12 || t.day < 1 || t.day > 31)
        return -1;
    tv->tv_sec = (long long)(
        (mre_days_since_0(t.year, t.mon, t.day) -
         mre_days_since_0(1970, 1, 1)) * 86400UL +
        (unsigned long)t.hour * 3600UL +
        (unsigned long)t.min * 60UL +
        (unsigned long)t.sec);
    tv->tv_usec = 0;
    return 0;
}
