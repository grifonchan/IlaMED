/* IlaMED - VGM parser/writer test.
 * usage: vgm_test file.vgm|vgz ...   (parse, round trip, stats) */
#include "vgm/vgm.h"
#include "vgm/inflate.h"
#include "vgm/vgmplay.h"
#include "vgm/vgm2song.h"
#include "vgm/v2s_compact.h"
#include "player.h"
#include <math.h>
#include "fmt_ilamed.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Synthetic VGM: SN76489 A4 for 1 s, AY8910 (2nd chip of a dual pair)
 * E5 for 1 s, loop point at the AY part, GD3. Checks parse, round trip,
 * timing, pitch through the player and looping. */
static double pitch(const int16_t *st, int frames, int rate)
{
    int lo = rate / 2000, hi = rate / 60, lag, i, best = 0;
    double mx = 0, e = 1e-9, r[1000];
    for (i = 0; i < frames; i++) e += (double)st[i * 2] * st[i * 2];
    for (lag = lo; lag <= hi + 1 && lag < 1000; lag++) {
        double s = 0;
        for (i = 0; i + lag < frames; i++) s += (double)st[i * 2] * st[(i + lag) * 2];
        r[lag] = s / e;
        if (lag <= hi && r[lag] > mx) mx = r[lag];
    }
    for (lag = lo + 1; lag <= hi; lag++) if (r[lag] >= 0.9 * mx && r[lag] >= r[lag - 1] && r[lag] >= r[lag + 1]) { best = lag; break; }
    if (!best) return 0;
    { double a = r[best - 1], b = r[best], c = r[best + 1], d = a - 2 * b + c; return rate / (best + (d ? 0.5 * (a - c) / d : 0)); }
}

static int synthetic(void)
{
    IlaBuf b, w;
    VgmFile v;
    VgmPlayer p;
    char err[96];
    int fails = 0, n;
    int16_t *out;
    uint32_t loop_pos, gd3_pos;
    static const char *gd3s[] = { "Synthetic", "", "IlaMED test", "", "None", "", "IlaMED", "", "2026", "", "" };
    buf_init(&b);
    buf_put(&b, "Vgm ", 4); buf_zero(&b, 0x100 - 4);
    wr_le32(b.data + 0x08, 0x171);
    wr_le32(b.data + 0x0C, 3579545);                   /* SN76489 */
    wr_le32(b.data + 0x74, 1789773 | 0x40000000);      /* AY8910 x2 */
    wr_le32(b.data + 0x34, 0x100 - 0x34);
    /* SN: tone 0 = 3579545 / (32 * 440) = 254 */
    buf_u8(&b, 0x50); buf_u8(&b, 0x80 | (254 & 15)); buf_u8(&b, 0x50); buf_u8(&b, 254 >> 4);
    buf_u8(&b, 0x50); buf_u8(&b, 0x90);               /* ch0 volume max */
    buf_u8(&b, 0x61); buf_le16(&b, 44100);
    buf_u8(&b, 0x50); buf_u8(&b, 0x9F);               /* ch0 off */
    loop_pos = b.size;
    /* 2nd AY: tone A = 1789773 / (16 * 659.26) = 170 */
    buf_u8(&b, 0xA0); buf_u8(&b, 0x80 | 0); buf_u8(&b, 170);
    buf_u8(&b, 0xA0); buf_u8(&b, 0x80 | 1); buf_u8(&b, 0);
    buf_u8(&b, 0xA0); buf_u8(&b, 0x80 | 7); buf_u8(&b, 0x3E);
    buf_u8(&b, 0xA0); buf_u8(&b, 0x80 | 8); buf_u8(&b, 15);
    buf_u8(&b, 0x62); buf_u8(&b, 0x63);               /* 735 + 882 */
    buf_u8(&b, 0x61); buf_le16(&b, 44100 - 735 - 882);
    buf_u8(&b, 0xA0); buf_u8(&b, 0x80 | 8); buf_u8(&b, 0);
    buf_u8(&b, 0x66);
    gd3_pos = b.size;
    buf_put(&b, "Gd3 ", 4); buf_le32(&b, 0x100); buf_le32(&b, 0);
    for (n = 0; n < 11; n++) { const char *c = gd3s[n]; while (*c) buf_le16(&b, (uint16_t)*c++); buf_le16(&b, 0); }
    wr_le32(b.data + gd3_pos + 8, b.size - gd3_pos - 12);
    wr_le32(b.data + 0x04, b.size - 4);
    wr_le32(b.data + 0x14, gd3_pos - 0x14);
    wr_le32(b.data + 0x18, 88200);
    wr_le32(b.data + 0x1C, loop_pos - 0x1C);
    wr_le32(b.data + 0x20, 44100);

    if (!vgm_parse(&v, b.data, b.size, err, sizeof(err))) { printf("synthetic parse FAIL: %s\n", err); return 1; }
    buf_init(&w); vgm_write(&v, &w);
    if (w.size != b.size || memcmp(w.data, b.data, b.size)) { printf("synthetic round trip FAIL\n"); fails++; }
    if (v.total_samples != 88200 || v.loop_samples != 44100 || !v.dual[VC_AY8910]) { printf("synthetic header/timing FAIL\n"); fails++; }
    if (strcmp(v.title, "Synthetic") || strcmp(v.author, "IlaMED")) { printf("synthetic GD3 FAIL\n"); fails++; }
    /* play 1 loop + 1 s: SN 440, AY 659, AY again after the loop */
    out = (int16_t *)malloc(44100 * 3 * 4);
    vgmplay_open(&p, &v, 44100);
    vgmplay_start(&p, 0, 1);
    vgmplay_render(&p, out, 44100 * 3);
    {
        double f1 = pitch(out + 11025 * 2, 22050, 44100), f2 = pitch(out + (44100 + 11025) * 2, 22050, 44100);
        double f3 = pitch(out + (88200 + 11025) * 2, 22050, 44100);
        printf("synthetic: SN %.1f Hz (440), AY#2 %.1f Hz (659.3), after loop %.1f Hz\n", f1, f2, f3);
        if (fabs(f1 - 440) > 3 || fabs(f2 - 659.3) > 5 || fabs(f3 - 659.3) > 5) { printf("synthetic pitch/loop FAIL\n"); fails++; }
    }
    /* editing: drop the SN part, times shift, writer stays valid */
    vgm_delete(&v, 0, 5);
    if (v.total_samples != 44100 || v.loop_ev != 0) { printf("synthetic delete FAIL (%lu, loop %ld)\n", (unsigned long)v.total_samples, (long)v.loop_ev); fails++; }
    w.size = 0; vgm_write(&v, &w);
    { VgmFile v2; if (!vgm_parse(&v2, w.data, w.size, err, sizeof(err)) || v2.total_samples != 44100) { printf("synthetic edited reparse FAIL\n"); fails++; } else vgm_free(&v2); }
    vgmplay_close(&p);
    free(out);
    buf_free(&w); buf_free(&b);
    vgm_free(&v);
    return fails;
}

