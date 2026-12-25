/*
 * IlaMED - the DAC streams of a VGM file (commands 0x90-0x95), as the register writes they make (see vgm.h).
 *
 * A stream reads a data bank (the data blocks 0x00-0x3F of one type, one after the other; 0x40-0x7E are the
 * same types compressed) and sends its items to one register of a chip, freq times a second: item 0 at the time
 * of the start command, item k at start + k * 44100 / freq. Setup (0x90) names the chip (header slot order, bit
 * 7 the second chip), its port and register; 0x91 the bank, the step (items skipped after each, in items) and
 * the base; 0x92 the rate; 0x93 starts at a bank offset with a length (items, "ms", to the end of the bank),
 * 0x95 starts block n of the bank; both can loop and run backwards; 0x94 stops (0xFF: all).
 *
 * The writes are made while the music plays, not kept: a runner holds the state of the streams and gives the
 * next write before a time, so a 3-minute X68000 song (7813 writes a second) costs no memory beyond the banks.
 * Behaviour from the VGM specification and libvgm's player (dac_control.c, dblk_compr.c: read to learn what it
 * does, no code taken); where they differ, as libvgm (the reference player): "ms" lengths are 1000 * length /
 * rate, as it reckons them.
 *
 * License: GPL-2.0-or-later
 */
#include "vgm.h"
#include <stdlib.h>
#include <string.h>

typedef struct {
    uint8_t  *d;
    uint32_t  n, cap;
    uint32_t *ofs, *size;           /* each block, for 0x95 */
    uint32_t  nblk, cblk;
} Bank;

typedef struct {
    uint8_t  on;                    /* set up (0x90) for a chip IlaMED knows */
    uint8_t  chip, inst, port, reg; /* the target, as VgmChip */
    uint8_t  bank, step, base, csize;
    uint8_t  run, loop, rev;
    uint32_t freq;
    uint32_t start;                 /* data start in the bank */
    uint32_t todo, left;            /* items of a pass, items still to send */
    uint32_t pos;                   /* offset of the next item from start (it goes down when reversed) */
    uint32_t t0, k;                 /* item k after t0 is sent at t0 + k * 44100 / freq */
    uint8_t  held, hval;            /* seeking: the last item skipped (a DAC keeps its level) */
} Stream;

struct VgmStreams {
    const VgmFile *v;
    Bank     bank[64];
    Stream  *s[255];
    uint8_t  id[255], nid;          /* the streams set up, in order */
    uint32_t ev;                    /* the next event whose stream command is still to be read */
};

/* the chip of each type of the header's slot order that a stream may feed */
static uint8_t target_chip(int tt)
{
    switch (tt) {
    case 0x01: return VC_YM2413;  case 0x02: return VC_YM2612;  case 0x03: return VC_YM2151;
    case 0x06: return VC_YM2203;  case 0x07: return VC_YM2608;  case 0x08: return VC_YM2610;
    case 0x09: return VC_YM3812;  case 0x0A: return VC_YM3526;  case 0x0B: return VC_Y8950;
    case 0x0C: return VC_YMF262;  case 0x0D: return VC_YMF278B; case 0x12: return VC_AY8910;
    case 0x13: return VC_GAMEBOY; case 0x14: return VC_NES;     case 0x17: return VC_OKIM6258;
    case 0x19: return VC_K051649; case 0x1B: return VC_HUC6280;
    default:   return VC_NONE;    /* SN76489, OKIM6295, QSound (several writes an item), chips without a core */
    }
}

static int bank_put(Bank *b, uint32_t n)
{
    if (b->nblk == b->cblk) {
        uint32_t nc = b->cblk ? b->cblk * 2 : 64, *o, *s;
        o = (uint32_t *)realloc(b->ofs, nc * sizeof *o);
        if (!o) return 0;
        b->ofs = o;
        s = (uint32_t *)realloc(b->size, nc * sizeof *s);
        if (!s) return 0;
        b->size = s; b->cblk = nc;
    }
    if (b->n + n > b->cap) {
        uint32_t nc = b->n + n + 4096;
        uint8_t *d = (uint8_t *)realloc(b->d, nc);
        if (!d) return 0;
        b->d = d; b->cap = nc;
    }
    b->ofs[b->nblk] = b->n; b->size[b->nblk] = n; b->nblk++;
    b->n += n;
    return 1;
}

/* n bits, the top bits of each byte first; past 8, the first 8 read are the low ones */
static uint32_t read_bits(const uint8_t *d, uint32_t len, uint32_t *bit, int n)
{
    uint32_t v = 0;
    int got = 0;
    while (got < n) {
        int k = n - got > 8 ? 8 : n - got, i;
        uint32_t c = 0;
        for (i = 0; i < k; i++, (*bit)++) {
            uint32_t at = *bit >> 3;
            c = (c << 1) | (at < len ? (uint32_t)(d[at] >> (7 - (*bit & 7))) & 1 : 0);
        }
        v |= c << got;
        got += k;
    }
    return v;
}

