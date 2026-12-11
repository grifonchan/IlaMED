/*
 * SID music: a PSID made here (a few bytes of 6502, no third-party data) through the whole chain:
 * the C64 (core/sid/psid.c), the events (vgm.c), IlaMED's wrapper ("ILSD") and, once edited, a
 * VGM with IlaMED's SID command (0xD7) and clock ("ISID"), read back; reSID's sound; RSID refused.
 * License: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ila_types.h"
#include "vgm/vgm.h"
#include "vgm/vgmplay.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

/* init ($1000): volume 15, pulse width, ADSR, a frequency, a counter in $FB.
 * play ($1020): counter + 1; gate on while its bit 5 is set, off otherwise. */
static const uint8_t init_code[] = {
    0xA9, 0x0F, 0x8D, 0x18, 0xD4,   0xA9, 0x08, 0x8D, 0x03, 0xD4,   0xA9, 0x00, 0x8D, 0x05, 0xD4,
    0xA9, 0xF0, 0x8D, 0x06, 0xD4,   0xA9, 0x1C, 0x8D, 0x01, 0xD4,   0xA9, 0xD6, 0x8D, 0x00, 0xD4,
    0xA9, 0x00, 0x85, 0xFB,         0x60
};
static const uint8_t play_code[] = {
    0xE6, 0xFB, 0xA5, 0xFB, 0x29, 0x20, 0xF0, 0x06,
    0xA9, 0x41, 0x8D, 0x04, 0xD4, 0x60,
    0xA9, 0x40, 0x8D, 0x04, 0xD4, 0x60
};

static uint32_t make_psid(uint8_t *d, int model8580, int rsid)
{
    uint32_t n = 0x7C;
    memset(d, 0, 0x7C + 2 + 0x40);
    memcpy(d, rsid ? "RSID" : "PSID", 4);
    d[5] = 2;                           /* version 2 */
    d[7] = 0x7C;                        /* data offset */
    d[0x0A] = 0x10;                     /* init $1000 */
    d[0x0C] = 0x10; d[0x0D] = 0x20;     /* play $1020 */
    d[0x0F] = 1; d[0x11] = 1;           /* 1 song, starting with 1 */
    strcpy((char *)d + 0x16, "Test tune");
    strcpy((char *)d + 0x36, "IlaMED");
    strcpy((char *)d + 0x56, "2026");
    d[0x77] = (uint8_t)((1 << 2) | ((model8580 ? 2 : 1) << 4));    /* PAL, 6581 / 8580 */
    d[n++] = 0x00; d[n++] = 0x10;      /* load address $1000 (little-endian, in the data) */
    memcpy(d + n, init_code, sizeof init_code);
    memcpy(d + n + 0x20, play_code, sizeof play_code);
    return n + 0x20 + (uint32_t)sizeof play_code;
}

static int same_events(const VgmFile *a, const VgmFile *b)
{
    uint32_t i;
    if (a->nev != b->nev) return 0;
    for (i = 0; i < a->nev; i++) {
        const VgmEvent *x = &a->ev[i], *y = &b->ev[i];
        if (x->time != y->time || x->kind != y->kind || x->val != y->val) return 0;
        if (x->kind == VE_WRITE && (x->chip != y->chip || x->inst != y->inst || x->reg != y->reg || x->port != y->port)) return 0;
    }
    return 1;
}

static int count_writes(const VgmFile *v, int reg)
{
    uint32_t i;
    int n = 0;
    for (i = 0; i < v->nev; i++) n += v->ev[i].kind == VE_WRITE && v->ev[i].chip == VC_SID && v->ev[i].reg == reg;
    return n;
}

