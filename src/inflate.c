/* Small self-contained gzip/DEFLATE decompressor for the MRE client.
 * No dynamic allocation and no zlib dependency: the compressed JSON bodies
 * JioSaavn and the plain-HTTP Workers return are only ~3.3 KB instead of
 * ~19-28 KB, which is the biggest remaining EDGE search speedup. */
#include <string.h>

#include "inflate.h"

#define INF_MAXBITS 15
#define INF_MAXSYMS 288

typedef struct {
    const unsigned char *in;
    unsigned int in_len;
    unsigned int in_pos;
    unsigned int bitbuf;
    int bitcnt;
    unsigned char *out;
    unsigned int out_len;
    unsigned int out_max;
} InfState;

typedef struct {
    unsigned short count[INF_MAXBITS + 1];
    unsigned short symbol[INF_MAXSYMS];
} InfHuff;

static InfHuff s_dyn_lit;
static InfHuff s_dyn_dist;
static InfHuff s_clen;
static InfHuff s_fixed_lit;
static InfHuff s_fixed_dist;
static int s_fixed_ready;

static int inf_bits(InfState *s, int n, unsigned int *v)
{
    unsigned int x;

    if (n == 0) {
        *v = 0;
        return 1;
    }
    x = s->bitbuf;
    while (s->bitcnt < n) {
        if (s->in_pos >= s->in_len)
            return 0;
        x |= (unsigned int)s->in[s->in_pos++] << s->bitcnt;
        s->bitcnt += 8;
    }
    *v = x & ((1u << n) - 1u);
    s->bitbuf = x >> n;
    s->bitcnt -= n;
    return 1;
}

static int inf_huff(InfHuff *h, const unsigned char *len, int n)
{
    int i, left;
    unsigned short offs[INF_MAXBITS + 1];

    memset(h->count, 0, sizeof(h->count));
    for (i = 0; i < n; i++) {
        if (len[i] > INF_MAXBITS)
            return 0;
        h->count[len[i]]++;
    }
    if (h->count[0] == n)
        return 1;
    left = 1;
    for (i = 1; i <= INF_MAXBITS; i++) {
        left <<= 1;
        left -= h->count[i];
        if (left < 0)
            return 0;
    }
    offs[1] = 0;
    for (i = 1; i < INF_MAXBITS; i++)
        offs[i + 1] = (unsigned short)(offs[i] + h->count[i]);
    for (i = 0; i < n; i++) {
        if (len[i])
            h->symbol[offs[len[i]]++] = (unsigned short)i;
    }
    return 1;
}

