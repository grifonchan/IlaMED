/* What an Amiga 500 plays with the 68000 player (player/ilb_play000.s): its C reference (ilb000_ref.c) driven as the
 * bare metal driver drives the assembler (CIA timer A = the tick, timer B one-shots = the restarts), and Paula
 * simulated on the colour clock: DMA, reloads, the restart and loop registers, volumes, left 0 + 3, right 1 + 2,
 * and the machine's fixed output filter (6 dB per octave from 4.4 kHz).
 *   ilarender a500 song.ilb out.wav [song] [seconds] [mixing period] [solo channel mask]
 * Returns 16-bit stereo frames at 44100 Hz (malloc'ed), or NULL. */
#include "a500.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../player/ilb000_ref.h"

#define CC_HZ 3546895.0
#define OUT_HZ 44100
#define SUB 8                  /* steps per output sample */
#define RC 0.4674              /* 1 - exp(-2 pi 4421 / 44100): 360 ohm, 0.1 uF; the LED filter: 0FF9 turns it on */

typedef struct {
    uint32_t ptr, left;            /* DMA: the word being read, words left before the reload */
    int on, phase_byte;            /* DMA on; which byte of the word plays */
    double t;                      /* colour clocks into the current byte */
    int8_t out;                    /* the byte on the output */
    uint16_t word;
} Chan;

static uint16_t rd16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }
static uint32_t rd32(const uint8_t *p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }

/* A500_LOG=file: when each channel reloads its pointer and length, in E clocks (player/test_paula.c writes the same on a
 * real Amiga); 8 / 9: the filter goes off / on */
static FILE *evlog;
static double evnow;
static void event(int what) { if (evlog) fprintf(evlog, "%d %.0f\n", what, evnow / 5); }
/* 10 + channel: where the mixer is when Paula comes back to the start of the ring */
static void reload(const M0 *m, int c) { event(c); if (evlog && m->ring[c]) fprintf(evlog, "%d %u\n", 10 + c, m->wpos); }
static uint32_t tick(M0 *m)            /* 20 + channel: the checksum of the block mixed */
{
    uint32_t w = m->wpos, len = m0_tick(m), i, k, h;
    int c;
    if (evlog) for (c = 0; c < 4; c++) {
        if (!m->ring[c]) continue;
        for (i = 0, k = w, h = m->spt; i < m->spt; i++) { h = h * 31 + (uint8_t)m->ring[c][k]; if (++k >= m->ringlen) k = 0; }
        fprintf(evlog, "%d %u\n", 20 + c, h);
    }
    return len;
}

/* the DMACON writes the reference made since the last look switch the channels */
static void apply_dmacon(M0 *m, Chan *ch)
{
    int k, c;
    for (k = 0; k < m->ndmalog; k++) {
        uint16_t v = m->dmalog[k];
        for (c = 0; c < 4; c++) {
        if (!(v & (1 << c))) continue;
        if (v & 0x8000) {
            if (!ch[c].on) {                                    /* DMA starts: the registers are latched */
                const uint8_t *r = m->hw + 0xA0 + c * 16;
                ch[c].on = 1; ch[c].ptr = rd32(r); ch[c].left = rd16(r + 4) ? rd16(r + 4) : 65536;
                ch[c].phase_byte = 2; ch[c].t = 0;
                reload(m, c);
                if (evlog) fprintf(evlog, "%d %.0f\n", 30 + c, evnow / 5);      /* 30 + channel: a restart */
            }
        } else ch[c].on = 0;
        }
    }
    m->ndmalog = 0;
}

static int8_t chan_step(M0 *m, Chan *c, int n, double cc)
{
    const uint8_t *r = m->hw + 0xA0 + n * 16;
    double per = rd16(r + 6);
    if (per < 113) per = 113;
    if (!c->on) return c->out;
    c->t += cc;
    while (c->t >= per || c->phase_byte == 2) {
        if (c->phase_byte == 2) {                               /* fetch the next word */
            const uint8_t *q = m0_ptr(m, c->ptr);
            c->word = q ? (uint16_t)((q[0] << 8) | q[1]) : 0;
            c->ptr += 2;
            if (--c->left == 0) { reload(m, n); c->ptr = rd32(r); c->left = rd16(r + 4) ? rd16(r + 4) : 65536; }
            c->phase_byte = 0;
            c->out = (int8_t)(c->word >> 8);
            continue;
        }
        c->t -= per;
        if (c->phase_byte == 0) { c->phase_byte = 1; c->out = (int8_t)c->word; }
        else c->phase_byte = 2;
    }
    return c->out;
}