/* a held note at the very start, then notes of another channel whose tick wanders and sits off the first
 * note: the row grid follows those, and may start after the held note, which must stay on the first row */
static int first_note(void)
{
    int fails = 0, k, i, lost = 0;
    for (k = 0; k < 24; k++) {
        IlaBuf b;
        VgmFile v;
        V2SOptions o;
        V2SReport r;
        Song *s = song_new();
        char err[96];
        uint32_t rnd = 12345u + (uint32_t)k * 777u, t = 0;
        int tr, found = 0;
        buf_init(&b);
        buf_put(&b, "Vgm ", 4); buf_zero(&b, 0x100 - 4);
        wr_le32(b.data + 0x08, 0x171);
        wr_le32(b.data + 0x0C, 3579545);
        wr_le32(b.data + 0x34, 0x100 - 0x34);
        buf_u8(&b, 0x50); buf_u8(&b, 0xA0 | 14); buf_u8(&b, 0x50); buf_u8(&b, 15);     /* channel 2: held */
        buf_u8(&b, 0x50); buf_u8(&b, 0xB0);
        buf_u8(&b, 0x50); buf_u8(&b, 0x80 | 10); buf_u8(&b, 0x50); buf_u8(&b, 7);      /* channel 1: the short notes */
        for (i = 0; i < 40; i++) {
            uint32_t at;
            rnd = rnd * 1103515245u + 12345u;
            at = 735u * 6 * (uint32_t)(i + 1) + (uint32_t)k * 30 + (rnd >> 16) % 500;
            buf_u8(&b, 0x61); buf_le16(&b, (uint16_t)(at - t)); t = at;
            buf_u8(&b, 0x50); buf_u8(&b, 0x90);
            buf_u8(&b, 0x61); buf_le16(&b, 2000); t += 2000;
            buf_u8(&b, 0x50); buf_u8(&b, 0x9F);
        }
        buf_u8(&b, 0x50); buf_u8(&b, 0xBF);
        buf_u8(&b, 0x61); buf_le16(&b, 4410); t += 4410;
        buf_u8(&b, 0x66);
        wr_le32(b.data + 0x04, b.size - 4);
        wr_le32(b.data + 0x18, t);
        v2s_defaults(&o);
        o.keep_tracks = 1;
        if (!vgm_parse(&v, b.data, b.size, err, sizeof(err))) { printf("first note: parse FAIL: %s\n", err); buf_free(&b); song_free(s); return 1; }
        if (!vgm_to_song(&v, &o, s, &r)) { printf("first note: conversion FAIL: %s\n", r.msg); fails++; }
        else {
            for (tr = 0; tr < s->blocks[s->seq[0]]->tracks; tr++) {
                const Cell *c = block_cell(s->blocks[s->seq[0]], 0, tr);
                if (c->note && c->note != NOTE_OFF && c->instr) found = 1;
            }
            if (!found) lost++;
        }
        vgm_free(&v); buf_free(&b); song_free(s);
    }
    if (lost) { printf("first note: lost in %d of 24 conversions FAIL\n", lost); fails++; }
    return fails;
}

/* pan: a YM2612 voice starts on the left, crosses to the right while it is held and comes back for its second note;
 * another stays in the middle. The first must sound there (track pan or 2E), also when the song starts again, at the
 * level of one side only; without any pan write the tracks keep the Amiga's left and right */
