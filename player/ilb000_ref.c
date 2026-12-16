/* The reference of the 68000 player (ilb_play000.s) in C: the sequencer is ilb.c's own (the assembler one must give
 * the same voices, tick for tick); the mixer, the echo and the Paula writes are the assembler's algorithm in integers,
 * so the two agree byte for byte (host/tests/test000.c checks it on a 68000 under vamos). ilarender a500 uses it to
 * render on the PC what an Amiga 500 plays. */
#include <string.h>
#include "ilb000_ref.h"

#define PAL_E100  70937900u
#define NTSC_E100 71590900u

uint32_t m0_va(const M0 *m, const void *p)
{
    const uint8_t *q = (const uint8_t *)p;
    if (q >= m->file && q < m->file + m->fsize) return m->file_va + (uint32_t)(q - m->file);
    if (m->chip && q >= (const uint8_t *)m->chip && q < (const uint8_t *)m->chip + m->chipsz) return m->chip_va + (uint32_t)(q - (const uint8_t *)m->chip);
    return 0;
}

const uint8_t *m0_ptr(const M0 *m, uint32_t va)
{
    if (va >= m->file_va && va - m->file_va < m->fsize) return m->file + (va - m->file_va);
    if (m->chip && va >= m->chip_va && va - m->chip_va < m->chipsz) return (const uint8_t *)m->chip + (va - m->chip_va);
    return 0;
}

/* a 32-bit address for a buffer: itself on the Amiga, a made-up one on a 64-bit PC */
static uint32_t va_of(const void *p, uint32_t alt) { return sizeof(void *) == 4 ? (uint32_t)(uintptr_t)p : alt; }

static void wr16(M0 *m, int off, uint32_t v)
{
    m->hw[off] = (uint8_t)(v >> 8); m->hw[off + 1] = (uint8_t)v;
    if (off == 0x96 && m->ndmalog < 8) m->dmalog[m->ndmalog++] = (uint16_t)v;
}
static void wr32(M0 *m, int off, uint32_t v) { wr16(m, off, v >> 16); wr16(m, off + 2, v & 0xFFFF); }

static void set_timer(M0 *m)
{
    uint32_t b2 = m->p.bpm100 * 2u, hz, t;
    if (b2 >= 5u * 65536u) { m->timer = 200; return; }
    hz = b2 / 5u;
    if (!hz) hz = 5000;
    t = (m->e100 + hz / 2) / hz;
    m->timer = (uint16_t)(t > 65535 ? 65535 : t < 200 ? 200 : t);
}

static void map_channels(M0 *m)
{
    int t, c, big = 0;
    for (t = 0; t < m->tracks; t++) {
        int ch = t & 3;
        if (m->etype) {
            if (!m->p.v[t].dry) ch = (ch == 3) ? 0 : (ch == 2) ? 1 : ch;
            else ch = (ch == 0) ? 3 : (ch == 1) ? 2 : ch;
        }
        m->chlist[ch * 4 + m->chn[ch]++] = (uint8_t)t;
    }
    for (c = 0; c < 4; c++) {
        int mode = 0, x = 0;
        if (m->etype && c < 2) mode = 2;
        else if (m->chn[c] == 1) mode = 1;
        else if (m->chn[c] > 1) mode = 2;
        if (mode == 2) {
            if (m->chn[c] > 2) x = 1;
            if (c < 2 && m->etype) x++;
            m->chx[c] = (uint8_t)x;
            if (x + 1 > big) big = x + 1;
            m->mixmask |= (uint8_t)(1 << c);
        }
        m->chmode[c] = (uint8_t)mode;
    }
    m->shift = (uint8_t)big;
    for (c = 0; c < 4; c++)
        if (m->chmode[c] == 2) {
            int k;
            m->chvol[c] = (uint8_t)(64 >> (big - (1 + m->chx[c])));
            for (k = 0; k < m->chn[c]; k++) m->vx[m->chlist[c * 4 + k]] = m->chx[c];
        }
}

