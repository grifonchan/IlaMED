/*
 * IlaMED - ILST player in C (ils.h): the reference for ils_play.s (68020), which must do exactly the same
 * (host/tests/ils_asm_check.sh compares rings and registers fill by fill). License: GPL-2.0-or-later
 */
#include "ils.h"
#include <stddef.h>

#ifdef __m68k__
_Static_assert(offsetof(Ils, slot) == 96 && sizeof(Ils) == 144 && sizeof(IlsSlot) == 12, "ils_play.s counts on this layout");
#endif

static const int16_t STEP[16] = { 1, 2, 3, 4, 5, 6, 8, 10, 12, 14, 16, 20, 24, 28, 32, 40 };

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint16_t be16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }

void ils_init(Ils *s, int8_t *rings, int chl, int chr, volatile uint16_t *custom, int32_t *tab)
{
    uint8_t *b = (uint8_t *)s;
    unsigned i;
    for (i = 0; i < sizeof *s; i++) b[i] = 0;
    s->ring = rings;
    s->chl = (uint8_t)chl;
    s->chr = (uint8_t)chr;
    s->custom = custom;
    s->tab = tab;
    s->vol = 64;
    s->cck4 = 71051 * 4;
    if (tab) {                          /* (only ils_play.s reads it: the same table, for the callers that share one) */
        int st, x;
        for (st = 0; st < 16; st++)
            for (x = 0; x < 256; x++) {
                int hi = (x >> 4) > 7 ? (x >> 4) - 16 : x >> 4, lo = (x & 15) > 7 ? (x & 15) - 16 : x & 15;
                tab[st * 256 + x] = (int32_t)((uint32_t)(uint16_t)(hi * STEP[st]) << 16 | (uint16_t)(lo * STEP[st]));
            }
    }
}

void ils_rate(Ils *s, uint32_t cck4, int ntsc)
{
    s->cck4 = cck4;
    s->ntsc = (uint16_t)(ntsc ? 1 : 0);
}

static void dma(Ils *s, int on)
{
    s->custom[0x96 / 2] = (uint16_t)((on ? 0x8000 : 0) | 1 << s->chl | 1 << s->chr);
}

static void regs(Ils *s, int ch, int8_t *ring)
{
    volatile uint16_t *a = s->custom + (0xa0 + 16 * ch) / 2;
    uint32_t p = (uint32_t)(uintptr_t)ring;
    a[0] = (uint16_t)(p >> 16);
    a[1] = (uint16_t)p;
    a[2] = ILS_RING / 2;
    a[3] = s->per;
    a[4] = s->vol;
}

void ils_volume(Ils *s, int vol)
{
    s->vol = (uint16_t)vol;
    if (s->state == 2) {
        s->custom[(0xa8 + 16 * s->chl) / 2] = (uint16_t)vol;
        s->custom[(0xa8 + 16 * s->chr) / 2] = (uint16_t)vol;
    }
}

void ils_stop(Ils *s)
{
    dma(s, 0);
    s->state = 0;
}

int ils_start(Ils *s, const uint8_t *f, const uint8_t *body)
{
    if (be32(f) != ILS_MAGIC || be16(f + 4) < 1 || be16(f + 4) > 2) return 0;
    if ((be16(f + 6) & ILS_F_4BIT) && !s->tab) return 0;
    *(volatile uint8_t *)&s->state = 0;  /* a fill that comes now leaves it alone */
    s->bits4 = (uint8_t)(be16(f + 6) & ILS_F_4BIT);
    s->mono = (uint16_t)(be16(f + 6) >> 1 & 1);
    dma(s, 0);                          /* Paula's channels off now, on again a whole fill later */
    s->hdr = f;
    s->body = body;
    s->per = be16(f + (s->ntsc ? 10 : 8));
    s->n = be32(f + 12);
    s->loop = be32(f + 16);
    s->pos = 0;
    s->lp = s->lv = s->rp = s->rv = 0;
    s->cstart = s->cend = 0;
    s->ck = -1;
    s->cslot = 0;
    s->pslot = -1;
    s->gen++;
    s->bpf = (uint16_t)(s->cck4 / (4u * s->per));
    *(volatile uint8_t *)&s->state = 4;
    return 1;
}

