/*
 * IlaMED - C64 SID music files (PSID): header and a small C64 to run them (see psid.h).
 *
 * The C64 here is what a PSID player needs (HVSC DOCUMENTS/SID_file_format.txt, "The SID file
 * environment"): 64 KB of RAM under the I/O area, the processor port at $01, the CIA 1 timer A
 * latch, the VIC raster counter, the SID registers. There are no ROMs: a call into a ROM area the
 * banking shows comes back as a RTS, and the KERNAL's interrupt exits ($EA31, $EA81, $FEBC) are
 * done here (pull Y, X, A, then RTI), so that a tune with play address 0, which installs its own
 * interrupt routine, runs as on a C64.
 *
 * License: GPL-2.0-or-later
 */
#include "psid.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

/* ------------------------------------------------------------------ the header */

static uint16_t be16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }
static uint32_t be32(const uint8_t *p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }

int psid_probe(const uint8_t *d, uint32_t n)
{
    return n >= 0x76 && (!memcmp(d, "PSID", 4) || !memcmp(d, "RSID", 4));
}

static void copy_str(char *to, const uint8_t *from)
{
    int i;
    for (i = 0; i < 32 && from[i]; i++) to[i] = (char)from[i];
    to[i] = 0;
}

static int valid_sid_addr(uint8_t x)
{
    return !(x & 1) && ((x >= 0x42 && x <= 0x7f) || (x >= 0xe0 && x <= 0xfe));
}

int psid_header(const uint8_t *d, uint32_t n, PsidHeader *h, char *err, int errlen)
{
    uint32_t off;
    memset(h, 0, sizeof *h);
    if (!psid_probe(d, n)) { snprintf(err, (size_t)errlen, "Not a SID file"); return 0; }
    h->rsid = d[0] == 'R';
    h->version = be16(d + 4);
    off = be16(d + 6);
    h->load = be16(d + 8);
    h->init = be16(d + 10);
    h->play = be16(d + 12);
    h->songs = be16(d + 14);
    h->start = be16(d + 16);
    h->speed = be32(d + 18);
    copy_str(h->name, d + 0x16);
    copy_str(h->author, d + 0x36);
    copy_str(h->released, d + 0x56);
    if (h->version < 1 || h->version > 4 || off < 0x76 || off >= n) { snprintf(err, (size_t)errlen, "Damaged SID header"); return 0; }
    if (h->version >= 2 && n >= 0x7c) {
        h->flags = be16(d + 0x76);
        if (valid_sid_addr(d[0x7a]) && h->version >= 3) h->sid_addr[1] = (uint16_t)(0xD000 | (d[0x7a] << 4));
        if (valid_sid_addr(d[0x7b]) && h->version >= 4 && d[0x7b] != d[0x7a]) h->sid_addr[2] = (uint16_t)(0xD000 | (d[0x7b] << 4));
    }
    h->sid_addr[0] = 0xD400;
    h->nsid = 1;
    if (h->sid_addr[1]) h->nsid = 2;
    if (h->sid_addr[2]) { if (h->nsid == 1) { h->sid_addr[1] = h->sid_addr[2]; h->sid_addr[2] = 0; } h->nsid++; }
    h->ntsc = ((h->flags >> 2) & 3) == 2;
    {
        int m0 = (h->flags >> 4) & 3, m1 = (h->flags >> 6) & 3, m2 = (h->flags >> 8) & 3;
        h->model[0] = m0 == 2 ? 8580 : 6581;
        h->model[1] = m1 ? (m1 == 2 ? 8580 : 6581) : h->model[0];
        h->model[2] = m2 ? (m2 == 2 ? 8580 : 6581) : h->model[0];
    }
    h->data = d + off;
    h->data_len = n - off;
    if (!h->load) {
        if (h->data_len < 2) { snprintf(err, (size_t)errlen, "Damaged SID file (no data)"); return 0; }
        h->load = (uint16_t)(h->data[0] | (h->data[1] << 8));
        h->data += 2; h->data_len -= 2;
    }
    if (!h->init) h->init = h->load;
    if (h->songs < 1) h->songs = 1;
    if (h->songs > 256) h->songs = 256;
    if (h->start < 1 || h->start > h->songs) h->start = 1;
    if (h->flags & 1) { snprintf(err, (size_t)errlen, "Compute!'s Sidplayer MUS data: not supported"); return 0; }
    return 1;
}

uint32_t psid_clock(const PsidHeader *h) { return h->ntsc ? PSID_NTSC_CLOCK : PSID_PAL_CLOCK; }

int psid_song_cia(const PsidHeader *h, int song)
{
    int b = song - 1;
    if (b > 31) b = h->version == 1 || (h->flags & 2) ? b % 32 : 31;     /* PlaySID's way, or the last bit */
    return (h->speed >> b) & 1;
}

/* ------------------------------------------------------------------ the C64 */