/* a compressed block: bit packing (copy, shift left, table) or delta PCM through the table of block 0x7F, whose
 * header is: type, sub-type, bits decompressed, bits compressed, count (16 bits), values */
static void bank_unpack(Bank *b, const uint8_t *d, uint32_t n, const uint8_t *tab, uint32_t tabn)
{
    uint32_t out, i, bit = 0, vs, at, add, acc, mask, tcount = 0;
    int type, bd, bc, st;
    if (n < 10) { bank_put(b, 0); return; }
    type = d[0]; out = rd_le32(d + 1); bd = d[5]; bc = d[6]; st = d[7]; add = d[8] | ((uint32_t)d[9] << 8);
    vs = (uint32_t)(bd + 7) / 8;
    if ((type != 0 && type != 1) || bc < 1 || bc > 16 || bd < 1 || bd > 16) { bank_put(b, 0); return; }
    if (tab && tabn >= 6) {
        tcount = tab[4] | ((uint32_t)tab[5] << 8);
        if (tab[0] != type || tab[2] != bd || tab[3] != bc) tcount = 0;
        if (6 + tcount * vs > tabn) tcount = (tabn - 6) / vs;
    }
    if ((uint64_t)out * (uint32_t)bc > (uint64_t)(n - 10) * 8 * vs) out = (uint32_t)((uint64_t)(n - 10) * 8 * vs / (uint32_t)bc);
    out -= out % vs;
    at = b->n;
    if (!bank_put(b, out)) return;
    d += 10; n -= 10;
    mask = bd >= 16 ? 0xFFFF : (1u << bd) - 1;
    acc = add;
    for (i = 0; i < out; i += vs) {
        uint32_t x = read_bits(d, n, &bit, bc), y;
        if (type == 1 || st == 2) {
            x = x < tcount ? (vs == 1 ? tab[6 + x] : (uint32_t)(tab[6 + x * 2] | (tab[7 + x * 2] << 8))) : 0;
            if (type == 1) { acc = (acc + x) & mask; y = acc; }
            else y = x;
        } else if (st == 1) y = (x << (bd - bc)) + add;
        else y = x + add;
        b->d[at + i] = (uint8_t)y;
        if (vs == 2) b->d[at + i + 1] = (uint8_t)(y >> 8);
    }
}

VgmStreams *vgm_streams_new(const VgmFile *v)
{
    VgmStreams *r;
    const uint8_t *tab = NULL;
    uint32_t tabn = 0, i;
    int any = 0;
    for (i = 0; i < v->nev && !any; i++)
        if (v->ev[i].kind == VE_RAW && v->ev[i].op == 0x90 && target_chip(vgm_raw(v, &v->ev[i])[2] & 0x7F) != VC_NONE) any = 1;
    if (!any) return NULL;
    r = (VgmStreams *)calloc(1, sizeof *r);
    if (!r) return NULL;
    r->v = v;
    for (i = 0; i < v->nev; i++) {
        const VgmEvent *e = &v->ev[i];
        const uint8_t *p;
        uint32_t t, n;
        if (e->kind != VE_RAW || e->op != 0x67) continue;
        p = vgm_raw(v, e);
        t = p[2]; n = rd_le32(p + 3) & 0x7fffffff;
        if (t == 0x7F) { tab = p + 7; tabn = n; }
        else if (t < 0x40) { Bank *b = &r->bank[t]; uint32_t at = b->n; if (bank_put(b, n)) memcpy(b->d + at, p + 7, n); }
        else if (t < 0x7F) bank_unpack(&r->bank[t & 0x3F], p + 7, n, tab, tabn);
    }
    return r;
}

void vgm_streams_free(VgmStreams *r)
{
    int i;
    if (!r) return;
    for (i = 0; i < 64; i++) { free(r->bank[i].d); free(r->bank[i].ofs); free(r->bank[i].size); }
    for (i = 0; i < 255; i++) free(r->s[i]);
    free(r);
}

static uint32_t next_time(const Stream *s) { return s->t0 + (uint32_t)((uint64_t)s->k * 44100 / s->freq); }

/* the stream moves on by m items without sending them */
static void advance(Stream *s, uint32_t m)
{
    uint32_t dstep = (uint32_t)s->csize * s->step;
    s->k += m;
    while (m && s->run) {
        uint32_t d = m < s->left ? m : s->left;
        s->pos += s->rev ? (uint32_t)-(int32_t)(d * dstep) : d * dstep;
        s->left -= d; m -= d;
        if (!s->left) {
            if (s->loop && s->todo) {
                s->left = s->todo;
                s->pos = s->rev ? (s->todo - 1) * dstep : 0;
                if (m >= s->todo) m %= s->todo;          /* whole passes change nothing */
            } else s->run = 0;
        }
    }
}