static void opn_w(IlaBuf *b, int port, int r, int v) { buf_u8(b, (uint8_t)(0x52 + port)); buf_u8(b, (uint8_t)r); buf_u8(b, (uint8_t)v); }
static void opn_voice(IlaBuf *b, int c)
{
    int o;
    for (o = 0; o < 16; o += 4) {
        opn_w(b, 0, 0x30 + o + c, 1); opn_w(b, 0, 0x40 + o + c, o == 12 ? 0 : 127); opn_w(b, 0, 0x50 + o + c, 31);
        opn_w(b, 0, 0x60 + o + c, 0); opn_w(b, 0, 0x70 + o + c, 0); opn_w(b, 0, 0x80 + o + c, 15);
    }
    opn_w(b, 0, 0xB0 + c, 4); opn_w(b, 0, 0xA4 + c, 0x22); opn_w(b, 0, 0xA0 + c, 0x69);
}
static int pan_test(void)
{
    int fails = 0, mode;                 /* 0: panned, 1: the same, condensed, 2: all in the middle, 3: no_pan */
    for (mode = 0; mode < 4; mode++) {
        IlaBuf b;
        VgmFile v;
        V2SOptions o;
        V2SReport r;
        Song *s = song_new();
        char err[96];
        int n, ci, p = mode == 2 ? 0xC0 : 0x80, q = mode == 2 ? 0xC0 : 0x40;
        buf_init(&b);
        buf_put(&b, "Vgm ", 4); buf_zero(&b, 0x100 - 4);
        wr_le32(b.data + 0x08, 0x171);
        wr_le32(b.data + 0x2C, 7670453);
        wr_le32(b.data + 0x34, 0x100 - 0x34);
        opn_voice(&b, 0); opn_voice(&b, 1);
        opn_w(&b, 0, 0xB5, 0xC0);
        for (n = 0; n < 2; n++) {
            opn_w(&b, 0, 0xB4, p);
            opn_w(&b, 0, 0x28, 0xF0); opn_w(&b, 0, 0x28, 0xF1);
            buf_u8(&b, 0x61); buf_le16(&b, 22050);
            opn_w(&b, 0, 0xB4, q);
            buf_u8(&b, 0x61); buf_le16(&b, 11025);
            opn_w(&b, 0, 0x28, 0x00); opn_w(&b, 0, 0x28, 0x01);
            buf_u8(&b, 0x61); buf_le16(&b, 11025);
        }
        buf_u8(&b, 0x66);
        wr_le32(b.data + 0x04, b.size - 4);
        wr_le32(b.data + 0x18, 88200);
        v2s_defaults(&o);
        o.keep_tracks = mode != 1;
        o.no_pan = mode == 3;
        if (!vgm_parse(&v, b.data, b.size, err, sizeof(err)) || !vgm_to_song(&v, &o, s, &r)) { printf("pan: conversion FAIL\n"); buf_free(&b); song_free(s); return fails + 1; }
        for (ci = 0; ci < r.nchan; ci++) {
            int tr = r.chan[ci].track, sq, row, cur, bad = 0, seen = 0, at = 0, pass;
            if (tr < 0) { printf("pan: a channel without a track FAIL\n"); fails++; continue; }
            cur = s->track[tr].pan;
            if (mode >= 2) {
                int want = mode == 3 ? ((tr & 3) == 0 || (tr & 3) == 3 ? -8 : 8) : 0;   /* the middle, as the chip; no_pan: the Amiga's sides */
                for (sq = 0; sq < s->seq_len; sq++) for (row = 0; row < s->blocks[s->seq[sq]]->rows; row++) {
                    const Cell *c = block_cell(s->blocks[s->seq[sq]], row, tr);
                    if (c->cmd == 0x2E || c->cmd2 == 0x2E) bad++;
                }
                if (bad || cur != want || s->track[tr].volume != 64) { printf("pan: mode %d changed track %d FAIL\n", mode, tr); fails++; }
                continue;
            }
            for (pass = 0; pass < 2; pass++)          /* twice: the song starts again with the last pan */
                for (at = sq = 0; sq < s->seq_len; sq++) for (row = 0; row < s->blocks[s->seq[sq]]->rows; row++, at++) {
                    const Cell *c = block_cell(s->blocks[s->seq[sq]], row, tr);
                    double ph = at * (double)r.row_samples;
                    int want;
                    while (ph >= 44100) ph -= 44100;
                    if (c->cmd == 0x2E) cur = (int8_t)c->arg;
                    if (c->cmd2 == 0x2E) cur = (int8_t)c->arg2;
                    if (ph > 32000 || (ph > 22050 - 1.0 * r.row_samples && ph < 22050 + 1.0 * r.row_samples)) continue;
                    want = r.chan[ci].ch ? 0 : ph < 22050 ? -16 : 16;
                    seen++;
                    if (cur != want) bad++;
                }
            if (bad || !seen) { printf("pan: mode %d channel %d on the wrong side in %d of %d rows FAIL\n", mode, r.chan[ci].ch + 1, bad, seen); fails++; }
            if (s->track[tr].volume != (r.chan[ci].ch ? 64 : 32)) { printf("pan: channel %d level %d FAIL\n", r.chan[ci].ch + 1, s->track[tr].volume); fails++; }
        }
        vgm_free(&v); buf_free(&b); song_free(s);
    }
    return fails;
}

/* the bass drum of an OPL's rhythm mode and the SSG of the Yamaha chips, against the original: a held bass drum
 * stops at its key-off and is as loud as on the chip; every volume of a quiet SSG voice comes out at its own level,
 * also a change right after the note starts (on the same row); the hardware envelope falls as on the chip */