enum { FC = 1, FZ = 2, FI = 4, FD = 8, FB = 16, FU = 32, FV = 64, FN = 128 };

typedef struct {
    uint8_t   ram[65536];
    uint8_t   io[4096];
    uint16_t  pc;
    uint8_t   a, x, y, s, p;
    uint64_t  cyc;
    const PsidHeader *h;
    uint32_t  line_cyc, lines;
    uint16_t  cia_latch;
    int       cia_mode;     /* the song is timed by CIA 1 */
    uint8_t   cia_icr;      /* CIA 1 interrupts enabled ($DC0D) */
    int       cia_icr_set;  /* the tune wrote $DC0D */
    struct {                /* voice 3 of the first SID, for $D41B and $D41C (tunes read them for noise and modulation) */
        uint32_t freq, acc, lfsr;
        uint16_t pw;
        uint8_t  ctrl, ad, sr;
        uint64_t t;         /* the cycle acc and env are at */
        int      env, state, expo_cnt;  /* envelope: 0 attack, 1 decay/sustain, 2 release */
        uint32_t rate_cnt;
    } v3;
    PsidWrite w;
    void     *ud;
    PsidStats *st;
    int       done;         /* the call came back */
    int       call_sp;
} C64;

static int io_on(const C64 *c) { uint8_t p = c->ram[1]; return (p & 3) && (p & 4); }
static int kernal_on(const C64 *c) { return (c->ram[1] & 2) != 0; }
static int basic_on(const C64 *c) { return (c->ram[1] & 3) == 3; }

static uint32_t raster(const C64 *c) { return (uint32_t)((c->cyc / c->line_cyc) % c->lines); }

/* ---- voice 3: oscillator and envelope, brought up to the current cycle when they are read or written */

static const uint16_t env_rate[16] = { 9, 32, 63, 95, 149, 220, 267, 313, 392, 977, 1954, 3126, 3907, 11720, 19532, 31251 };

static void v3_lfsr(C64 *c, uint64_t steps)
{
    if (steps > 65536) steps = 65536;
    while (steps--) {
        uint32_t b = ((c->v3.lfsr >> 22) ^ (c->v3.lfsr >> 17)) & 1;
        c->v3.lfsr = ((c->v3.lfsr << 1) | b) & 0x7fffff;
    }
}

static void v3_env(C64 *c, uint64_t dt)
{
    while (dt) {
        int st = c->v3.state;
        uint32_t period = env_rate[st == 0 ? c->v3.ad >> 4 : st == 1 ? c->v3.ad & 15 : c->v3.sr & 15];
        uint32_t need = period - c->v3.rate_cnt;
        if (st == 1 && c->v3.env == (c->v3.sr >> 4) * 0x11) { c->v3.rate_cnt = 0; return; }   /* sustain: no change */
        if (st != 0 && c->v3.env == 0) { c->v3.rate_cnt = 0; return; }
        if (dt < need) { c->v3.rate_cnt += (uint32_t)dt; return; }
        dt -= need; c->v3.rate_cnt = 0;
        if (st == 0) {
            if (++c->v3.env >= 0xff) { c->v3.env = 0xff; c->v3.state = 1; }
        } else {
            int e = c->v3.env, div = e > 93 ? 1 : e > 54 ? 2 : e > 26 ? 4 : e > 14 ? 8 : e > 6 ? 16 : 30;
            if (++c->v3.expo_cnt >= div) { c->v3.expo_cnt = 0; c->v3.env--; }
        }
    }
}

static void v3_update(C64 *c)
{
    uint64_t dt = c->cyc - c->v3.t;
    c->v3.t = c->cyc;
    if (!dt) return;
    if (!(c->v3.ctrl & 8)) {                               /* the test bit holds the oscillator */
        uint64_t a0 = c->v3.acc, a1 = a0 + (uint64_t)c->v3.freq * dt;
        if (c->v3.ctrl & 0x80) {                           /* noise: the shift register moves when bit 19 rises */
            uint64_t e = ((a1 + 0x80000) >> 20) - ((a0 + 0x80000) >> 20);
            v3_lfsr(c, e);
        }
        c->v3.acc = (uint32_t)(a1 & 0xffffff);
    }
    v3_env(c, dt);
}

static uint8_t v3_osc(C64 *c)
{
    uint32_t acc = c->v3.acc, out = 0xff, l = c->v3.lfsr;
    uint8_t w = c->v3.ctrl >> 4;
    if (!w) return 0;
    if (w & 1) out &= (((acc & 0x800000) ? ~acc : acc) >> 15) & 0xff;
    if (w & 2) out &= acc >> 16;
    if (w & 4) out &= ((c->v3.ctrl & 8) || (acc >> 12) >= c->v3.pw) ? 0xff : 0;
    if (w & 8) out &= ((l >> 13) & 0x80) | ((l >> 12) & 0x40) | ((l >> 9) & 0x20) | ((l >> 7) & 0x10) |
                      ((l >> 6) & 0x08) | ((l >> 3) & 0x04) | ((l >> 1) & 0x02) | (l & 0x01);
    return (uint8_t)out;
}