static void start(VgmStreams *r, Stream *s, uint32_t at, uint8_t mode, uint32_t len, uint32_t t)
{
    const Bank *b;
    uint32_t dstep = (uint32_t)s->csize * s->step, sbase = (uint32_t)s->csize * s->base;
    if (s->bank >= 0x40) return;
    b = &r->bank[s->bank];
    if (at != 0xFFFFFFFFu) { s->start = at + sbase; if (s->start > b->n) s->start = b->n; }
    switch (mode & 0x0F) {
    case 0: break;                                                              /* the length stays */
    case 1: s->todo = len; break;                                               /* items */
    case 2: s->todo = s->freq ? (uint32_t)(1000ull * len / s->freq) : 0; break; /* "ms", as libvgm reckons them */
    case 3: s->todo = dstep && b->n >= s->start - sbase ? (b->n - (s->start - sbase)) / dstep : 0; break;
    case 0x0F: s->todo = dstep ? len / dstep : 0; break;                        /* bytes (0x95) */
    default: s->todo = 0; break;
    }
    s->rev = (mode >> 4) & 1;
    s->loop = (mode >> 7) & 1;
    s->left = s->todo;
    s->pos = s->rev && s->todo ? (s->todo - 1) * dstep : 0;
    s->t0 = t; s->k = 0;
    s->run = s->todo > 0;
}

static void command(VgmStreams *r, const VgmEvent *e)
{
    const uint8_t *p = vgm_raw(r->v, e);
    Stream *s;
    int id = p[1];
    if (e->flags & VEF_MUTED) return;                  /* muted in the editor: as if it were not there */
    if (id == 0xFF) {
        if (e->op == 0x94) { int i; for (i = 0; i < r->nid; i++) r->s[r->id[i]]->run = 0; }
        return;
    }
    s = r->s[id];
    if (!s) {
        if (e->op != 0x90) return;
        s = r->s[id] = (Stream *)calloc(1, sizeof *s);
        if (!s) return;
        r->id[r->nid++] = (uint8_t)id;
        s->bank = 0xFF; s->step = 1; s->csize = 1;
    }
    switch (e->op) {
    case 0x90:
        s->chip = target_chip(p[2] & 0x7F); s->inst = p[2] >> 7; s->port = p[3]; s->reg = p[4];
        s->on = s->chip != VC_NONE; s->run = 0; s->loop = 0;
        break;
    case 0x91: if (s->on) { s->bank = p[2]; s->step = p[3] ? p[3] : 1; s->base = p[4]; } break;
    case 0x92:
        if (!s->on) break;
        if (s->run && s->freq) { s->t0 = next_time(s); s->k = 0; }   /* the next item keeps its time, then the new rate */
        s->freq = rd_le32(p + 2);
        break;
    case 0x93: if (s->on) start(r, s, rd_le32(p + 2), p[6], rd_le32(p + 7), e->time); break;
    case 0x94: if (s->on) s->run = 0; break;
    case 0x95: {
        const Bank *b;
        uint32_t blk = p[2] | ((uint32_t)p[3] << 8);
        if (!s->on || s->bank >= 0x40) break;
        b = &r->bank[s->bank];
        if (blk >= b->nblk) break;
        start(r, s, b->ofs[blk], (uint8_t)(0x0F | (p[4] & 0x10) | ((p[4] & 1) << 7)), b->size[blk], e->time);
        break;
    }
    default: break;
    }
}

/* the running stream that sends first, and when */
static Stream *first(VgmStreams *r, uint32_t *t)
{
    Stream *s = NULL;
    int i;
    *t = 0xFFFFFFFFu;
    for (i = 0; i < r->nid; i++) {
        Stream *q = r->s[r->id[i]];
        if (q && q->run && q->freq) { uint32_t qt = next_time(q); if (qt < *t) { *t = qt; s = q; } }
    }
    return s;
}

uint32_t vgm_streams_when(VgmStreams *r)
{
    uint32_t t;
    first(r, &t);
    return t;
}