static double rms_at(const int16_t *d, double t0, double t1)
{
    long i, a = (long)(t0 * 44100), b = (long)(t1 * 44100);
    double m = 0, q = 0;
    for (i = a; i < b; i++) m += (d[i * 2] + d[i * 2 + 1]) / 2.0;
    m /= b - a;
    for (i = a; i < b; i++) { double v = (d[i * 2] + d[i * 2 + 1]) / 2.0 - m; q += v * v; }
    return sqrt(q / (b - a));
}
static void cmd3(IlaBuf *b, int op, int r, int v) { buf_u8(b, (uint8_t)op); buf_u8(b, (uint8_t)r); buf_u8(b, (uint8_t)v); }
static void wait_n(IlaBuf *b, int n) { buf_u8(b, 0x61); buf_le16(b, (uint16_t)n); }
static int levels_test(void)
{
    static const struct { const char *name; int off, op; uint32_t clock; int per; } T[7] = {
        { "YM3812 bass drum", 0x50, 0x5A, 3579545, 0 }, { "YM2610 SSG", 0x4C, 0x58, 8000000, 284 },
        { "YM2608 SSG", 0x48, 0x56, 8000000, 284 }, { "YM2203 SSG", 0x44, 0x55, 4000000, 284 }, { "AY", 0x74, 0xA0, 1789773, 254 },
        { "YM2610 envelope", 0x4C, 0x58, 8000000, 284 }, { "AY envelope", 0x74, 0xA0, 1789773, 254 } };
    static const uint8_t vols[8] = { 9, 11, 10, 8, 7, 6, 5, 4 };
    int t, k, fails = 0;
    const uint32_t len = 44100 * 4;
    for (t = 0; t < 7; t++) {
        IlaBuf b;
        VgmFile v;
        VgmPlayer p;
        V2SOptions o;
        V2SReport r;
        Mixer m;
        Player *pl = (Player *)calloc(1, sizeof(Player));
        Song *s = song_new();
        int16_t *a = (int16_t *)calloc(len, 4), *c = (int16_t *)calloc(len, 4);
        char err[96];
        buf_init(&b);
        buf_put(&b, "Vgm ", 4); buf_zero(&b, 0x100 - 4);
        wr_le32(b.data + 0x08, 0x171); wr_le32(b.data + 0x34, 0x100 - 0x34);
        wr_le32(b.data + T[t].off, T[t].clock);
        if (!t) {
            cmd3(&b, 0x5A, 0xBD, 0x20); cmd3(&b, 0x5A, 0x30, 0x00); cmd3(&b, 0x5A, 0x33, 0x60); cmd3(&b, 0x5A, 0x50, 0x10); cmd3(&b, 0x5A, 0x53, 0x0C);
            cmd3(&b, 0x5A, 0x70, 0xF7); cmd3(&b, 0x5A, 0x73, 0xF0); cmd3(&b, 0x5A, 0x90, 0x77); cmd3(&b, 0x5A, 0x93, 0x48);
            cmd3(&b, 0x5A, 0xA6, 0x20); cmd3(&b, 0x5A, 0xB6, 0x0E);
/* a melodic voice for the last note */
            cmd3(&b, 0x5A, 0x40, 0x10); cmd3(&b, 0x5A, 0x20, 0x01); cmd3(&b, 0x5A, 0x23, 0x21); cmd3(&b, 0x5A, 0x43, 0x0C);
            cmd3(&b, 0x5A, 0x60, 0xF0); cmd3(&b, 0x5A, 0x63, 0xF0); cmd3(&b, 0x5A, 0x80, 0x0F); cmd3(&b, 0x5A, 0x83, 0x0F); cmd3(&b, 0x5A, 0xA0, 0x44);
            for (k = 0; k < 4; k++) {           /* as it is, without modulation (con 1), at the top level */
                cmd3(&b, 0x5A, 0xC6, k == 1); cmd3(&b, 0x5A, 0x53, k == 2 ? 0 : 0x0C);
                if (k < 3) cmd3(&b, 0x5A, 0xBD, 0x30); else cmd3(&b, 0x5A, 0xB0, 0x32);
                wait_n(&b, 22050);
                if (k < 3) cmd3(&b, 0x5A, 0xBD, 0x20); else cmd3(&b, 0x5A, 0xB0, 0x12);
                wait_n(&b, 22050);
            }
        } else {
            cmd3(&b, T[t].op, 7, 0x3E); cmd3(&b, T[t].op, 0, T[t].per & 255); cmd3(&b, T[t].op, 1, T[t].per >> 8);
            for (k = 0; k < 8 && t > 4; k++) {  /* a fall of half a second */
                int ep = (int)(0.5 * (t == 5 ? T[t].clock / 4 : T[t].clock) / 256);
                cmd3(&b, T[t].op, 11, ep & 255); cmd3(&b, T[t].op, 12, ep >> 8); cmd3(&b, T[t].op, 8, 0x10); cmd3(&b, T[t].op, 13, 0); wait_n(&b, 22050);
            }
            for (k = 0; k < 8 && t < 5; k++) {  /* a note at volume 2, the real one 4 ms later */
                cmd3(&b, T[t].op, 8, 2); wait_n(&b, 176); cmd3(&b, T[t].op, 8, vols[k]); wait_n(&b, 17640 - 176);
                cmd3(&b, T[t].op, 8, 0); wait_n(&b, 22050 - 17640);
            }
        }
        buf_u8(&b, 0x66);
        wr_le32(b.data + 0x04, b.size - 4); wr_le32(b.data + 0x18, len);
        v2s_defaults(&o);
        if (!pl || !a || !c || !vgm_parse(&v, b.data, b.size, err, sizeof(err)) || !vgm_to_song(&v, &o, s, &r)) { printf("levels: %s conversion FAIL\n", T[t].name); return fails + 1; }
        vgmplay_open(&p, &v, 44100); vgmplay_start(&p, 0, 0); vgmplay_render(&p, a, len); vgmplay_close(&p);
        for (k = 1; k <= MAX_INSTR; k++) if (s->instr[k].type == INST_CHIP) instr_render_chip(&s->instr[k], 44100, 0);
        mixer_init(&m, 44100, 1024); player_init(pl, s, &m); player_start(pl, PLAY_SONG, 0, 0, 0);
        { uint32_t at; for (at = 0; at < len; at += 1024) player_render(pl, c + at * 2, len - at > 1024 ? 1024 : len - at); }
        mixer_free(&m);
        for (k = 0; k < (t ? 8 : 4); k++) {
            double at = t ? k * 0.5 : k, la = rms_at(a, at + 0.12, at + 0.36), lc = rms_at(c, at + 0.12, at + 0.36), db = 20 * log10((lc + 1) / (la + 1));
            if (fabs(db) > 1.0 || la < 20) { printf("levels: %s note %d %+.1f dB FAIL\n", T[t].name, k + 1, db); fails++; }
            if (!t && rms_at(c, at + 0.75, at + 0.95) > lc * 0.05) { printf("levels: the bass drum goes on after its key-off FAIL\n"); fails++; }
        }
        vgm_free(&v); buf_free(&b); song_free(s); free(a); free(c); free(pl);
    }
    return fails;
}

/* keep only one chip (or part of it): vgm_test --isolate CHIPNAME PART in out
 * PART: all, fm, ssg, adpcma, adpcmb, dac */
static int part_of(const VgmEvent *e)
{
    /* 0 fm/main, 1 ssg, 2 adpcm-a, 3 adpcm-b, 4 dac */
    if (e->chip == VC_YM2203 || e->chip == VC_YM2610 || e->chip == VC_YM2608) {
        if (e->port == 0 && e->reg < 0x10) return 1;
        if (e->chip == VC_YM2610 && e->port == 0 && e->reg >= 0x10 && e->reg < 0x20) return 3;
        if (e->chip == VC_YM2610 && e->port == 1 && e->reg < 0x30) return 2;
    }
    if (e->chip == VC_YM2612 && e->port == 0 && (e->reg == 0x2A || e->reg == 0x2B)) return 4;
    return 0;
}

static int isolate(const char *chip, const char *part, const char *in, const char *out)
{
    uint32_t n, i;
    uint8_t *d = ila_load_file(in, &n);
    VgmFile v;
    IlaBuf b;
    char err[96];
    int c, want = -1, pnum = -1;
    static const char *parts[] = { "fm", "ssg", "adpcma", "adpcmb", "dac" };
    if (!d || !vgm_parse(&v, d, n, err, sizeof(err))) { printf("cannot parse %s\n", in); return 1; }
    for (c = 0; c < VC_COUNT; c++) if (!strcmp(vgm_chip_name((VgmChip)c), chip)) want = c;
    for (c = 0; c < 5; c++) if (!strcmp(parts[c], part)) pnum = c;
    if (want < 0) { printf("unknown chip %s\n", chip); return 1; }
    for (i = 0; i < v.nev; i++) {
        VgmEvent *e = &v.ev[i];
        if (e->kind == VE_WRITE) {
            int keep = e->chip == want && (pnum < 0 || part_of(e) == pnum);
            /* keep setup writes of the wanted chip that are not sound producing parts (timers, mode) */
            if (!keep && e->chip == want && pnum >= 0 && part_of(e) == 0 && (e->reg < 0x30 && e->reg != 0x28)) keep = 1;
            if (!keep) { e->kind = VE_WAIT; e->op = 0x61; e->val = 0; }
        } else if (e->kind == VE_RAW && e->op >= 0x80 && e->op <= 0x8F) {
            if (!(want == VC_YM2612 && (pnum < 0 || pnum == 4))) { e->kind = VE_WAIT; e->val = e->op & 15; e->op = 0x61; }
        }
    }
    /* drop the zero waits we created */
    for (i = 0; i < v.nev; ) {
        if (v.ev[i].kind == VE_WAIT && v.ev[i].val == 0 && v.ev[i].op == 0x61) { uint32_t j = i; while (j < v.nev && v.ev[j].kind == VE_WAIT && v.ev[j].val == 0 && v.ev[j].op == 0x61) j++; vgm_delete(&v, i, j - i); }
        else i++;
    }
    /* other chips stay declared but silent; clear their clocks so players skip them */
    for (c = 0; c < VC_COUNT && getenv("ILA_ISOLATE_DROP_CLOCKS"); c++) if (c != want) {
        static const uint8_t off[VC_COUNT] = { 0x0C, 0x10, 0x2C, 0x30, 0x38, 0x44, 0x48, 0x4C, 0x50, 0x54, 0x58, 0x5C, 0x74, 0x98, 0x9C, 0xB4, 0, 0xE8, 0x60, 0x84, 0x80, 0xA4, 0x90, 0, 0, 0 };
        if (off[c] && off[c] + 4u <= v.header_len) memset(v.header + off[c], 0, 4);
    }
    buf_init(&b);
    vgm_write(&v, &b);
    ila_save_file(out, b.data, b.size);
    buf_free(&b); vgm_free(&v); free(d);
    return 0;
}