static void v3_write(C64 *c, int r, uint8_t v)
{
    v3_update(c);
    switch (r) {
    case 0x0e: c->v3.freq = (c->v3.freq & 0xff00) | v; break;
    case 0x0f: c->v3.freq = (c->v3.freq & 0x00ff) | ((uint32_t)v << 8); break;
    case 0x10: c->v3.pw = (uint16_t)((c->v3.pw & 0xf00) | v); break;
    case 0x11: c->v3.pw = (uint16_t)((c->v3.pw & 0x0ff) | ((v & 15) << 8)); break;
    case 0x12:
        if ((v & 1) && !(c->v3.ctrl & 1)) { c->v3.state = 0; c->v3.rate_cnt = 0; }
        else if (!(v & 1) && (c->v3.ctrl & 1)) c->v3.state = 2;
        if (v & 8) { c->v3.acc = 0; c->v3.lfsr = 0x7ffff8; }
        c->v3.ctrl = v;
        break;
    case 0x13: c->v3.ad = v; break;
    case 0x14: c->v3.sr = v; break;
    default: break;
    }
}

static uint8_t io_rd(C64 *c, uint16_t a)
{
    uint16_t o = (uint16_t)(a - 0xD000);
    if (a >= 0xD400 && a < 0xD800) {                       /* SID: only the read registers answer */
        int r = a & 0x1f;
        if (r == 0x1b) { v3_update(c); return v3_osc(c); }
        if (r == 0x1c) { v3_update(c); return (uint8_t)c->v3.env; }
        if (r == 0x19 || r == 0x1a) return 0xff;            /* the paddles, not connected */
        return 0;
    }
    switch (o) {
    case 0x011: return (uint8_t)((c->io[0x11] & 0x7f) | ((raster(c) >> 1) & 0x80));
    case 0x012: return (uint8_t)raster(c);
    case 0x019: return (uint8_t)(0x70 | (c->cia_mode ? 0 : 0x81));
    case 0xC04: case 0xC05: {
        uint32_t t = c->cia_latch - (uint32_t)(c->cyc % ((uint32_t)c->cia_latch + 1));
        return (uint8_t)(o == 0xC04 ? t : t >> 8);
    }
    case 0xC0D: return (uint8_t)(c->cia_mode ? 0x81 : 0);
    default: return c->io[o];
    }
}

static void io_wr(C64 *c, uint16_t a, uint8_t v)
{
    uint16_t o = (uint16_t)(a - 0xD000);
    int k;
    for (k = 1; k < c->h->nsid; k++)
        if ((a & 0xffe0) == c->h->sid_addr[k]) { if ((a & 0x1f) <= 0x18 && c->w) c->w(c->ud, c->cyc, k, a & 0x1f, v); c->io[o] = v; return; }
    if (a >= 0xD400 && a < 0xD800) {
        if ((a & 0x1f) <= 0x18 && c->w) c->w(c->ud, c->cyc, 0, a & 0x1f, v);
        if ((a & 0x1f) >= 0x0e && (a & 0x1f) <= 0x14) v3_write(c, a & 0x1f, v);
    } else if (o == 0xC04) c->cia_latch = (uint16_t)((c->cia_latch & 0xff00) | v);
    else if (o == 0xC05) c->cia_latch = (uint16_t)((c->cia_latch & 0x00ff) | (v << 8));
    else if (o == 0xC0D) {
        c->cia_icr = (uint8_t)(v & 0x80 ? c->cia_icr | (v & 0x1f) : c->cia_icr & ~(v & 0x1f));
        c->cia_icr_set = 1;
    }
    c->io[o] = v;
}

static uint8_t rd(C64 *c, uint16_t a)
{
    if (a >= 0xD000 && a < 0xE000 && io_on(c)) return io_rd(c, a);
    return c->ram[a];
}

static void wr(C64 *c, uint16_t a, uint8_t v)
{
    if (a >= 0xD000 && a < 0xE000 && io_on(c)) io_wr(c, a, v);
    else c->ram[a] = v;
}

static void push(C64 *c, uint8_t v) { c->ram[0x100 | c->s] = v; c->s--; }
static uint8_t pull(C64 *c) { c->s++; return c->ram[0x100 | c->s]; }

static void setnz(C64 *c, uint8_t v) { c->p = (uint8_t)((c->p & ~(FN | FZ)) | (v & FN) | (v ? 0 : FZ)); }