int16_t *a500_render(const char *in, int song, int secs, int mixper, int solo, uint32_t *nframes)
{
    FILE *f = fopen(in, "rb");
    uint8_t *d;
    long n;
    M0 *m = (M0 *)calloc(1, sizeof *m);
    Chan ch[4];
    uint32_t chip, other, frames = (uint32_t)secs * OUT_HZ, i;
    int8_t *buf;
    int16_t *pcm;
    int led = 0;
    double lz[2][2] = { { 0, 0 }, { 0, 0 } }, lk = 0.22372, ld = 1 + lk / 0.660 + lk * lk;      /* 3091 Hz, Q 0.66: lk = tan(pi 3090.5 / 44100) */
    double fl = 0, fr = 0, now = 0, next_tick, dmaon_at = -1, loop_at = -1, step = CC_HZ / OUT_HZ;
    uint32_t tick_len;
    if (!f || !m) return NULL;
    fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
    d = (uint8_t *)malloc((size_t)n + 4);
    if (!d || fread(d, 1, (size_t)n, f) != (size_t)n) { fclose(f); return NULL; }
    fclose(f);
    if (!m0_init(m, d, (uint32_t)n, song, 1 | (mixper ? 8 : 0), mixper)) { fprintf(stderr, "a500: not playable (an ILBK file of 8 tracks or fewer?)\n"); return NULL; }
    m0_mem(m, &chip, &other);
    buf = (int8_t *)calloc(1, chip + other + 4);
    pcm = (int16_t *)calloc((size_t)frames * 2, sizeof *pcm);
    if (!buf || !pcm) return NULL;
    m0_buffers(m, buf, buf + chip);
    printf("a500: %d tracks, channels:", m->tracks);
    for (i = 0; i < 4; i++) printf(" %s", m->chmode[i] == 2 ? "mixed" : m->chmode[i] == 1 ? "hardware" : "off");
    printf(", mixing %.0f Hz, echo %d, %u bytes chip + %u other\n", CC_HZ / m->mixper, m->etype, (unsigned)chip, (unsigned)other);
    if (getenv("A500_LOG") && (evlog = fopen(getenv("A500_LOG"), "w"))) fprintf(evlog, "hz 709379 ticks 0 events 0\n");
    memset(ch, 0, sizeof ch);
    memset(m->hw, 0, sizeof m->hw);
    /* the driver's start: tick 0, its hardware state, the rings on, the timers */
    tick_len = tick(m);
    if (m0_hwstart(m, NULL)) { dmaon_at = now + DMADELAY_CC; loop_at = now + DMADELAY_CC + LOOPDELAY_CC; }
    apply_dmacon(m, ch);
    next_tick = now + 5.0 * tick_len;
    tick_len = tick(m);                                      /* level 1: the next tick */
    for (i = 0; i < frames; i++) {
        int32_t l, r;
        int32_t s[4];
        int c, k;
        now += step; evnow = now;
        if (dmaon_at >= 0 && now >= dmaon_at) { m0_dmaon(m); apply_dmacon(m, ch); dmaon_at = -1; }
        if (loop_at >= 0 && now >= loop_at) { m0_setloop(m); loop_at = -1; }
        if (now >= next_tick) {                                 /* timer A: the hardware channels, then level 1 */
            if (m->p.filter) { if (led != (m->p.filter == 2)) { led = !led; event(led ? 9 : 8); } m->p.filter = 0; }
            if (m0_hw(m)) { dmaon_at = next_tick + DMADELAY_CC; loop_at = next_tick + DMADELAY_CC + LOOPDELAY_CC; }
            apply_dmacon(m, ch);
            next_tick += 5.0 * tick_len;
            tick_len = tick(m);
        }
        memset(s, 0, sizeof s);                                 /* the mean over the output sample: Paula has no aliasing */
        for (k = 0; k < SUB; k++) for (c = 0; c < 4; c++) s[c] += chan_step(m, &ch[c], c, step / SUB);
        l = r = 0;
        for (c = 0; c < 4; c++) {
            int32_t v = s[c] * rd16(m->hw + 0xA0 + c * 16 + 8);
            if (solo && !(solo & (1 << c))) continue;
            if (!ch[c].on) continue;
            if (c == 0 || c == 3) l += v; else r += v;
        }
        fl += (l * 2.0 / SUB - fl) * RC;                        /* the fixed low-pass of the A500's output */
        fr += (r * 2.0 / SUB - fr) * RC;
        for (c = 0; c < 2; c++) {                               /* the 12 dB per octave filter, always fed: switched without a click */
            double x = c ? fr : fl, g = lk / ld, v0 = x - lz[c][1], v1 = g * v0 + lz[c][0] / ld, v2;
            v2 = lz[c][1] + lk * v1;
            lz[c][0] = 2 * v1 - lz[c][0]; lz[c][1] = 2 * v2 - lz[c][1];
            pcm[i * 2 + c] = (int16_t)(led ? v2 : x);
        }
    }
    *nframes = frames;
    free(buf); free(d); free(m);
    return pcm;
}