/* Compact module: two SN76489 voices as one column of chords, the bass on another, an intro of four notes and a loop point.
 * The chords move together by a fifth and back: one sample serves them all. */
static void sn_tone(IlaBuf *b, int c, double hz)
{
    int n = (int)(3579545 / (32 * hz) + .5);
    buf_u8(b, 0x50); buf_u8(b, (uint8_t)(0x80 | c << 5 | (n & 15))); buf_u8(b, 0x50); buf_u8(b, (uint8_t)(n >> 4));
}
static void sn_vol(IlaBuf *b, int c, int v) { buf_u8(b, 0x50); buf_u8(b, (uint8_t)(0x90 | c << 5 | v)); }

static int compact_test(void)
{
    static const int root[4] = { 0, 7, 0, 5 };
    static V2SReport r;
    IlaBuf b;
    VgmFile v;
    V2SOptions o;
    V2COptions c;
    V2CReport cr, cs;
    Song *s = song_new();
    Mixer mx;
    Player p;
    char err[96];
    int16_t *out;
    uint32_t lp = 0;
    int i, k, fails = 0, loop = 0, jump = 0, left = 0;
    buf_init(&b);
    buf_put(&b, "Vgm ", 4); buf_zero(&b, 0x100 - 4);
    wr_le32(b.data + 0x08, 0x171); wr_le32(b.data + 0x0C, 3579545); wr_le32(b.data + 0x34, 0x100 - 0x34);
    for (k = 0; k < 3; k++) sn_vol(&b, k, 15);
    for (i = 0; i < 20; i++) {                          /* 20 chords of 1/4 s, a rest of 25 ms in each; back to the fifth one */
        double f = pow(2, root[i & 3] / 12.0);
        if (i == 4) lp = b.size;
        sn_tone(&b, 0, 440 * f); sn_tone(&b, 1, 554.37 * f); sn_tone(&b, 2, i & 1 ? 146.83 : 110);
        sn_vol(&b, 0, 2); sn_vol(&b, 1, 2); sn_vol(&b, 2, 0);
        wait_n(&b, 9922);
        for (k = 0; k < 3; k++) sn_vol(&b, k, 15);
        wait_n(&b, 1103);
    }
    buf_u8(&b, 0x66);
    wr_le32(b.data + 0x04, b.size - 4); wr_le32(b.data + 0x18, 20 * 11025);
    wr_le32(b.data + 0x1C, lp - 0x1C); wr_le32(b.data + 0x20, 16 * 11025);
    if (!vgm_parse(&v, b.data, b.size, err, sizeof err)) { printf("compact parse FAIL: %s\n", err); return 1; }
    v2s_defaults(&o);
    memset(&c, 0, sizeof c);
    if (!v2s_compact_propose(&v, &o, &r, &c)) { printf("compact propose FAIL: %s\n", r.msg); return 1; }
    for (i = k = 0; i < r.nchan; i++) k += r.chan[i].notes && c.col[i] < 4;
    if (k != 3) { printf("compact propose FAIL: %d channels of 3\n", k); fails++; }
    memset(&c, 0, sizeof c); memset(c.col, V2C_OUT, sizeof c.col); c.keep_order = 1;
    for (i = 0; i < r.nchan; i++) if (r.chan[i].ch < 3) c.col[i] = r.chan[i].ch < 2 ? 0 : 1;
    if (!v2s_compact(&v, &o, &c, s, &r, &cr)) { printf("compact FAIL: %s\n", r.msg); return 1; }
    printf("compact: %s\n", r.msg);
    if (s->tracks != 4 || cr.notes != 60 || cr.lost || cr.mixes != 1 || cr.sounds != 2 || !cr.fits) { printf("compact FAIL: %d tracks, %d notes, %d lost, %d chords, %d sounds\n", s->tracks, cr.notes, cr.lost, cr.mixes, cr.sounds); fails++; }
    for (i = 1; i <= cr.sounds; i++) loop += s->instr[i].smp.loop_len > 0;
    for (i = 1; i <= cr.sounds; i++) {   /* a square swings from 0 up: a sample that keeps that level thumps at every cut */
        const Sample *m = &s->instr[i].smp;
        double sum = 0, peak = 1;
        for (k = 0; k < (int)m->length; k++) { double v = m->data[k]; sum += v; if (fabs(v) > peak) peak = fabs(v); }
        if (m->length && fabs(sum / m->length) > .1 * peak) { printf("compact offset FAIL: sample %d sits at %.0f of peak %.0f\n", i, sum / m->length, peak); fails++; }
    }
    if (loop != 2) { printf("compact FAIL: %d sounds of 2 with a loop\n", loop); fails++; }
    for (i = 0; i < s->num_blocks; i++) for (k = 0; k < 4 * s->blocks[i]->rows; k++) { const Cell *q = block_cell(s->blocks[i], k / 4, k & 3); if (q->cmd2 == 0x0B) jump = q->arg2; }
    if (jump != 1) { printf("compact FAIL: goes back to block %d, not 1\n", jump); fails++; }
    out = (int16_t *)malloc(44100 * 9 * 4);
    mixer_init(&mx, 44100, 1024); player_init(&p, s, &mx); player_start(&p, PLAY_SONG, 0, 0, 0); player_render(&p, out, 44100 * 9);
    for (i = 0; i < 2; i++) {                           /* a chord sounds, and is silent in its rest: before and after the loop */
        static const double at[2] = { 2, 6 };
        double e = 0, ee = 0;
        int from = (int)(at[i] * 44100), n;
        for (n = from + 1000; n < from + 8000; n++) e += (double)out[n * 2] * out[n * 2] + (double)out[n * 2 + 1] * out[n * 2 + 1];
        for (n = from + 10500; n < from + 10900; n++) ee += (double)out[n * 2] * out[n * 2] + (double)out[n * 2 + 1] * out[n * 2 + 1];
        if (e < 1e9 || ee / 400 > e / 7000 * .01) { printf("compact FAIL: at %.2f s the notes %.0f, the rest after them %.0f\n", at[i], sqrt(e / 7000), sqrt(ee / 400)); fails++; }
    }
    player_stop(&p); mixer_free(&mx); free(out);
    c.max_bytes = (int)cr.size * 3 / 4;                 /* a limit: smaller, or said so */
    if (!v2s_compact(&v, &o, &c, s, &r, &cs) || cs.size >= cr.size || cs.fits != (cs.size <= (uint32_t)c.max_bytes)) { printf("compact FAIL: limit %d, %u bytes, fits %d\n", c.max_bytes, (unsigned)cs.size, cs.fits); fails++; }
    for (i = 0; i < r.nchan; i++) left += c.col[i] < 4;
    c.max_bytes = 0; memset(c.col, V2C_OUT, sizeof c.col);
    if (v2s_compact(&v, &o, &c, s, &r, &cs)) { printf("compact FAIL: no channel, and it converts (%d before)\n", left); fails++; }
    song_free(s); vgm_free(&v); buf_free(&b);
    return fails;
}