static void adc(C64 *c, uint8_t v)
{
    unsigned cin = c->p & FC;
    if (c->p & FD) {                                       /* NMOS decimal: N, V, Z as the 6510 sets them */
        unsigned al = (c->a & 15) + (v & 15) + cin, ah, bin = (unsigned)c->a + v + cin;
        if (al > 9) al += 6;
        ah = (unsigned)(c->a >> 4) + (v >> 4) + (al > 15);
        c->p &= (uint8_t)~(FN | FZ | FV | FC);
        if (!(bin & 0xff)) c->p |= FZ;
        if (ah & 8) c->p |= FN;
        if (~(c->a ^ v) & (c->a ^ (ah << 4)) & 0x80) c->p |= FV;
        if (ah > 9) ah += 6;
        if (ah > 15) c->p |= FC;
        c->a = (uint8_t)((ah << 4) | (al & 15));
    } else {
        unsigned r = (unsigned)c->a + v + cin;
        c->p &= (uint8_t)~(FV | FC);
        if (~(c->a ^ v) & (c->a ^ r) & 0x80) c->p |= FV;
        if (r > 0xff) c->p |= FC;
        c->a = (uint8_t)r;
        setnz(c, c->a);
    }
}

static void sbc(C64 *c, uint8_t v)
{
    unsigned bor = (c->p & FC) ? 0 : 1, r = (unsigned)c->a - v - bor;
    uint8_t a0 = c->a;
    c->p &= (uint8_t)~(FV | FC);
    if ((a0 ^ v) & (a0 ^ r) & 0x80) c->p |= FV;
    if (r < 0x100) c->p |= FC;
    setnz(c, (uint8_t)r);
    if (c->p & FD) {
        int al = (a0 & 15) - (v & 15) - (int)bor, ah = (a0 >> 4) - (v >> 4);
        if (al < 0) { al -= 6; ah--; }
        if (ah < 0) ah -= 6;
        c->a = (uint8_t)((ah << 4) | (al & 15));
    } else c->a = (uint8_t)r;
}

static void cmp(C64 *c, uint8_t r, uint8_t v)
{
    c->p = (uint8_t)((c->p & ~FC) | (r >= v ? FC : 0));
    setnz(c, (uint8_t)(r - v));
}

static uint8_t asl(C64 *c, uint8_t v) { c->p = (uint8_t)((c->p & ~FC) | (v >> 7)); v = (uint8_t)(v << 1); setnz(c, v); return v; }
static uint8_t lsr(C64 *c, uint8_t v) { c->p = (uint8_t)((c->p & ~FC) | (v & 1)); v >>= 1; setnz(c, v); return v; }
static uint8_t rol(C64 *c, uint8_t v) { uint8_t o = (uint8_t)((v << 1) | (c->p & FC)); c->p = (uint8_t)((c->p & ~FC) | (v >> 7)); setnz(c, o); return o; }
static uint8_t ror(C64 *c, uint8_t v) { uint8_t o = (uint8_t)((v >> 1) | ((c->p & FC) << 7)); c->p = (uint8_t)((c->p & ~FC) | (v & 1)); setnz(c, o); return o; }

static const uint8_t cyc_tab[256] = {
    7,6,2,8,3,3,5,5,3,2,2,2,4,4,6,6, 2,5,2,8,4,4,6,6,2,4,2,7,4,4,7,7,
    6,6,2,8,3,3,5,5,4,2,2,2,4,4,6,6, 2,5,2,8,4,4,6,6,2,4,2,7,4,4,7,7,
    6,6,2,8,3,3,5,5,3,2,2,2,3,4,6,6, 2,5,2,8,4,4,6,6,2,4,2,7,4,4,7,7,
    6,6,2,8,3,3,5,5,4,2,2,2,5,4,6,6, 2,5,2,8,4,4,6,6,2,4,2,7,4,4,7,7,
    2,6,2,6,3,3,3,3,2,2,2,2,4,4,4,4, 2,6,2,6,4,4,4,4,2,5,2,5,5,5,5,5,
    2,6,2,6,3,3,3,3,2,2,2,2,4,4,4,4, 2,5,2,5,4,4,4,4,2,4,2,4,4,4,4,4,
    2,6,2,8,3,3,5,5,2,2,2,2,4,4,6,6, 2,5,2,8,4,4,6,6,2,4,2,7,4,4,7,7,
    2,6,2,8,3,3,5,5,2,2,2,2,4,4,6,6, 2,5,2,8,4,4,6,6,2,4,2,7,4,4,7,7
};

/* addressing modes */
enum { M_IMP, M_IMM, M_ZP, M_ZPX, M_ZPY, M_ABS, M_ABX, M_ABY, M_IZX, M_IZY };