int main(void)
{
    static uint8_t psid[512];
    uint32_t len = make_psid(psid, 0, 0), i;
    VgmFile v, w;
    IlaBuf b;
    char err[96];

    CHECK(vgm_is_sid(psid, len), "the PSID is not recognised");
    CHECK(!vgm_is_sid((const uint8_t *)"Vgm xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx", 40), "a VGM taken for a SID");

    /* parse: 5 seconds of the start song */
    vgm_sid_options(0, 5);
    if (!vgm_parse(&v, psid, len, err, sizeof err)) { printf("FAIL parse: %s\n", err); return 1; }
    CHECK(v.clock[VC_SID] == 985248, "clock %lu", (unsigned long)v.clock[VC_SID]);
    CHECK(!v.clkflag[VC_SID], "6581 taken for an 8580");
    CHECK(v.total_samples == 5 * 44100, "length %lu samples", (unsigned long)v.total_samples);
    CHECK(v.sid_song == 1 && v.sid_secs == 5 && v.sid_songs == 1, "song %d secs %d songs %d", v.sid_song, v.sid_secs, v.sid_songs);
    CHECK(!strcmp(v.title, "Test tune") && !strcmp(v.author, "IlaMED"), "title '%s' author '%s'", v.title, v.author);
    /* 250 calls, the gate changes every 32: 7 or 8 times */
    CHECK(count_writes(&v, 4) >= 7 && count_writes(&v, 4) <= 8, "%d control writes", count_writes(&v, 4));
    CHECK(count_writes(&v, 0x18) == 1, "%d volume writes (the same value again is dropped)", count_writes(&v, 0x18));
    for (i = 0; i < v.nev; i++) if (v.ev[i].kind == VE_WRITE) CHECK(v.ev[i].port < 24, "cycle in sample %d", v.ev[i].port);

    /* unedited: written as IlaMED's wrapper, read back the same, its own length kept */
    buf_init(&b);
    CHECK(vgm_write(&v, &b) && !b.error, "write");
    CHECK(b.size == len + 8 && !memcmp(b.data, "ILSD", 4) && !memcmp(b.data + 8, psid, len), "the wrapper (%lu bytes)", (unsigned long)b.size);
    vgm_sid_options(0, 60);
    if (vgm_parse(&w, b.data, b.size, err, sizeof err)) {
        CHECK(same_events(&v, &w), "the wrapper gives other events");
        CHECK(w.sid_secs == 5, "the wrapper's length lost: %d", w.sid_secs);
        vgm_free(&w);
    } else CHECK(0, "wrapper parse: %s", err);
    buf_free(&b);

    /* saved as a .vgm file: always a VGM, even unedited */
    buf_init(&b);
    CHECK(vgm_write_vgm(&v, &b) && !b.error && !memcmp(b.data, "Vgm ", 4), "vgm_write_vgm gave no VGM");
    if (vgm_parse(&w, b.data, b.size, err, sizeof err)) { CHECK(same_events(&v, &w), "vgm_write_vgm: other events"); vgm_free(&w); }
    buf_free(&b);

    /* edited: a real VGM with 0xD7 and the SID's clock, read back the same */
    for (i = 0; i < v.nev; i++) if (v.ev[i].kind == VE_WRITE && v.ev[i].reg == 4) { v.ev[i].val = 0x21; break; }
    buf_init(&b);
    CHECK(vgm_write(&v, &b) && !b.error, "write edited");
    CHECK(b.size > 0x100 && !memcmp(b.data, "Vgm ", 4), "an edited SID is written as a VGM");
    if (vgm_parse(&w, b.data, b.size, err, sizeof err)) {
        CHECK(same_events(&v, &w), "the VGM gives other events");
        CHECK(w.clock[VC_SID] == 985248 && !w.clkflag[VC_SID], "clock %lu flag %d", (unsigned long)w.clock[VC_SID], w.clkflag[VC_SID]);
        CHECK(!w.sid, "a VGM read back is not a SID file");
        vgm_free(&w);
    } else CHECK(0, "VGM parse: %s", err);
    buf_free(&b);

    /* the sound: reSID plays it */
    {
        VgmPlayer p;
        static int16_t out[44100 * 2 * 2];
        double e = 0;
        if (vgmplay_open(&p, &v, 44100)) {
            vgmplay_start(&p, 0, 0);
            vgmplay_render(&p, out, 44100 * 2);
            for (i = 0; i < 44100 * 2 * 2; i++) e += (double)out[i] * out[i];
            CHECK(e / (44100 * 4) > 1e5, "silent (mean square %.0f)", e / (44100 * 4));
            vgmplay_close(&p);
        } else CHECK(0, "player");
    }
    vgm_free(&v);

    /* the 8580 */
    len = make_psid(psid, 1, 0);
    vgm_sid_options(0, 2);
    if (vgm_parse(&v, psid, len, err, sizeof err)) {
        CHECK(v.clkflag[VC_SID] == 1, "8580 not seen");
        v.ev[v.nev - 1].val++;          /* edited: the model goes into the VGM header */
        buf_init(&b);
        vgm_write(&v, &b);
        if (vgm_parse(&w, b.data, b.size, err, sizeof err)) { CHECK(w.clkflag[VC_SID] == 1, "8580 lost in the VGM"); vgm_free(&w); }
        buf_free(&b);
        vgm_free(&v);
    } else CHECK(0, "8580 parse: %s", err);

    /* RSID: not yet */
    len = make_psid(psid, 0, 1);
    CHECK(!vgm_parse(&v, psid, len, err, sizeof err) && strstr(err, "RSID"), "RSID: '%s'", err);

    vgm_sid_options(0, VGM_SID_DEFAULT_SECS);
    printf(fails ? "%d FAILED\n" : "SID tests passed\n", fails);
    return fails != 0;
}