/* the song goes back to just after a chord that is early on its row: the chord is played again at the end, before the jump */
static int compact_loop_test(void)
{
    static V2SReport r;
    IlaBuf b;
    VgmFile v;
    V2SOptions o;
    V2COptions c;
    V2CReport cr;
    Song *s = song_new();
    char err[96];
    uint32_t lp = 0;
    int i, k, fails = 0, jump = 0, notes = 0;
    buf_init(&b);
    buf_put(&b, "Vgm ", 4); buf_zero(&b, 0x100 - 4);
    wr_le32(b.data + 0x08, 0x171); wr_le32(b.data + 0x0C, 3579545); wr_le32(b.data + 0x34, 0x100 - 0x34);
    for (k = 0; k < 3; k++) sn_vol(&b, k, 15);
    for (i = 0; i <= 40; i++) {                         /* a note every 1/4 s, two rows; the 9th and the 41st (its repeat) 1200 samples early */
        sn_tone(&b, 0, i & 1 ? 440 : 660); sn_vol(&b, 0, 0);
        if (i == 40) { wait_n(&b, 600); break; }
        if (i == 8) { wait_n(&b, 600); lp = b.size; wait_n(&b, 3700 + 600); } else wait_n(&b, 3700);
        sn_vol(&b, 0, 15);
        wait_n(&b, 11026 - 3700 - (i == 7 || i == 39 ? 1200 : 0));
    }
    buf_u8(&b, 0x66);
    wr_le32(b.data + 0x04, b.size - 4); wr_le32(b.data + 0x18, 40 * 11026 - 1200 + 600);
    wr_le32(b.data + 0x1C, lp - 0x1C); wr_le32(b.data + 0x20, 32 * 11026);
    if (!vgm_parse(&v, b.data, b.size, err, sizeof err)) { printf("compact loop parse FAIL: %s\n", err); return 1; }
    v2s_defaults(&o); o.row_samples = 5513;
    memset(&c, 0, sizeof c); memset(c.col, V2C_OUT, sizeof c.col); c.keep_order = 1;
    memset(&r, 0, sizeof r);
    if (!v2s_compact_propose(&v, &o, &r, &c)) { printf("compact loop propose FAIL: %s\n", r.msg); return 1; }
    c.both_sides = 1;
    if (!v2s_compact(&v, &o, &c, s, &r, &cr)) { printf("compact loop FAIL: %s\n", r.msg); return 1; }
    for (i = 0; i < s->num_blocks; i++) for (k = 0; k < 4 * s->blocks[i]->rows; k++) { const Cell *q = block_cell(s->blocks[i], k / 4, k & 3); if (q->cmd2 == 0x0B) jump = q->arg2; }
    /* one voice alone: it is doubled on the other side (tracks 1 and 4 left, 2 and 3 right), else one ear is mute */
    for (i = jump; i < s->num_blocks; i++) for (k = 0; k < s->blocks[i]->rows; k++) {
        int l = block_cell(s->blocks[i], k, 0)->note || block_cell(s->blocks[i], k, 3)->note;
        int r = block_cell(s->blocks[i], k, 1)->note || block_cell(s->blocks[i], k, 2)->note;
        notes += l || r;
        if (l != r) { printf("compact sides FAIL: block %d row %d plays on one side only\n", i, k); fails++; k = s->blocks[i]->rows - 1; }
    }
    if (jump != 1 || notes != 32) { printf("compact loop FAIL: back to block %d, %d notes of 32 from there to the end\n", jump, notes); fails++; }
    song_free(s); vgm_free(&v); buf_free(&b);
    return fails;
}

/* A driver's vibrato with a note slurred under it (no key on), and a scrap of a note that ends 2 ms into the next one
 * of its column: the slurred note must be there, the swing played by an effect, the scrap not made into a chord; a row
 * of 31 ms gets 4 ticks (up to 400 BPM) */