static uint16_t ea(C64 *c, int mode, int rmw)
{
    uint16_t b, r;
    uint8_t z;
    switch (mode) {
    case M_IMM: return c->pc++;
    case M_ZP: return rd(c, c->pc++);
    case M_ZPX: return (uint8_t)(rd(c, c->pc++) + c->x);
    case M_ZPY: return (uint8_t)(rd(c, c->pc++) + c->y);
    case M_ABS: b = rd(c, c->pc); b |= (uint16_t)(rd(c, (uint16_t)(c->pc + 1)) << 8); c->pc += 2; return b;
    case M_ABX: case M_ABY:
        b = rd(c, c->pc); b |= (uint16_t)(rd(c, (uint16_t)(c->pc + 1)) << 8); c->pc += 2;
        r = (uint16_t)(b + (mode == M_ABX ? c->x : c->y));
        if (!rmw && (r ^ b) & 0xff00) c->cyc++;
        return r;
    case M_IZX: z = (uint8_t)(rd(c, c->pc++) + c->x); return (uint16_t)(c->ram[z] | (c->ram[(uint8_t)(z + 1)] << 8));
    case M_IZY:
        z = rd(c, c->pc++);
        b = (uint16_t)(c->ram[z] | (c->ram[(uint8_t)(z + 1)] << 8));
        r = (uint16_t)(b + c->y);
        if (!rmw && (r ^ b) & 0xff00) c->cyc++;
        return r;
    default: return 0;
    }
}

/* the mode of the opcode groups cc = 01 and cc = 11 (bbb) */
static const uint8_t mode01[8] = { M_IZX, M_ZP, M_IMM, M_ABS, M_IZY, M_ZPX, M_ABY, M_ABX };

static void branch(C64 *c, int take)
{
    int8_t d = (int8_t)rd(c, c->pc++);
    if (take) {
        uint16_t t = (uint16_t)(c->pc + d);
        c->cyc += ((t ^ c->pc) & 0xff00) ? 2 : 1;
        c->pc = t;
    }
}

static void rti(C64 *c)
{
    c->p = (uint8_t)((pull(c) & ~FB) | FU);
    c->pc = pull(c);
    c->pc |= (uint16_t)(pull(c) << 8);
    if (c->s == (uint8_t)c->call_sp) c->done = 1;
}

static void rts(C64 *c)
{
    c->pc = pull(c);
    c->pc |= (uint16_t)(pull(c) << 8);
    c->pc++;
    if (c->s == (uint8_t)c->call_sp) c->done = 1;
}