static void echo_init(M0 *m, const uint8_t *s)
{
    uint32_t rate = 3546895u / m->mixper, ms = ((uint32_t)s[34] << 8) | s[35], len;
    int i;
    len = rate * (ms ? ms : 1) / 1000u;
    m->elen = len ? len : 1;
    for (i = 0; i < 256; i++) {
        int d = (int8_t)i;
        if (m->etype == 3) {
            int32_t e = (d * (int8_t)s[38]) >> 7, a = (e * (int32_t)s[36]) >> 7, b = (e * (int8_t)s[37]) >> 7;
            m->t1[i] = (int8_t)(a > 127 ? 127 : a < -128 ? -128 : a);
            m->t2[i] = (int8_t)(b > 127 ? 127 : b < -128 ? -128 : b);
        } else {
            int sh = s[33] < 1 ? 1 : s[33] > 9 ? 9 : s[33];
            m->t1[i] = m->t2[i] = (int8_t)(d >> sh);
        }
    }
}

int m0_init(M0 *m, const uint8_t *file, uint32_t size, int song, int flags, int mixper)
{
    const uint8_t *s;
    int n;
    memset(m, 0, sizeof *m);
    n = ilb_open(&m->p, file, size);
    if (!n || song >= n || !ilb_start(&m->p, song, flags & 1, 0)) return 0;
    s = m->p.song;
    if (s[4] > M0_TRACKS) return 0;
    m->tracks = s[4];
    m->silent = file + size - 2;
    m->file = file; m->fsize = size; m->file_va = va_of(file, 0x00100000u);
    m->e100 = (flags & 2) ? NTSC_E100 : PAL_E100;
    set_timer(m);
    m->mixper = (uint16_t)((flags & 8) ? mixper : s[25] * 2);
    if (m->mixper < 124) m->mixper = 322;
    m->ringlen = (uint16_t)(((327675u / m->mixper + 2) * 2 + 1) & ~1u);
    if (!(flags & 4) && s[32] >= 1 && s[32] <= 3) { m->etype = s[32]; echo_init(m, s); }
    map_channels(m);
    return n;
}

void m0_mem(const M0 *m, uint32_t *chip, uint32_t *other)
{
    int c, k = 0;
    for (c = 0; c < 4; c++) if (m->mixmask & (1 << c)) k++;
    *chip = (uint32_t)k * m->ringlen;
    *other = k ? 65u * 256u + (m->etype ? 2 * m->elen : 0) : 0;
}

void m0_buffers(M0 *m, int8_t *chip, int8_t *other)
{
    int c, r, i;
    if (!m->mixmask) return;
    { uint32_t ch, ot; m0_mem(m, &ch, &ot); m->chip = chip; m->chipsz = ch; m->chip_va = va_of(chip, 0x01000000u); }
    for (c = 0; c < 4; c++)
        if (m->mixmask & (1 << c)) { m->ring[c] = chip; memset(chip, 0, m->ringlen); chip += m->ringlen; }
    m->voltab = other;
    for (r = 0; r < 65; r++) for (i = 0; i < 256; i++) other[r * 256 + i] = (int8_t)(((int8_t)i * r) >> 7);
    if (m->etype) { m->eline = other + 65 * 256; memset(m->eline, 0, 2 * m->elen); }
    m->wpos = 0;
}

/* ---- the mixer, as the assembler does it ---- */
static uint16_t until_end(const M0 *m, const IlbVoice *v, int vi, uint16_t n)
{
    uint32_t vfrac = v->frac & 0xFFFF;
    uint32_t rem = (uint32_t)(v->llen ? v->lstart + v->llen : v->len) - v->pos, num, div, q;
    uint32_t whole = m->step[vi] >> 16;
    if (rem >= (whole + 1) * n) return n;
    if (!whole) { num = (rem << 16) - vfrac; div = m->step[vi] & 0xFFFF; }
    else { num = (rem << 8) - ((vfrac + 255) >> 8); div = ((m->step[vi] + 255) >> 8) & 0xFFFF; }  /* rounded up: never past the end */
    num += div - 1;
    q = num / div;
    if (q > 65535 || q >= n) return n;
    return (uint16_t)(q ? q : 1);
}

