/*
 * IlaMED - small DEFLATE / gzip decoder (see inflate.h)
 * Canonical-Huffman decoder with count/symbol tables (as in zlib's
 * "puff" design), written for big-endian 68k and little memory.
 * License: GPL-2.0-or-later
 */
#include "inflate.h"
#include <stdlib.h>
#include <string.h>

#define MAXBITS 15

typedef struct {
    const uint8_t *in;
    uint32_t inlen, inpos;
    uint32_t bitbuf;
    int bitcnt;
    IlaBuf *out;
    int err;
} St;

typedef struct {
    uint16_t count[MAXBITS + 1];
    uint16_t symbol[288];
} Huff;

static int bits(St *s, int need)
{
    uint32_t v = s->bitbuf;
    while (s->bitcnt < need) {
        if (s->inpos >= s->inlen) { s->err = 1; return 0; }
        v |= (uint32_t)s->in[s->inpos++] << s->bitcnt;
        s->bitcnt += 8;
    }
    s->bitbuf = v >> need;
    s->bitcnt -= need;
    return (int)(v & ((1UL << need) - 1));
}

static int decode(St *s, const Huff *h)
{
    int code = 0, first = 0, index = 0, len;
    for (len = 1; len <= MAXBITS; len++) {
        int count;
        code |= bits(s, 1);
        if (s->err) return -1;
        count = h->count[len];
        if (code - count < first) return h->symbol[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    s->err = 1;
    return -1;
}

static int construct(Huff *h, const uint8_t *length, int n)
{
    uint16_t offs[MAXBITS + 1];
    int sym, len, left;
    memset(h->count, 0, sizeof(h->count));
    for (sym = 0; sym < n; sym++) h->count[length[sym]]++;
    if (h->count[0] == n) return 0;
    left = 1;
    for (len = 1; len <= MAXBITS; len++) {
        left <<= 1;
        left -= h->count[len];
        if (left < 0) return -1;
    }
    offs[1] = 0;
    for (len = 1; len < MAXBITS; len++) offs[len + 1] = (uint16_t)(offs[len] + h->count[len]);
    for (sym = 0; sym < n; sym++) if (length[sym]) h->symbol[offs[length[sym]]++] = (uint16_t)sym;
    return left;
}

static const uint16_t lbase[29] = { 3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258 };
static const uint8_t  lext[29]  = { 0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0 };
static const uint16_t dbase[30] = { 1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577 };
static const uint8_t  dext[30]  = { 0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13 };

static int codes(St *s, const Huff *lc, const Huff *dc)
{
    for (;;) {
        int sym = decode(s, lc);
        if (sym < 0) return -1;
        if (sym < 256) {
            buf_u8(s->out, (uint8_t)sym);
        } else if (sym == 256) {
            return 0;
        } else {
            uint32_t len, dist, i, start;
            sym -= 257;
            if (sym >= 29) return -1;
            len = lbase[sym] + (uint32_t)bits(s, lext[sym]);
            sym = decode(s, dc);
            if (sym < 0 || sym >= 30) return -1;
            dist = dbase[sym] + (uint32_t)bits(s, dext[sym]);
            if (s->err || dist > s->out->size) return -1;
            if (!buf_reserve(s->out, len)) return -1;
            start = s->out->size - dist;
            for (i = 0; i < len; i++) s->out->data[s->out->size + i] = s->out->data[start + i];
            s->out->size += len;
        }
        if (s->out->error) return -1;
    }
}

static int stored(St *s)
{
    uint32_t len, nlen;
    s->bitbuf = 0; s->bitcnt = 0;
    if (s->inpos + 4 > s->inlen) return -1;
    len = s->in[s->inpos] | (s->in[s->inpos + 1] << 8);
    nlen = s->in[s->inpos + 2] | (s->in[s->inpos + 3] << 8);
    s->inpos += 4;
    if (len != (~nlen & 0xffff) || s->inpos + len > s->inlen) return -1;
    buf_put(s->out, s->in + s->inpos, len);
    s->inpos += len;
    return s->out->error ? -1 : 0;
}

static Huff *g_lc, *g_dc;   /* fixed tables, built once */

static int fixed(St *s)
{
    if (!g_lc) {
        uint8_t l[288];
        int i;
        Huff *lc = (Huff *)malloc(sizeof(Huff)), *dc = (Huff *)malloc(sizeof(Huff));
        if (!lc || !dc) { free(lc); free(dc); return -1; }
        for (i = 0; i < 144; i++) l[i] = 8;
        for (; i < 256; i++) l[i] = 9;
        for (; i < 280; i++) l[i] = 7;
        for (; i < 288; i++) l[i] = 8;
        construct(lc, l, 288);
        for (i = 0; i < 30; i++) l[i] = 5;
        construct(dc, l, 30);
        g_lc = lc; g_dc = dc;
    }
    return codes(s, g_lc, g_dc);
}

static int dynamic(St *s)
{
    static const uint8_t order[19] = { 16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15 };
    uint8_t lengths[320];
    Huff lc, dc;
    int nlen, ndist, ncode, idx, err;
    nlen = bits(s, 5) + 257;
    ndist = bits(s, 5) + 1;
    ncode = bits(s, 4) + 4;
    if (s->err || nlen > 286 || ndist > 30) return -1;
    memset(lengths, 0, sizeof(lengths));
    for (idx = 0; idx < ncode; idx++) lengths[order[idx]] = (uint8_t)bits(s, 3);
    if (s->err || construct(&lc, lengths, 19) != 0) return -1;
    idx = 0;
    while (idx < nlen + ndist) {
        int sym = decode(s, &lc), len = 0, rep;
        if (sym < 0) return -1;
        if (sym < 16) { lengths[idx++] = (uint8_t)sym; continue; }
        if (sym == 16) { if (!idx) return -1; len = lengths[idx - 1]; rep = 3 + bits(s, 2); }
        else if (sym == 17) rep = 3 + bits(s, 3);
        else rep = 11 + bits(s, 7);
        if (s->err || idx + rep > nlen + ndist) return -1;
        while (rep--) lengths[idx++] = (uint8_t)len;
    }
    if (!lengths[256]) return -1;
    err = construct(&lc, lengths, nlen);
    if (err < 0 || (err > 0 && nlen - lc.count[0] != 1)) return -1;
    err = construct(&dc, lengths + nlen, ndist);
    if (err < 0 || (err > 0 && ndist - dc.count[0] != 1)) return -1;
    return codes(s, &lc, &dc);
}

int ila_inflate(const uint8_t *src, uint32_t len, IlaBuf *out)
{
    St s;
    int last, type, r;
    memset(&s, 0, sizeof(s));
    s.in = src; s.inlen = len; s.out = out;
    do {
        last = bits(&s, 1);
        type = bits(&s, 2);
        if (s.err) return 0;
        if (type == 0) r = stored(&s);
        else if (type == 1) r = fixed(&s);
        else if (type == 2) r = dynamic(&s);
        else r = -1;
        if (r < 0 || s.err) return 0;
    } while (!last);
    return 1;
}

int ila_is_gzip(const uint8_t *src, uint32_t len)
{
    return len >= 18 && src[0] == 0x1f && src[1] == 0x8b && src[2] == 8;
}

uint8_t *ila_gunzip(const uint8_t *src, uint32_t len, uint32_t *out_len)
{
    uint32_t pos = 10, isize;
    uint8_t flg;
    IlaBuf b;
    if (!ila_is_gzip(src, len)) return NULL;
    flg = src[3];
    if (flg & 4) { if (pos + 2 > len) return NULL; pos += 2 + (src[pos] | (src[pos + 1] << 8)); }
    if (flg & 8) { while (pos < len && src[pos]) pos++; pos++; }
    if (flg & 16) { while (pos < len && src[pos]) pos++; pos++; }
    if (flg & 2) pos += 2;
    if (pos >= len) return NULL;
    isize = rd_le32(src + len - 4);
    buf_init(&b);
    if (isize && isize < 0x4000000) buf_reserve(&b, isize);
    if (!ila_inflate(src + pos, len - pos - 8, &b) || b.error || b.size != isize) { buf_free(&b); return NULL; }
    *out_len = b.size;
    return b.data;
}

static int name_match(const uint8_t *n, uint32_t nl, const char *want)
{
    uint32_t wl = (uint32_t)strlen(want), i;
    const uint8_t *base = n;
    for (i = 0; i < nl; i++) if (n[i] == '/' || n[i] == '\\') base = n + i + 1;
    nl -= (uint32_t)(base - n);
    if (nl != wl) return 0;
    for (i = 0; i < wl; i++) {
        int a = base[i], b = (unsigned char)want[i];
        if (a >= 'A' && a <= 'Z') a += 32;
        if (b >= 'A' && b <= 'Z') b += 32;
        if (a != b) return 0;
    }
    return 1;
}

uint8_t *ila_zip_extract(const uint8_t *zip, uint32_t len, const char *name, uint32_t *out_len)
{
    uint32_t pos = 0;
    while (pos + 30 <= len && rd_le32(zip + pos) == 0x04034b50) {
        uint32_t method = zip[pos + 8] | (zip[pos + 9] << 8);
        uint32_t flags = zip[pos + 6] | (zip[pos + 7] << 8);
        uint32_t csize = rd_le32(zip + pos + 18), usize = rd_le32(zip + pos + 22);
        uint32_t nl = zip[pos + 26] | (zip[pos + 27] << 8), xl = zip[pos + 28] | (zip[pos + 29] << 8);
        uint32_t data = pos + 30 + nl + xl;
        if (flags & 8) return NULL;              /* sizes in a data descriptor: not supported */
        if (data + csize > len) return NULL;
        if (name_match(zip + pos + 30, nl, name)) {
            if (method == 0) {
                uint8_t *o = (uint8_t *)malloc(csize ? csize : 1);
                if (o) { memcpy(o, zip + data, csize); *out_len = csize; }
                return o;
            }
            if (method == 8) {
                IlaBuf b;
                buf_init(&b);
                buf_reserve(&b, usize);
                if (!ila_inflate(zip + data, csize, &b) || b.error || b.size != usize) { buf_free(&b); return NULL; }
                *out_len = b.size;
                return b.data;
            }
            return NULL;
        }
        pos = data + csize;
    }
    return NULL;
}

int ila_zip_entry(const uint8_t *zip, uint32_t len, int idx, char *name, int nlen, uint32_t *crc, uint32_t *size)
{
    uint32_t pos = 0;
    while (pos + 30 <= len && rd_le32(zip + pos) == 0x04034b50) {
        uint32_t flags = zip[pos + 6] | (zip[pos + 7] << 8);
        uint32_t csize = rd_le32(zip + pos + 18);
        uint32_t nl = zip[pos + 26] | (zip[pos + 27] << 8), xl = zip[pos + 28] | (zip[pos + 29] << 8);
        uint32_t data = pos + 30 + nl + xl, i, b = 0;
        if ((flags & 8) || data + csize > len) return 0;
        if (!idx--) {
            for (i = 0; i < nl; i++) if (zip[pos + 30 + i] == '/' || zip[pos + 30 + i] == '\\') b = i + 1;
            if (nlen > 0) {
                int k = 0;
                for (i = b; i < nl && k < nlen - 1; i++) name[k++] = (char)zip[pos + 30 + i];
                name[k] = 0;
            }
            *crc = rd_le32(zip + pos + 14);
            *size = rd_le32(zip + pos + 22);
            return 1;
        }
        pos = data + csize;
    }
    return 0;
}