static void step(C64 *c)
{
    uint8_t op, v, cc, bbb, aaa;
    uint16_t a;
    /* the ROMs the banking shows: the KERNAL interrupt exits, else a RTS */
    if ((c->pc >= 0xE000 && kernal_on(c)) || (c->pc >= 0xA000 && c->pc < 0xC000 && basic_on(c))) {
        if (c->pc == 0xEA31 || c->pc == 0xEA81 || c->pc == 0xFEBC || c->pc == 0xEA7E) {
            c->y = pull(c); c->x = pull(c); c->a = pull(c);
            rti(c);
        } else {
            if (c->st) c->st->rom_calls++;
            rts(c);
        }
        c->cyc += 6;
        return;
    }
    op = rd(c, c->pc++);
    c->cyc += cyc_tab[op];
    cc = op & 3; bbb = (op >> 2) & 7; aaa = op >> 5;
    switch (op) {                                          /* the irregular ones first */
    case 0x00: c->done = 1; if (c->st) c->st->bad_ops++; return;           /* BRK: the call is over */
    case 0x20: a = ea(c, M_ABS, 0); c->pc--; push(c, (uint8_t)(c->pc >> 8)); push(c, (uint8_t)c->pc); c->pc = a; return;
    case 0x40: rti(c); return;
    case 0x60: rts(c); return;
    case 0x4C: c->pc = ea(c, M_ABS, 0); return;
    case 0x6C: { uint16_t p = ea(c, M_ABS, 0); c->pc = (uint16_t)(rd(c, p) | (rd(c, (uint16_t)((p & 0xff00) | ((p + 1) & 0xff))) << 8)); return; }
    case 0x08: push(c, (uint8_t)(c->p | FB | FU)); return;
    case 0x28: c->p = (uint8_t)((pull(c) & ~FB) | FU); return;
    case 0x48: push(c, c->a); return;
    case 0x68: c->a = pull(c); setnz(c, c->a); return;
    case 0x10: branch(c, !(c->p & FN)); return;
    case 0x30: branch(c, (c->p & FN) != 0); return;
    case 0x50: branch(c, !(c->p & FV)); return;
    case 0x70: branch(c, (c->p & FV) != 0); return;
    case 0x90: branch(c, !(c->p & FC)); return;
    case 0xB0: branch(c, (c->p & FC) != 0); return;
    case 0xD0: branch(c, !(c->p & FZ)); return;
    case 0xF0: branch(c, (c->p & FZ) != 0); return;
    case 0x18: c->p &= (uint8_t)~FC; return;
    case 0x38: c->p |= FC; return;
    case 0x58: c->p &= (uint8_t)~FI; return;
    case 0x78: c->p |= FI; return;
    case 0xB8: c->p &= (uint8_t)~FV; return;
    case 0xD8: c->p &= (uint8_t)~FD; return;
    case 0xF8: c->p |= FD; return;
    case 0x88: c->y--; setnz(c, c->y); return;
    case 0xC8: c->y++; setnz(c, c->y); return;
    case 0xCA: c->x--; setnz(c, c->x); return;
    case 0xE8: c->x++; setnz(c, c->x); return;
    case 0x98: c->a = c->y; setnz(c, c->a); return;
    case 0xA8: c->y = c->a; setnz(c, c->y); return;
    case 0x8A: c->a = c->x; setnz(c, c->a); return;
    case 0xAA: c->x = c->a; setnz(c, c->x); return;
    case 0x9A: c->s = c->x; return;
    case 0xBA: c->x = c->s; setnz(c, c->x); return;
    case 0x24: case 0x2C:                                  /* BIT */
        v = rd(c, ea(c, op == 0x24 ? M_ZP : M_ABS, 0));
        c->p = (uint8_t)((c->p & ~(FN | FV | FZ)) | (v & (FN | FV)) | ((v & c->a) ? 0 : FZ));
        return;
    case 0x0B: case 0x2B:                                  /* ANC */
        c->a &= rd(c, ea(c, M_IMM, 0)); setnz(c, c->a); c->p = (uint8_t)((c->p & ~FC) | (c->a >> 7)); return;
    case 0x4B: c->a &= rd(c, ea(c, M_IMM, 0)); c->a = lsr(c, c->a); return;           /* ALR */
    case 0x6B: {                                           /* ARR (binary mode) */
        c->a &= rd(c, ea(c, M_IMM, 0));
        c->a = (uint8_t)((c->a >> 1) | ((c->p & FC) << 7));
        setnz(c, c->a);
        c->p = (uint8_t)((c->p & ~(FC | FV)) | ((c->a >> 6) & 1) | (((c->a >> 6) ^ (c->a >> 5)) & 1 ? FV : 0));
        return;
    }
    case 0x8B: c->a = (uint8_t)((c->a | 0xee) & c->x & rd(c, ea(c, M_IMM, 0))); setnz(c, c->a); return;   /* ANE */
    case 0xAB: c->a = c->x = (uint8_t)((c->a | 0xee) & rd(c, ea(c, M_IMM, 0))); setnz(c, c->a); return;   /* LXA */
    case 0xCB: {                                           /* SBX */
        unsigned r = (unsigned)(c->a & c->x) - rd(c, ea(c, M_IMM, 0));
        c->p = (uint8_t)((c->p & ~FC) | (r < 0x100 ? FC : 0));
        c->x = (uint8_t)r; setnz(c, c->x);
        return;
    }
    case 0xEB: sbc(c, rd(c, ea(c, M_IMM, 0))); return;                                /* SBC # */
    case 0x9B: a = ea(c, M_ABY, 1); c->s = (uint8_t)(c->a & c->x); wr(c, a, (uint8_t)(c->s & ((a >> 8) + 1))); return;   /* TAS */
    case 0xBB: v = (uint8_t)(rd(c, ea(c, M_ABY, 0)) & c->s); c->a = c->x = c->s = v; setnz(c, v); return;             /* LAS */
    case 0x9F: case 0x93: a = ea(c, op == 0x9F ? M_ABY : M_IZY, 1); wr(c, a, (uint8_t)(c->a & c->x & ((a >> 8) + 1))); return;  /* SHA */
    case 0x9E: a = ea(c, M_ABY, 1); wr(c, a, (uint8_t)(c->x & ((a >> 8) + 1))); return;   /* SHX */
    case 0x9C: a = ea(c, M_ABX, 1); wr(c, a, (uint8_t)(c->y & ((a >> 8) + 1))); return;   /* SHY */
    case 0x96: wr(c, ea(c, M_ZPY, 1), c->x); return;     /* STX zp,y */
    case 0xB6: c->x = rd(c, ea(c, M_ZPY, 0)); setnz(c, c->x); return;
    case 0xBE: c->x = rd(c, ea(c, M_ABY, 0)); setnz(c, c->x); return;
    case 0x97: wr(c, ea(c, M_ZPY, 1), (uint8_t)(c->a & c->x)); return;                 /* SAX zp,y */
    case 0xB7: c->a = c->x = rd(c, ea(c, M_ZPY, 0)); setnz(c, c->a); return;           /* LAX zp,y */
    case 0xBF: c->a = c->x = rd(c, ea(c, M_ABY, 0)); setnz(c, c->a); return;           /* LAX abs,y */
    case 0xA2: c->x = rd(c, ea(c, M_IMM, 0)); setnz(c, c->x); return;
    case 0xA0: c->y = rd(c, ea(c, M_IMM, 0)); setnz(c, c->y); return;
    case 0xC0: cmp(c, c->y, rd(c, ea(c, M_IMM, 0))); return;
    case 0xE0: cmp(c, c->x, rd(c, ea(c, M_IMM, 0))); return;
    case 0x0A: c->a = asl(c, c->a); return;
    case 0x2A: c->a = rol(c, c->a); return;
    case 0x4A: c->a = lsr(c, c->a); return;
    case 0x6A: c->a = ror(c, c->a); return;
    default: break;
    }
    if (cc == 0) {                                         /* STY LDY CPY CPX, and the NOPs */
        int mode = bbb == 1 ? M_ZP : bbb == 3 ? M_ABS : bbb == 5 ? M_ZPX : bbb == 7 ? M_ABX : bbb == 0 ? M_IMM : M_IMP;
        if (mode == M_IMP) return;                         /* NOP */
        a = ea(c, mode, aaa == 4);
        switch (aaa) {
        case 4: if (mode != M_ABX && mode != M_IMM) wr(c, a, c->y); return;    /* STY */
        case 5: c->y = rd(c, a); setnz(c, c->y); return;  /* LDY */
        case 6: if (mode == M_ZP || mode == M_ABS) cmp(c, c->y, rd(c, a)); return;
        case 7: if (mode == M_ZP || mode == M_ABS) cmp(c, c->x, rd(c, a)); return;
        default: return;                                   /* NOP with an operand */
        }
    }
    if (cc == 1) {
        int mode = mode01[bbb];
        if (aaa == 4) { if (mode != M_IMM) wr(c, ea(c, mode, 1), c->a); else c->pc++; return; }   /* STA (89: NOP #) */
        v = rd(c, ea(c, mode, 0));
        switch (aaa) {
        case 0: c->a |= v; setnz(c, c->a); return;
        case 1: c->a &= v; setnz(c, c->a); return;
        case 2: c->a ^= v; setnz(c, c->a); return;
        case 3: adc(c, v); return;
        case 5: c->a = v; setnz(c, c->a); return;
        case 6: cmp(c, c->a, v); return;
        default: sbc(c, v); return;
        }
    }
    if (cc == 2) {                                         /* ASL ROL LSR ROR STX LDX DEC INC */
        int mode = bbb == 0 ? M_IMM : bbb == 1 ? M_ZP : bbb == 3 ? M_ABS : bbb == 5 ? M_ZPX : bbb == 7 ? M_ABX : -1;
        if (bbb == 4 || (bbb == 0 && aaa < 4)) {           /* JAM: the call is over */
            c->done = 1; if (c->st) c->st->bad_ops++; return;
        }
        if (mode < 0) return;                              /* the implied NOPs (1A 3A 5A 7A DA FA) */
        if (bbb == 0) { c->pc++; return; }                 /* 82 C2 E2: NOP # */
        if (aaa == 4) { if (bbb != 7) wr(c, ea(c, mode, 1), c->x); else c->pc += 2; return; }   /* STX (9E done above) */
        if (aaa == 5) { c->x = rd(c, ea(c, mode, 0)); setnz(c, c->x); return; }
        a = ea(c, mode, 1);
        v = rd(c, a);
        switch (aaa) {
        case 0: v = asl(c, v); break;
        case 1: v = rol(c, v); break;
        case 2: v = lsr(c, v); break;
        case 3: v = ror(c, v); break;
        case 6: v--; setnz(c, v); break;
        default: v++; setnz(c, v); break;
        }
        wr(c, a, v);
        return;
    }
    /* cc == 3: the read-modify-write combinations SLO RLA SRE RRA SAX LAX DCP ISC */
    {
        int mode = mode01[bbb];
        if (aaa == 4) { wr(c, ea(c, mode, 1), (uint8_t)(c->a & c->x)); return; }          /* SAX */
        if (aaa == 5) { c->a = c->x = rd(c, ea(c, mode, 0)); setnz(c, c->a); return; }    /* LAX */
        a = ea(c, mode, 1);
        v = rd(c, a);
        switch (aaa) {
        case 0: v = asl(c, v); c->a |= v; setnz(c, c->a); break;
        case 1: v = rol(c, v); c->a &= v; setnz(c, c->a); break;
        case 2: v = lsr(c, v); c->a ^= v; setnz(c, c->a); break;
        case 3: v = ror(c, v); adc(c, v); break;
        case 6: v--; cmp(c, c->a, v); break;
        default: v++; sbc(c, v); break;
        }
        wr(c, a, v);
    }
}