int vgm_streams_next(VgmStreams *r, uint32_t until, VgmStreamWrite *w)
{
    const VgmFile *v = r->v;
    for (;;) {
        uint32_t t;
        Stream *s = first(r, &t);
        const VgmEvent *e;
        /* the commands of a time come before the writes of that time */
        if (r->ev < v->nev && (e = &v->ev[r->ev])->time < until && e->time <= t) {
            r->ev++;
            if (e->kind == VE_RAW && e->op >= 0x90 && e->op <= 0x95) command(r, e);
            continue;
        }
        if (!s || t >= until) return 0;
        {
            const Bank *b = &r->bank[s->bank & 0x3F];
            uint32_t a = s->start + s->pos;
            int ok = s->bank < 0x40 && a < b->n;         /* past the data: nothing is sent, the time goes on */
            if (ok) {
                w->time = t; w->seq = 0; w->chip = s->chip; w->inst = s->inst; w->ch = s->port; w->reg = s->reg;
                w->val = b->d[a];
            }
            advance(s, 1);
            if (ok) return 1;
        }
    }
}

void vgm_streams_seek(VgmStreams *r, uint32_t time)
{
    const VgmFile *v = r->v;
    int i;
    for (i = 0; i < 255; i++) { free(r->s[i]); r->s[i] = NULL; }
    r->ev = 0; r->nid = 0;
    /* stream by stream: the items between two commands are skipped by counting them */
    for (;;) {
        uint32_t t = r->ev < v->nev && v->ev[r->ev].time < time ? v->ev[r->ev].time : time;
        for (i = 0; i < r->nid; i++) {
            Stream *s = r->s[r->id[i]];
            if (s->run && s->freq && next_time(s) < t) {
                /* the items before t: k from s->k while t0 + k * 44100 / freq < t */
                uint64_t kend = ((uint64_t)(t - s->t0) * s->freq + 44099) / 44100;
                while (kend > 0 && s->t0 + (uint32_t)((kend - 1) * 44100 / s->freq) >= t) kend--;
                while (s->t0 + (uint32_t)(kend * 44100 / s->freq) < t) kend++;
                if (kend > s->k) {         /* the last item sent before t is kept for the DAC's level */
                    const Bank *b = &r->bank[s->bank & 0x3F];
                    uint32_t m = (uint32_t)(kend - s->k), e = !s->loop && m > s->left ? s->left : m, a;
                    advance(s, e - 1);
                    a = s->start + s->pos;
                    if (s->run && s->bank < 0x40 && a < b->n) { s->held = 1; s->hval = b->d[a]; }
                    advance(s, m - e + 1);
                }
            }
        }
        if (t >= time) break;
        {
            const VgmEvent *e = &v->ev[r->ev++];
            if (e->kind == VE_RAW && e->op >= 0x90 && e->op <= 0x95) command(r, e);
        }
    }
}

int vgm_streams_held(VgmStreams *r, int *i, VgmStreamWrite *w)
{
    while (*i < r->nid) {
        Stream *s = r->s[r->id[(*i)++]];
        if (!s->held) continue;
        s->held = 0;
        w->time = 0; w->seq = 0; w->chip = s->chip; w->inst = s->inst; w->ch = s->port; w->reg = s->reg; w->val = s->hval;
        return 1;
    }
    return 0;
}

int vgm_stream_event(const VgmStreamWrite *w, VgmEvent *e)
{
    memset(e, 0, sizeof *e);
    e->kind = VE_WRITE; e->chip = w->chip; e->inst = w->inst; e->time = w->time; e->ch = -1;
    e->reg = w->reg; e->val = w->val;
    switch (w->chip) {
    case VC_YM2612: case VC_YM2608: case VC_YM2610: case VC_YMF262: e->port = (uint8_t)(w->ch & 1); break;
    case VC_YMF278B: case VC_K051649: e->port = w->ch; break;
    case VC_HUC6280: e->port = (uint8_t)(0x10 + (w->ch & 7)); break;   /* the channel's own register, no select */
    default: break;
    }
    return 1;
}

/* the whole list (for code that wants it at once): malloc()ed, NULL when there is none */
VgmStreamWrite *vgm_stream_writes(const VgmFile *v, uint32_t *count)
{
    VgmStreams *r = vgm_streams_new(v);
    VgmStreamWrite *w = NULL, one;
    uint32_t n = 0, cap = 0;
    *count = 0;
    if (!r) return NULL;
    while (vgm_streams_next(r, v->total_samples + 1, &one)) {
        if (n == cap) {
            uint32_t nc = cap ? cap * 2 : 4096;
            VgmStreamWrite *nw = (VgmStreamWrite *)realloc(w, nc * sizeof *nw);
            if (!nw) break;
            w = nw; cap = nc;
        }
        w[n++] = one;
    }
    vgm_streams_free(r);
    if (!n) { free(w); return NULL; }
    *count = n;
    return w;
}

uint32_t vgm_stream_find(const VgmStreamWrite *w, uint32_t n, uint32_t time)
{
    uint32_t lo = 0, hi = n;
    while (lo < hi) { uint32_t m = (lo + hi) / 2; if (w[m].time < time) lo = m + 1; else hi = m; }
    return lo;
}