/* the next piece -> 1 = in hand (cstart, cend, cl, cr), 0 = not read yet */
static int next_piece(Ils *s)
{
    const uint8_t *h = s->hdr, *t, *d;
    int ck = s->ck + 1;
    uint32_t first, blocks;
    if (ck >= be16(h + 32)) ck = (int16_t)be16(h + 34);
    if (ck < 0) return 0;
    t = h + ILS_HEAD + 12 * ck;
    if (s->body) d = s->body + be32(t);
    else {
        IlsSlot *sl = &s->slot[s->cslot];
        if (sl->state != 2 || sl->piece != ck || sl->gen != s->gen) return 0;
        d = sl->data;
        if (s->pslot >= 0) s->slot[s->pslot].state = 0;   /* the piece before is done with */
        s->pslot = s->cslot;
        s->cslot = (int16_t)((s->cslot + 1) & (ILS_NSLOT - 1));
    }
    s->ck = (int16_t)ck;
    first = be32(t + 4);
    blocks = be16(t + 8);
    s->cstart = first * ILS_BLOCK;
    s->cend = (first + blocks) * ILS_BLOCK;
    s->cl = d;
    s->cr = d + blocks * (s->bits4 ? 9 : 16);
    return 1;
}

static void decode(const uint8_t *src, int8_t *out, uint32_t blocks, int16_t *pp, int16_t *pv)
{
    int p = *pp, v = *pv;
    while (blocks--) {
        int f = *src >> 4, st = STEP[*src & 15], k;
        src++;
        for (k = 0; k < 16; k++) {
            int q = k & 1 ? src[k >> 1] & 15 : src[k >> 1] >> 4;
            q = (q > 7 ? q - 16 : q) * st;
            v = f == 0 ? q : f == 1 ? v + q : (v >> 1) + q;
            p += v;
            out[k] = (int8_t)p;
        }
        src += 8;
        out += 16;
    }
    *pp = (int16_t)p;
    *pv = (int16_t)v;
}

/* k bytes of each side (a multiple of 16) from wpos on */
static void write(Ils *s, uint32_t k)
{
    int8_t *L = s->ring, *R = s->ring + ILS_RING;     /* (mono: R is not written) */
    while (k) {
        uint32_t m = ILS_RING - s->wpos, i;
        if (m > k) m = k;
        if (s->pos >= s->n) {
            if ((int32_t)s->loop < 0) {                          /* over: silence, then the channels off */
                for (i = 0; i < m; i++) L[s->wpos + i] = 0;
                if (!s->mono) for (i = 0; i < m; i++) R[s->wpos + i] = 0;
                s->zero = (uint16_t)(s->zero + m);
                goto adv;
            }
            s->pos = s->loop;
            s->lp = (int16_t)be16(s->hdr + 24); s->lv = (int16_t)be16(s->hdr + 26);
            s->rp = (int16_t)be16(s->hdr + 28); s->rv = (int16_t)be16(s->hdr + 30);
        }
        if (s->n - s->pos < m) m = s->n - s->pos;
        if ((s->pos < s->cstart || s->pos >= s->cend) && !next_piece(s)) {
            s->waits++;                                          /* not read yet: the rest of this fill silent, the tune waits */
            for (i = 0; i < k; i++) { L[s->wpos] = 0; if (!s->mono) R[s->wpos] = 0; s->wpos = (uint16_t)((s->wpos + 1) & (ILS_RING - 1)); }
            return;
        }
        if (s->cend - s->pos < m) m = s->cend - s->pos;
        {
            uint32_t o = s->pos - s->cstart;
            if (s->bits4) {
                decode(s->cl + o / 16 * 9, L + s->wpos, m / 16, &s->lp, &s->lv);
                if (!s->mono) decode(s->cr + o / 16 * 9, R + s->wpos, m / 16, &s->rp, &s->rv);
            } else {
                for (i = 0; i < m; i++) L[s->wpos + i] = (int8_t)s->cl[o + i];
                if (!s->mono) for (i = 0; i < m; i++) R[s->wpos + i] = (int8_t)s->cr[o + i];
            }
        }
        s->pos += m;
        s->zero = 0;
    adv:
        s->wpos = (uint16_t)((s->wpos + m) & (ILS_RING - 1));
        k -= m;
    }
}

void ils_fill(Ils *s)
{
    int32_t k;
    if (s->state == 4) { s->state = 1; return; }  /* the channels stay off one whole fill: Paula sees them off */
    if (s->state == 1) {
        s->wpos = s->lead = s->zero = 0;
        s->rem4 = 0;
    } else if (s->state == 2) {
        uint32_t a = s->cck4 + s->rem4, d = 4u * s->per, b = a / d;   /* what Paula played since the last fill */
        s->rem4 = a % d;
        s->lead = (uint16_t)(b >= s->lead ? 0 : s->lead - b);
    } else return;
    k = (int32_t)s->bpf + ILS_SLACK - s->lead;
    if (k > 0) {
        k = (k + 15) & ~15;
        s->lead = (uint16_t)(s->lead + k);
        write(s, (uint32_t)k);
    }
    if (s->state == 1) {
        regs(s, s->chl, s->ring);
        regs(s, s->chr, s->ring + (s->mono ? 0 : ILS_RING));
        dma(s, 1);
        s->state = 2;
    } else if (s->zero >= ILS_RING) {                            /* played out */
        dma(s, 0);
        s->state = 3;
    }
}