static void opn_freq(IlaBuf *b, int c, double semis)           /* a YM2612 at 7670453 Hz, block 4: semitones over A4 */
{
    int f = (int)(440 * pow(2, semis / 12) * 144 * (1 << 20) / 7670453 / 8 + .5);
    opn_w(b, 0, 0xA4 + c, 4 << 3 | f >> 8); opn_w(b, 0, 0xA0 + c, f & 255);
}
static int compact_driver_test(void)
{
    static V2SReport r;
    IlaBuf b;
    VgmFile v;
    V2SOptions o;
    V2COptions c;
    V2CReport cr;
    Song *s = song_new();
    char err[96];
    int i, k, fails = 0, vib = 0;
    uint32_t t = 0;
    Mixer mx;
    Player p;
    int16_t *out;
    double f1, f2;
    buf_init(&b);
    buf_put(&b, "Vgm ", 4); buf_zero(&b, 0x100 - 4);
    wr_le32(b.data + 0x08, 0x171); wr_le32(b.data + 0x2C, 7670453); wr_le32(b.data + 0x34, 0x100 - 0x34);
    opn_voice(&b, 0); opn_voice(&b, 1); opn_voice(&b, 2);
    opn_freq(&b, 0, 0); opn_w(&b, 0, 0x28, 0xF0);
    for (i = 0; i < 90; i++) {                          /* 13 ms a step, a swing of +-0.3 semitones every 12; +4 from step 45 */
        opn_freq(&b, 0, (i < 45 ? 0 : 4) + .3 * sin(i * 6.283185307 / 12));
        wait_n(&b, 576); t += 576;
    }
    opn_w(&b, 0, 0x28, 0); wait_n(&b, 4410);
    opn_freq(&b, 1, 7); opn_w(&b, 0, 0x28, 0xF1); wait_n(&b, 8000);          /* a note that goes on 13 ms ... */
    opn_freq(&b, 2, -5); opn_w(&b, 0, 0x28, 0xF2); wait_n(&b, 600);          /* ... into the next one */
    opn_w(&b, 0, 0x28, 1); wait_n(&b, 8820); opn_w(&b, 0, 0x28, 2); wait_n(&b, 4410);
    opn_freq(&b, 1, 7); opn_w(&b, 0, 0x28, 0xF1); wait_n(&b, 200);           /* a scrap on the same row as the next */
    opn_freq(&b, 2, -5); opn_w(&b, 0, 0x28, 0xF2); wait_n(&b, 88);
    opn_w(&b, 0, 0x28, 1); wait_n(&b, 8820); opn_w(&b, 0, 0x28, 2); wait_n(&b, 4410);
    t += 4410 + 8000 + 600 + 8820 + 4410 + 200 + 88 + 8820 + 4410;
    buf_u8(&b, 0x66);
    wr_le32(b.data + 0x04, b.size - 4); wr_le32(b.data + 0x18, t);
    if (!vgm_parse(&v, b.data, b.size, err, sizeof err)) { printf("compact driver parse FAIL: %s\n", err); return 1; }
    v2s_defaults(&o); o.row_samples = 1364;
    memset(&c, 0, sizeof c); memset(c.col, V2C_OUT, sizeof c.col); c.keep_order = 1;
    memset(&r, 0, sizeof r);
    vgm_analyse(&v, &o, &r);
    for (i = 0; i < r.nchan; i++) if (r.chan[i].ch < 3) c.col[i] = r.chan[i].ch ? 1 : 0;
    if (!v2s_compact(&v, &o, &c, s, &r, &cr)) { printf("compact driver FAIL: %s\n", r.msg); return 1; }
    for (i = 0; i < s->num_blocks; i++) for (k = 0; k < s->blocks[i]->rows; k++) {
        const Cell *q = block_cell(s->blocks[i], k, 0);
        vib += q->cmd == 0x04 || q->cmd == 0x14 || q->cmd == 0x06;
    }
    out = (int16_t *)malloc(44100 * 2 * 4);
    mixer_init(&mx, 44100, 1024); player_init(&p, s, &mx); player_start(&p, PLAY_SONG, 0, 0, 0); player_render(&p, out, 44100 * 2);
    f1 = pitch(out + 8000 * 2, 14000, 44100); f2 = pitch(out + 34000 * 2, 14000, 44100);
    if (fabs(12 * log(f2 / (f1 + 1e-9) + 1e-9) / log(2) - 4) > .8) { printf("compact legato FAIL: %.1f then %.1f Hz, the note slurred 4 semitones up under a vibrato is not there\n", f1, f2); fails++; }
    player_stop(&p); mixer_free(&mx); free(out);
    if (vib < 20) { printf("compact vibrato FAIL: %d rows with a vibrato\n", vib); fails++; }
    if (cr.mixes) { printf("compact overlap FAIL: %d chords made of notes that only run into each other\n", cr.mixes); fails++; }
    if (s->tpl != 4 || s->bpm <= 255 || s->bpm > 400) { printf("compact ticks FAIL: %d ticks a row, %d BPM\n", s->tpl, s->bpm); fails++; }
    song_free(s); vgm_free(&v); buf_free(&b);
    return fails;
}

/* A PSG note whose volume drops from 15 to 9 just before its loop and then is held: the loud half wave is over, and no level of it may stay.
 * A filter or a mean takes some ms to follow, and a loop taken there held that step for as long as the note lasted */
static int compact_psg_test(void)
{
    static const uint8_t init[][2] = { { 0, 0x38 }, { 1, 1 }, { 7, 0x3E }, { 8, 15 } };      /* YM2203 SSG, A = 200 Hz */
    static V2SReport r;
    IlaBuf b;
    VgmFile v;
    V2SOptions o;
    V2COptions c;
    V2CReport cr;
    Song *s = song_new();
    char err[96];
    int i, k, fails = 0, loops = 0;
    buf_init(&b);
    buf_put(&b, "Vgm ", 4); buf_zero(&b, 0x100 - 4);
    wr_le32(b.data + 0x08, 0x171); wr_le32(b.data + 0x44, 4000000); wr_le32(b.data + 0x34, 0x100 - 0x34);
    for (i = 0; i < 4; i++) cmd3(&b, 0x55, init[i][0], init[i][1]);
    wait_n(&b, 6500); cmd3(&b, 0x55, 8, 9); wait_n(&b, 61740); cmd3(&b, 0x55, 8, 0); wait_n(&b, 4410);
    buf_u8(&b, 0x66);
    wr_le32(b.data + 0x04, b.size - 4); wr_le32(b.data + 0x18, 6500 + 61740 + 4410);
    if (!vgm_parse(&v, b.data, b.size, err, sizeof err)) { printf("compact PSG parse FAIL: %s\n", err); return 1; }
    v2s_defaults(&o);
    memset(&c, 0, sizeof c); memset(c.col, V2C_OUT, sizeof c.col); c.keep_order = 1;
    memset(&r, 0, sizeof r);
    vgm_analyse(&v, &o, &r);
    for (i = 0; i < r.nchan; i++) if (r.chan[i].ch == 6) c.col[i] = 0;
    if (!v2s_compact(&v, &o, &c, s, &r, &cr)) { printf("compact PSG FAIL: %s\n", r.msg); return 1; }
    for (i = 1; i <= cr.sounds; i++) {
        const Sample *m = &s->instr[i].smp;
        double sum = 0, peak = 1;
        if (!m->loop_len) continue;
        loops++;
        for (k = 0; k < (int)m->loop_len; k++) { double x = m->data[m->loop_start + k]; sum += x; if (fabs(x) > peak) peak = fabs(x); }
        if (fabs(sum / m->loop_len) > .1 * peak) { printf("compact PSG FAIL: the loop of sample %d sits at %.0f of peak %.0f\n", i, sum / m->loop_len, peak); fails++; }
    }
    if (!loops) { printf("compact PSG FAIL: no loop to look at (%d sounds)\n", cr.sounds); fails++; }
    song_free(s); vgm_free(&v); buf_free(&b);
    return fails;
}