static uint32_t vend(const IlbVoice *v) { return v->llen ? v->lstart + v->llen : v->len; }

static void wrap(M0 *m, IlbVoice *v)
{
    if (v->swap) {
        uint32_t over = v->pos - vend(v);
        if (!ilb_take_swap(&m->p, v)) { v->smp = 0; return; }
        while (over >= v->llen) over -= v->llen;
        v->pos = v->lstart + over;
        return;
    }
    if (!v->llen) { v->smp = 0; return; }
    do v->pos -= v->llen; while (v->pos >= vend(v));
}

static void mix_one(M0 *m, int vi, int8_t *dst, uint16_t n, int add)
{
    IlbVoice *v = &m->p.v[vi];
    while (n) {
        uint16_t k, idx = 0, frac, sint = (uint16_t)(m->step[vi] >> 16), sfrac = (uint16_t)m->step[vi];
        const int8_t *base, *row = m->row[vi];
        if (!v->smp) { if (!add) memset(dst, 0, n); return; }
        if (v->pos >= vend(v)) { wrap(m, v); continue; }
        k = until_end(m, v, vi, n);
        n = (uint16_t)(n - k);
        base = v->smp + v->pos;
        frac = (uint16_t)v->frac;
        while (k--) {
            int8_t s = row[(uint8_t)base[(int16_t)idx]];
            uint32_t f = (uint32_t)frac + sfrac;
            if (add) *dst = (int8_t)(*dst + s); else *dst = s;
            dst++;
            idx = (uint16_t)(idx + sint + (f >> 16));
            frac = (uint16_t)f;
        }
        v->pos += idx;
        v->frac = frac;
        if (v->pos >= vend(v)) wrap(m, v);
    }
}

static void mix_pair(M0 *m, int a, int b, int8_t *dst, uint16_t n)
{
    IlbVoice *va = &m->p.v[a], *vb = &m->p.v[b];
    while (n) {
        uint16_t k, ka, ia = 0, ib = 0, fa, fb;
        const int8_t *ba, *bb;
        if (!va->smp) { mix_one(m, b, dst, n, 0); return; }
        if (!vb->smp) { mix_one(m, a, dst, n, 0); return; }
        if (va->pos >= vend(va)) { wrap(m, va); continue; }
        if (vb->pos >= vend(vb)) { wrap(m, vb); continue; }
        k = until_end(m, vb, b, n);
        ka = until_end(m, va, a, n);
        if (ka < k) k = ka;
        n = (uint16_t)(n - k);
        ba = va->smp + va->pos; bb = vb->smp + vb->pos;
        fa = (uint16_t)va->frac; fb = (uint16_t)vb->frac;
        while (k--) {
            int8_t s = m->row[a][(uint8_t)ba[(int16_t)ia]];
            uint32_t f = (uint32_t)fa + (uint16_t)m->step[a];
            ia = (uint16_t)(ia + (m->step[a] >> 16) + (f >> 16)); fa = (uint16_t)f;
            s = (int8_t)(s + m->row[b][(uint8_t)bb[(int16_t)ib]]);
            f = (uint32_t)fb + (uint16_t)m->step[b];
            ib = (uint16_t)(ib + (m->step[b] >> 16) + (f >> 16)); fb = (uint16_t)f;
            *dst++ = s;
        }
        va->pos += ia; va->frac = fa;
        vb->pos += ib; vb->frac = fb;
        if (va->pos >= vend(va)) wrap(m, va);      /* at once, as mix_one does */
        if (vb->pos >= vend(vb)) wrap(m, vb);
    }
}