/* runs until the call comes back or limit cycles have passed */
static void run_call(C64 *c, uint64_t limit)
{
    uint64_t end = c->cyc + limit;
    c->done = 0;
    while (!c->done && c->cyc < end) step(c);
    if (!c->done) {
        if (c->st) c->st->aborted++;
        c->s = (uint8_t)c->call_sp;                        /* the stack as before the call */
    }
}

static uint8_t bank_for(uint16_t a)
{
    if (a < 0xA000) return 0x37;
    if (a < 0xD000) return 0x36;
    if (a >= 0xE000) return 0x35;
    return 0x34;
}

static void call_sub(C64 *c, uint16_t addr, uint64_t limit)
{
    c->ram[1] = bank_for(addr);
    c->call_sp = c->s;
    push(c, 0xff); push(c, 0xfe);                          /* a return address: RTS ends the call on the stack level */
    c->pc = addr;
    run_call(c, limit);
}

static void call_irq(C64 *c, uint64_t limit)
{
    c->call_sp = c->s;
    push(c, (uint8_t)(c->pc >> 8)); push(c, (uint8_t)c->pc); push(c, (uint8_t)((c->p & ~FB) | FU));
    c->p |= FI;
    if (kernal_on(c)) {                                    /* the KERNAL's entry at $FF48: A, X, Y, then ($0314) */
        push(c, c->a); push(c, c->x); push(c, c->y);
        c->pc = (uint16_t)(c->ram[0x314] | (c->ram[0x315] << 8));
    } else c->pc = (uint16_t)(c->ram[0xfffe] | (c->ram[0xffff] << 8));
    run_call(c, limit);
}