static int inf_decode(InfState *s, const InfHuff *h, unsigned int *sym)
{
    int code = 0, first = 0, index = 0, len;

    for (len = 1; len <= INF_MAXBITS; len++) {
        unsigned int bit;
        int count;

        if (!inf_bits(s, 1, &bit))
            return 0;
        code |= (int)bit;
        count = h->count[len];
        if (code - count < first) {
            *sym = h->symbol[index + (code - first)];
            return 1;
        }
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return 0;
}

static const unsigned short s_lbase[29] = {
    3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
    35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
};
static const unsigned char s_lext[29] = {
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
    3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
};
static const unsigned short s_dbase[30] = {
    1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
    257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193,
    12289, 16385, 24577
};
static const unsigned char s_dext[30] = {
    0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
    7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
};

static int inf_fixed(void)
{
    unsigned char lens[INF_MAXSYMS];
    unsigned char dlens[32];
    int i;

    if (s_fixed_ready)
        return 1;
    for (i = 0; i < 144; i++) lens[i] = 8;
    for (; i < 256; i++) lens[i] = 9;
    for (; i < 280; i++) lens[i] = 7;
    for (; i < 288; i++) lens[i] = 8;
    for (i = 0; i < 32; i++) dlens[i] = 5;
    if (!inf_huff(&s_fixed_lit, lens, 288) ||
        !inf_huff(&s_fixed_dist, dlens, 32))
        return 0;
    s_fixed_ready = 1;
    return 1;
}

static const unsigned char s_clen_order[19] = {
    16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
};

static int inf_dynamic(InfState *s)
{
    unsigned int hlit, hdist, hclen, v;
    unsigned char lens[320];
    int total, i;

    if (!inf_bits(s, 5, &hlit) || !inf_bits(s, 5, &hdist) ||
        !inf_bits(s, 4, &hclen))
        return 0;
    hlit += 257;
    hdist += 1;
    hclen += 4;
    if (hlit > 286 || hdist > 30)
        return 0;
    memset(lens, 0, sizeof(lens));
    for (i = 0; i < (int)hclen; i++) {
        if (!inf_bits(s, 3, &v))
            return 0;
        lens[s_clen_order[i]] = (unsigned char)v;
    }
    if (!inf_huff(&s_clen, lens, 19))
        return 0;
    total = (int)(hlit + hdist);
    memset(lens, 0, sizeof(lens));
    i = 0;
    while (i < total) {
        unsigned int sym, rep;
        int val;

        if (!inf_decode(s, &s_clen, &sym))
            return 0;
        if (sym < 16) {
            lens[i++] = (unsigned char)sym;
            continue;
        }
        if (sym == 16) {
            if (i == 0 || !inf_bits(s, 2, &rep))
                return 0;
            rep += 3;
            val = lens[i - 1];
        } else if (sym == 17) {
            if (!inf_bits(s, 3, &rep))
                return 0;
            rep += 3;
            val = 0;
        } else if (sym == 18) {
            if (!inf_bits(s, 7, &rep))
                return 0;
            rep += 11;
            val = 0;
        } else {
            return 0;
        }
        if (i + (int)rep > total)
            return 0;
        while (rep--)
            lens[i++] = (unsigned char)val;
    }
    if (lens[256] == 0)
        return 0;
    if (!inf_huff(&s_dyn_lit, lens, (int)hlit) ||
        !inf_huff(&s_dyn_dist, lens + hlit, (int)hdist))
        return 0;
    return 1;
}

static int inf_stored(InfState *s)
{
    unsigned int len, nlen;

    s->bitbuf = 0;
    s->bitcnt = 0;
    if (s->in_pos + 4 > s->in_len)
        return 0;
    len = (unsigned int)s->in[s->in_pos] |
          ((unsigned int)s->in[s->in_pos + 1] << 8);
    nlen = (unsigned int)s->in[s->in_pos + 2] |
           ((unsigned int)s->in[s->in_pos + 3] << 8);
    s->in_pos += 4;
    if (((len ^ 0xffffu) & 0xffffu) != nlen)
        return 0;
    if (s->in_pos + len > s->in_len)
        return 0;
    if (s->out_len + len > s->out_max)
        return 0;
    memcpy(s->out + s->out_len, s->in + s->in_pos, len);
    s->in_pos += len;
    s->out_len += len;
    return 1;
}

static int inf_codes(InfState *s, const InfHuff *lit, const InfHuff *dist)
{
    for (;;) {
        unsigned int sym, extra, len, distv;
        int li, di;

        if (!inf_decode(s, lit, &sym))
            return 0;
        if (sym < 256) {
            if (s->out_len >= s->out_max)
                return 0;
            s->out[s->out_len++] = (unsigned char)sym;
            continue;
        }
        if (sym == 256)
            return 1;
        if (sym < 257 || sym > 285)
            return 0;
        li = (int)sym - 257;
        if (!inf_bits(s, s_lext[li], &extra))
            return 0;
        len = s_lbase[li] + extra;
        if (!inf_decode(s, dist, &sym) || sym >= 30)
            return 0;
        di = (int)sym;
        if (!inf_bits(s, s_dext[di], &extra))
            return 0;
        distv = s_dbase[di] + extra;
        if (distv > s->out_len || s->out_len + len > s->out_max)
            return 0;
        while (len--) {
            s->out[s->out_len] = s->out[s->out_len - distv];
            s->out_len++;
        }
    }
}

static int inf_deflate(InfState *s)
{
    unsigned int final, type;

    do {
        if (!inf_bits(s, 1, &final) || !inf_bits(s, 2, &type))
            return 0;
        if (type == 0) {
            if (!inf_stored(s))
                return 0;
        } else if (type == 1) {
            if (!inf_fixed() ||
                !inf_codes(s, &s_fixed_lit, &s_fixed_dist))
                return 0;
        } else if (type == 2) {
            if (!inf_dynamic(s) ||
                !inf_codes(s, &s_dyn_lit, &s_dyn_dist))
                return 0;
        } else {
            return 0;
        }
    } while (!final);
    return 1;
}

int gzip_inflate(const unsigned char *in, int in_len,
                 unsigned char *out, int out_max, int *out_len)
{
    InfState s;
    unsigned int pos, flg, isize;

    if (out_len)
        *out_len = 0;
    if (!in || !out || in_len < 18 || out_max <= 0)
        return 0;
    if (in[0] != 0x1f || in[1] != 0x8b || in[2] != 8)
        return 0;
    flg = in[3];
    if (flg & 0xe0)
        return 0;
    pos = 10;
    if (flg & 4) {
        unsigned int xlen;

        if (pos + 2 > (unsigned int)in_len)
            return 0;
        xlen = (unsigned int)in[pos] |
               ((unsigned int)in[pos + 1] << 8);
        pos += 2;
        if (pos + xlen > (unsigned int)in_len)
            return 0;
        pos += xlen;
    }
    if (flg & 8) {
        while (pos < (unsigned int)in_len && in[pos])
            pos++;
        if (pos >= (unsigned int)in_len)
            return 0;
        pos++;
    }
    if (flg & 16) {
        while (pos < (unsigned int)in_len && in[pos])
            pos++;
        if (pos >= (unsigned int)in_len)
            return 0;
        pos++;
    }
    if (flg & 2) {
        if (pos + 2 > (unsigned int)in_len)
            return 0;
        pos += 2;
    }
    if (pos >= (unsigned int)in_len)
        return 0;

    s.in = in + pos;
    s.in_len = (unsigned int)in_len - pos;
    s.in_pos = 0;
    s.bitbuf = 0;
    s.bitcnt = 0;
    s.out = out;
    s.out_len = 0;
    s.out_max = (unsigned int)out_max;

    if (!inf_deflate(&s))
        return 0;
    s.bitbuf = 0;
    s.bitcnt = 0;
    if (s.in_pos + 8 > s.in_len)
        return 0;
    isize = (unsigned int)s.in[s.in_pos + 4] |
            ((unsigned int)s.in[s.in_pos + 5] << 8) |
            ((unsigned int)s.in[s.in_pos + 6] << 16) |
            ((unsigned int)s.in[s.in_pos + 7] << 24);
    if (isize != (s.out_len & 0xffffffffu))
        return 0;
    if (out_len)
        *out_len = (int)s.out_len;
    return 1;
}