static void mix_channel(M0 *m, int c, int8_t *dst, uint16_t n)
{
    int list[4], k = 0, i;
    if (!n) return;
    for (i = 0; i < m->chn[c]; i++) { int t = m->chlist[c * 4 + i]; if (m->p.v[t].smp) list[k++] = t; }
    if (!k) { memset(dst, 0, n); return; }
    if (k >= 2) { mix_pair(m, list[0], list[1], dst, n); i = 2; }
    else { mix_one(m, list[0], dst, n, 0); i = 1; }
    for (; i < k; i++) mix_one(m, list[i], dst, n, 1);
}

static int8_t sat(int x) { return (int8_t)(x > 127 ? 127 : x < -128 ? -128 : x); }

static void echo_block(M0 *m)
{
    int8_t *l = m->eline, *r = m->eline + m->elen, *rl = m->ring[0], *rr = m->ring[1];
    uint32_t e = m->epos;
    uint16_t w = m->wpos, i;
    for (i = 0; i < m->spt; i++) {
        uint8_t dl = (uint8_t)l[e], dr = (uint8_t)r[e];
        int8_t xl = rl[w], xr = rr[w], yl, yr;
        if (m->etype == 2) { uint8_t t = dl; dl = dr; dr = t; }
        yl = sat(xl + m->t1[dl]);
        rl[w] = yl;
        l[e] = m->etype == 3 ? sat(xl + m->t2[dl]) : yl;
        yr = sat(xr + m->t1[dr]);
        rr[w] = yr;
        r[e] = m->etype == 3 ? sat(xr + m->t2[dr]) : yr;
        if (++e >= m->elen) e = 0;
        if (++w >= m->ringlen) w = 0;
    }
    m->epos = e;
}

uint16_t m0_tick(M0 *m)
{
    int t, c;
    uint32_t cc;
    ilb_tick(&m->p);
    set_timer(m);
    cc = (uint32_t)m->timer * 5 + m->ccacc;
    m->spt = (uint16_t)(cc / m->mixper);
    m->ccacc = cc % m->mixper;
    if (!m->mixmask || !m->voltab) return m->timer;
    for (t = 0; t < m->tracks; t++) {
        IlbVoice *v = &m->p.v[t];
        uint32_t vv;
        if ((uint16_t)v->period != m->lastper[t]) {
            uint16_t d = (uint16_t)v->period;
            m->lastper[t] = d;
            m->step[t] = ((uint32_t)m->mixper << 16) / (d ? d : 1);
        }
        vv = ((uint32_t)v->vout * v->tvol * m->p.master) >> 12;
        m->row[t] = m->voltab + ((vv >> m->vx[t]) << 8);
    }
    for (c = 0; c < 4; c++) {
        uint16_t room;
        if (!(m->mixmask & (1 << c))) continue;
        room = (uint16_t)(m->ringlen - m->wpos);
        if (m->spt > room) { mix_channel(m, c, m->ring[c] + m->wpos, room); mix_channel(m, c, m->ring[c], (uint16_t)(m->spt - room)); }
        else mix_channel(m, c, m->ring[c] + m->wpos, m->spt);
    }
    if (m->etype) echo_block(m);
    m->wpos = (uint16_t)(m->wpos + m->spt);
    if (m->wpos >= m->ringlen) m->wpos = (uint16_t)(m->wpos - m->ringlen);
    return m->timer;
}

/* ---- the hardware channels ---- */
static IlbVoice *chv(M0 *m, int c) { return &m->p.v[m->chlist[c * 4]]; }