int psid_run(const uint8_t *d, uint32_t n, int song, uint32_t seconds, PsidWrite w, void *ud,
             PsidStats *st, char *err, int errlen)
{
    PsidHeader h;
    C64 *c;
    uint32_t clock, frame, len, i;
    uint64_t total, next;
    if (!psid_header(d, n, &h, err, errlen)) return 0;
    if (h.rsid) { snprintf(err, (size_t)errlen, "RSID file (needs a whole C64): not supported yet"); return 0; }
    if (song < 1 || song > h.songs) song = h.start;
    c = (C64 *)calloc(1, sizeof *c);
    if (!c) { snprintf(err, (size_t)errlen, "Out of memory"); return 0; }
    if (st) memset(st, 0, sizeof *st);
    c->h = &h; c->w = w; c->ud = ud; c->st = st;
    clock = psid_clock(&h);
    c->line_cyc = h.ntsc ? 65 : 63;
    c->lines = h.ntsc ? 263 : 312;
    frame = c->line_cyc * c->lines;
    c->cia_latch = h.ntsc ? 0x4295 : 0x4025;
    c->cia_mode = psid_song_cia(&h, song);
    c->v3.lfsr = 0x7ffff8;
    len = h.data_len;
    if ((uint32_t)h.load + len > 0x10000) len = 0x10000 - h.load;
    memcpy(c->ram + h.load, h.data, len);
    c->ram[0x02a6] = h.ntsc ? 0 : 1;
    c->ram[0] = 0x2f;
    c->ram[0x314] = 0x31; c->ram[0x315] = 0xea;            /* the KERNAL's IRQ vector */
    for (i = 0; i < 0x18; i++) c->io[0x400 + i] = 0;
    c->io[0xc04] = (uint8_t)c->cia_latch; c->io[0xc05] = (uint8_t)(c->cia_latch >> 8);
    for (i = 0; i < (uint32_t)h.nsid; i++) {               /* the volume at its maximum before init, as the PSID players set it */
        c->io[(h.sid_addr[i] - 0xD000) + 0x18] = 0x0f;
        if (w) w(ud, 0, (int)i, 0x18, 0x0f);
    }
    c->s = 0xfd; c->p = FU | FI;
    c->a = (uint8_t)(song - 1); c->x = 0; c->y = 0;
    call_sub(c, h.init, (uint64_t)clock * 5);
    if (!c->done) {
        snprintf(err, (size_t)errlen, "The tune's init routine does not return");
        free(c);
        return 0;
    }
    if (!h.play && !c->ram[0x314] && !c->ram[0xfffe] && !c->ram[0xffff]) {
        snprintf(err, (size_t)errlen, "No play routine");
        free(c);
        return 0;
    }
    if (!h.play) {                                         /* its own interrupt: the source init set up */
        if (c->cia_icr_set) c->cia_mode = c->cia_icr & 1;
        else if (c->io[0x01a] & 1) c->cia_mode = 0;
    }
    total = (uint64_t)clock * seconds;
    next = c->cyc;
    while (next < total) {
        uint32_t period = c->cia_mode ? (uint32_t)c->cia_latch + 1 : frame;
        if (period < 256) period = 256;                    /* a broken latch: not faster than ~4 kHz */
        next += period;
        if (c->cyc < next - period) c->cyc = next - period;
        if (h.play) call_sub(c, h.play, (uint64_t)period * 2);
        else call_irq(c, (uint64_t)period * 2);
        if (st) st->calls++;
    }
    free(c);
    return 1;
}