/* Instruments only: the instruments go into the empty slots of the song open, and keep their link to the VGM */
static int take_test(void)
{
    Song *dst = song_new(), *src = song_new();
    static const uint8_t vgm[] = "Vgm fake file for the link";
    int16_t d[64];
    int fails = 0, left = -1, got, i;
    for (i = 0; i < 64; i++) d[i] = (int16_t)(i * 100);
    if (!dst || !src) return 1;
    instr_set_sample(&dst->instr[1], d, 64, 8000);          /* slot 1 is taken: they go to 2, 3 */
    instr_set_sample(&src->instr[1], d, 64, 11025);
    instr_set_sample(&src->instr[4], d, 32, 22050);
    src->instr[4].src.vgm = (uint8_t)v2s_source_add(src, "/somewhere/song.vgm", vgm, sizeof vgm, 1);
    got = v2s_take_instruments(dst, src, 0, NULL, &left);
    if (got != 2 || left != 0) { printf("take instruments: %d taken, %d left FAIL\n", got, left); fails++; }
    if (dst->instr[2].smp.base_rate != 11025 || dst->instr[3].smp.base_rate != 22050 || dst->instr[1].smp.base_rate != 8000) {
        printf("take instruments: slots FAIL\n"); fails++;
    }
    if (dst->instr[3].src.vgm != 1 || dst->nvsrc != 1 || dst->vsrc[0].data || strcmp(dst->vsrc[0].path, "/somewhere/song.vgm")) {
        printf("take instruments: VGM link FAIL\n"); fails++;
    }
    if (src->instr[1].type != INST_EMPTY || src->instr[4].smp.data) { printf("take instruments: source not emptied FAIL\n"); fails++; }
    {   /* a link no instrument uses any more is not saved */
        IlaBuf b;
        Song *t = song_new();
        char err[80];
        int k;
        for (k = 0; k < 2 && t; k++) {
            if (k) dst->instr[3].src.vgm = 0;
            buf_init(&b);
            song_clear(t);
            if (!ilmd_save_mem(dst, &b) || !ilmd_load_mem(t, b.data, (uint32_t)b.size, err, sizeof err)) { printf("take instruments: save FAIL\n"); fails++; }
            else if ((k == 0 && (t->nvsrc != 1 || t->instr[3].src.vgm != 1)) || (k == 1 && t->nvsrc != 0)) {
                printf("take instruments: saved links %d (pass %d) FAIL\n", t->nvsrc, k); fails++;
            }
            buf_free(&b);
        }
        song_free(t);
    }
    song_free(dst); song_free(src);
    return fails;
}

int main(int argc, char **argv)
{
    int i, fails = 0;
    if (argc == 6 && !strcmp(argv[1], "--isolate")) return isolate(argv[2], argv[3], argv[4], argv[5]);
    if (argc == 2 && !strcmp(argv[1], "--synthetic")) {
        fails = synthetic() + first_note() + pan_test() + levels_test() + compact_test() + compact_loop_test() + compact_driver_test() + compact_psg_test() + take_test();
        printf(fails ? "vgm synthetic: %d FAILURES\n" : "vgm synthetic: all ok\n", fails);
        return fails != 0;
    }
    for (i = 1; i < argc; i++) {
        uint32_t n, rawn;
        uint8_t *d = ila_load_file(argv[i], &n), *raw;
        VgmFile v;
        IlaBuf b;
        char err[96];
        int c, writes = 0, same;
        const char *base = strrchr(argv[i], '/') ? strrchr(argv[i], '/') + 1 : argv[i];
        if (!d) { printf("%s: cannot read\n", argv[i]); fails++; continue; }
        if (!vgm_parse(&v, d, n, err, sizeof(err))) { printf("%-40.40s PARSE FAIL: %s\n", base, err); fails++; free(d); continue; }
        raw = ila_is_gzip(d, n) ? ila_gunzip(d, n, &rawn) : (rawn = n, d);
        buf_init(&b);
        vgm_write(&v, &b);
        same = b.size == rawn && !memcmp(b.data, raw, rawn);
        if (!same) {
            uint32_t k = 0;
            while (k < b.size && k < rawn && b.data[k] == raw[k]) k++;
            printf("%-40.40s ROUND TRIP DIFF at %lX (sizes %lu/%lu)\n", base, (unsigned long)k, (unsigned long)b.size, (unsigned long)rawn);
            fails++;
        }
        for (c = 0; c < (int)v.nev; c++) writes += v.ev[c].kind == VE_WRITE;
        printf("%-40.40s v%X %6.1fs loop %s ev %7lu wr %7d unsup %4d |", base, v.version,
               v.total_samples / 44100.0, v.loop_ev >= 0 ? "yes" : "no ", (unsigned long)v.nev, writes, v.unsupported);
        for (c = 0; c < VC_COUNT; c++) if (v.clock[c]) printf(" %s%s", vgm_chip_name((VgmChip)c), v.dual[c] ? "x2" : "");
        printf("%s\n", same ? "" : "  <-- diff");
        if (i == 1) printf("    GD3: \"%s\" / \"%s\" / %s / %s\n", v.title, v.game, v.system, v.author);
        if (raw != d) free(raw);
        buf_free(&b);
        vgm_free(&v);
        free(d);
    }
    printf(fails ? "vgm: %d FAILURES\n" : "vgm: all ok\n", fails);
    return fails != 0;
}