static void hw_chan(M0 *m, int c, uint32_t *started)
{
    IlbVoice *v = chv(m, c);
    int off = 0xA0 + c * 16;
    int32_t per = v->period;
    uint32_t vol = 0;
    if (per < 113) per = 113;
    if (per > 65535) per = 65535;
    if (v->trig) m->stper[c] = (uint16_t)per;               /* a short period until the DMA is on again: the old sound goes sooner */
    wr16(m, off + 6, v->trig ? 124u : (uint32_t)per);
    if (v->smp) vol = (((uint32_t)v->vout * v->tvol * m->p.master) >> 12) >> m->shift;
    wr16(m, off + 8, vol);
    if (v->trig) {
        uint32_t start, words;
        v->trig = 0;
        if (!v->smp) return;
        start = v->pos & ~1u;
        wr32(m, off, m0_va(m, v->smp + start));
        words = (vend(v) - start) >> 1;
        wr16(m, off + 4, words ? words : 1);
        *started |= 1u << c;
        if (v->llen) { m->lplen[c] = (uint16_t)(v->llen >> 1); m->lploc[c] = m0_va(m, v->smp + v->lstart); }
        else { m->lplen[c] = 1; m->lploc[c] = m0_va(m, m->silent); }
    } else if (v->swap && v->smp) {                         /* another sound follows: Paula takes it at the end of the loop */
        int on = ilb_take_swap(&m->p, v);
        wr32(m, off, on ? m0_va(m, v->smp + v->lstart) : m0_va(m, m->silent));
        wr16(m, off + 4, on ? v->llen >> 1 : 1);
    } else if (v->moved && v->smp) {                        /* a moving loop: the next window, when this one ends */
        wr32(m, off, m0_va(m, v->smp + v->lstart));
    }
}

uint32_t m0_hw(M0 *m)
{
    uint32_t mask = 0, started = 0;
    int c, t;
    for (c = 0; c < 4; c++) if (m->chmode[c] == 1 && chv(m, c)->trig) mask |= 1u << c;
    mask &= ~(m->lent & 15u);                               /* a lent channel starts nothing; one that came back does */
    m->lent &= (uint8_t)~(mask << 4);
    if (mask) wr16(m, 0x96, mask);
    for (c = 0; c < 4; c++) if (m->chmode[c] == 1 && !((m->lent | m->lent >> 4) & (1 << c))) hw_chan(m, c, &started);
    m->dmaon = (uint8_t)started;
    for (t = 0; t < M0_TRACKS; t++) m->p.v[t].trig = 0;
    return started;
}

void m0_lend(M0 *m, int mask)
{
    mask &= 15 & ~m->mixmask;
    m->lent = (uint8_t)((m->lent & 0xF0) | mask | mask << 4);
    m->dmaon &= (uint8_t)~mask;
}

void m0_dmaon(M0 *m)
{
    int c;
    if (!m->dmaon) return;
    for (c = 0; c < 4; c++) if (m->dmaon & (1 << c)) wr16(m, 0xA6 + c * 16, m->stper[c]);
    wr16(m, 0x96, 0x8200u | m->dmaon);
}

void m0_setloop(M0 *m)
{
    int c;
    if (!m->dmaon) return;
    for (c = 0; c < 4; c++)
        if (m->dmaon & (1 << c)) { wr16(m, 0xA0 + c * 16 + 4, m->lplen[c]); wr32(m, 0xA0 + c * 16, m->lploc[c]); }
    m->dmaon = 0;
}

uint32_t m0_hwstart(M0 *m, const uint32_t *ring_addr)
{
    int c;
    wr16(m, 0x96, 15u & ~m->lent);
    for (c = 0; c < 4; c++)
        if (m->mixmask & (1 << c)) {
            int off = 0xA0 + c * 16;
            wr32(m, off, ring_addr ? ring_addr[c] : m0_va(m, m->ring[c]));
            wr16(m, off + 4, m->ringlen >> 1u);
            wr16(m, off + 6, m->mixper);
            wr16(m, off + 8, m->chvol[c]);
        }
    if (m->mixmask) wr16(m, 0x96, 0x8200u | m->mixmask);
    return m0_hw(m);
}
