/*
 * ilarender - IlaMED host tool (tests and batch conversion)
 *
 *   ilarender render <song.ilmd|.mod> <out.wav> [max_seconds]
 *   ilarender tomod  <song> <out.mod> [mk4|8chn|tick]
 *   ilarender toilmd <song> <out.ilmd>
 *   ilarender join   <out.ilmd|out.mod> <song> [song ...]   one project from several files (shared instruments)
 *   ilarender bake   <song> <out.ilb> [a500 Hz]   the compact game music file (player/ilb.h); the Amiga 500 player's
 *                                                mixing rate (default 11015)
 *   ilarender a500   <in.ilb> <out.wav> [song] [seconds] [mixing period] [channels]   what an A500 plays (68000 player)
 *   ilarender ilbplay <in.ilb> <out.wav> [song] [seconds]   play it with the C player
 *   ilarender info   <song>             the songs of the project and its instruments
 *   (ILA_SONG=n renders / tomod-s the project's song n)
 *   ilarender compact <in.vgm> <out.ilmd> [columns] [KB]   a 4-channel module for games, its samples whole chords.
 *                                                columns: "3;8,7,6;5;2" = the chip's channels on Paula 1-4, from 1
 *                                                (the first three are arranged to balance left and right); after a
 *                                                channel -7 = dB, * = kept whole; "name:ch" for another chip ("name#2:ch": the second of that kind).
 *                                                Five to eight columns = as many tracks, mixed by the player (AGA
 *                                                machines): 5 plays on Paula 1 with column 1, 6 on 2, 7 on 3, 8 on 4
 *   (ILA_LINEAR=1 ilarender ilbplay ...: the player's mixer that interpolates, ilb_set_linear)
 *   ilarender remix <in.vgm> <out.ilmd> [KB] [columns] [sfx]   a compact remix: the music played again with single-cycle
 *            waves and short excerpts. KB: the ILBK file's limit (default 50, 0 = none). columns: "bass;melody;chords+;sacrificial"
 *            with channels as for compact ("-" = proposed), "+" after a column = its channels sound together, mixed from the chip (as compact; "+" alone = proposed, harmony mixed), "*" = that
 *            channel's sounds whole, "~" = its waves may move: where the chip's timbre changes while a note sounds, a row of the chip's own cycles
 *            that the loop walks over ("~" alone or "+~" = every channel). sfx: the Paula channel (1-4, default 4) of the fourth column, the one a game may steal.
 *   ilarender gamehq <folder of VGMs> <new folder>   a whole game for machines that mix in software (RTG, FamiOS): every
 *                                                VGM converted in full at 44100 Hz (.ilmd and .ilb), then a table: tracks,
 *                                                KB, level against the original, peak
 *   ilarender demo   <out.ilmd>        build a demo song with chip instruments
 *   ilarender wsgrom <rom.zip|prom> [out.ilmd]   the 8 Namco WSG waves of a game's sound PROM (MAME's zip): printed,
 *                                                and as chip instruments 01-08 of a new project (the Chip Lab's "ROM waves...")
 *
 * License: GPL-2.0-or-later
 */
#include "../core/fmt_bake.h"
#include "../core/fmt_stream.h"
#include "a500.h"
#include "../player/ilb.h"
#include "vgm/v2s_assist.h"
#include "vgm/vgmplay.h"
#include "ila_math.h"
#include "vgm/vgm2song.h"
#include "vgm/v2s_compact.h"
#include "vgm/v2s_remix.h"
#include "song.h"
#include "player.h"
#include "fmt_ilamed.h"
#include "chiplab.h"
#include "fmt_mod.h"
#include "fmt_med.h"
#include "fmt_medexp.h"
#include "../core/spc/spc.h"
#include <stdio.h>
#include <dirent.h>
#include <math.h>
#include <sys/stat.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>

#define RATE 44100

static int load_any(Song *s, const char *path)
{
    uint32_t size;
    uint8_t *d = ila_load_file(path, &size);
    char err[128] = "";
    int ok = 0;
    if (!d) { fprintf(stderr, "cannot read %s\n", path); return 0; }
    if (ilmd_probe(d, size)) ok = ilmd_load_mem(s, d, size, err, sizeof err);
    else if (mod_probe(d, size)) ok = mod_import_mem(s, d, size, err, sizeof err);
    else if (med_probe(d, size)) {
        MedReport rep;
        ok = med_import_mem(s, d, size, &rep, err, sizeof err);
        if (ok && getenv("ILA_MED_REPORT")) { char t[1024]; med_report_text(&rep, t, sizeof t); fputs(t, stderr); }
    }
    else strcpy(err, "unknown format");
    free(d);
    if (!ok) fprintf(stderr, "%s: %s\n", path, err);
    return ok;
}

static int write_wav(const char *fn, const int16_t *s, uint32_t frames, uint32_t rate)
{
    IlaBuf b;
    int ok;
    buf_init(&b);
    buf_put(&b, "RIFF", 4); buf_le32(&b, 36 + frames * 4); buf_put(&b, "WAVEfmt ", 8);
    buf_le32(&b, 16); buf_le16(&b, 1); buf_le16(&b, 2); buf_le32(&b, rate); buf_le32(&b, rate * 4);
    buf_le16(&b, 4); buf_le16(&b, 16); buf_put(&b, "data", 4); buf_le32(&b, frames * 4);
    {
        uint32_t i;
        for (i = 0; i < frames * 2; i++) buf_le16(&b, (uint16_t)s[i]);
    }
    ok = !b.error && ila_save_file(fn, b.data, b.size);
    buf_free(&b);
    return ok;
}

/* midi: play block 0 (looping, as OctaMED's Play Block) and print the MIDI messages with their time */
static uint64_t midi_base;
static uint32_t midi_rate;
static void midi_print(void *ud, const uint8_t *msg, int len, uint32_t frame)
{
    int i;
    (void)ud;
    printf("%.4f", (double)(midi_base + frame) / midi_rate);
    for (i = 0; i < len; i++) printf(" %02X", msg[i]);
    printf("\n");
}

static int cmd_midi(const char *in, double secs)
{
    Song *s = song_new();
    Mixer m;
    Player p;
    static int16_t pcm[2 * 512];
    if (!load_any(s, in)) return 1;
    midi_rate = RATE;
    mixer_init(&m, RATE, 1024);
    player_init(&p, s, &m);
    p.midi_out = midi_print;
    player_start(&p, PLAY_BLOCK, 0, 0, 0);
    {   /* 64-frame steps: the stop lands within 1.5 ms of secs */
        uint64_t end = (uint64_t)(secs * RATE);
        for (midi_base = 0; midi_base + 64 <= end; midi_base += 64) player_render(&p, pcm, 64);
    }
    player_stop(&p);
    mixer_free(&m);
    song_free(s);
    return 0;
}

static int cmd_render(const char *in, const char *out, int maxsec)
{
    Song *s = song_new();
    Mixer m;
    Player p;
    int16_t *pcm;
    uint32_t rate = getenv("ILA_RATE") ? (uint32_t)atoi(getenv("ILA_RATE")) : RATE;   /* debug: other mix rates */
    uint32_t max = (uint32_t)maxsec * rate, pos = 0;
    int i;
    if (!load_any(s, in)) return 1;
    if (getenv("ILA_SONG") && !song_select(s, atoi(getenv("ILA_SONG")))) { fprintf(stderr, "no such song\n"); return 1; }
    for (i = 1; i <= MAX_INSTR; i++) if (s->instr[i].type == INST_CHIP) instr_render_chip(&s->instr[i], rate, 0);
    if (getenv("ILA_SOLO")) {                 /* debug: hear one track only */
        int solo = atoi(getenv("ILA_SOLO"));
        for (i = 0; i < MAX_TRACKS; i++) s->track[i].mute = i != solo;
    }
    mixer_init(&m, rate, 1024);
    if (getenv("ILA_INTERP")) m.interp = atoi(getenv("ILA_INTERP"));   /* 0 nearest .. 3 sinc */
    if (getenv("ILA_SEP")) m.stereo_sep = atoi(getenv("ILA_SEP"));     /* stereo separation 0..16 */
    player_init(&p, s, &m);
    pcm = (int16_t *)malloc(max * 4);
    player_start(&p, PLAY_SONG, 0, 0, 0);
    while (pos < max && !p.ended && p.mode != PLAY_STOP) {
        uint32_t n = max - pos > 1024 ? 1024 : max - pos;
        player_render(&p, pcm + pos * 2, n);
        pos += n;
        if (getenv("ILA_POS")) {                  /* debug: when each sequence position starts */
            static int last = -1;
            if (p.vis_seq != last) { last = p.vis_seq; fprintf(stderr, "%8.3f s  seq %3d  block %3d  bpm %d tpl %d\n", pos / (double)rate, p.vis_seq, p.vis_block, p.bpm, p.tpl); }
        }
    }
    printf("rendered %u frames (%.2f s)\n", pos, pos / (double)rate);
    write_wav(out, pcm, pos, rate);
    free(pcm);
    mixer_free(&m);
    song_free(s);
    return 0;
}

static int cmd_tomod(const char *in, const char *out, const char *fmt)
{
    Song *s = song_new();
    ModExportOpts o;
    ModWarnings w;
    int i, ok;
    if (!load_any(s, in)) return 1;
    modexp_default_opts(&o, s);
    if (fmt && !strcmp(fmt, "mk4")) o.format = MODEXP_MK4;
    if (fmt && !strcmp(fmt, "8chn")) o.format = MODEXP_8CHN;
    if (fmt && !strcmp(fmt, "tick")) o.format = MODEXP_TICK;
    ok = mod_export(s, &o, out, &w);
    for (i = 0; i < w.count; i++) printf("warning: %s\n", w.msg[i]);
    song_free(s);
    return ok ? 0 : 1;
}

static int cmd_wsgrom(const char *in, const char *out)
{
    uint32_t n, i;
    uint8_t *d = ila_load_file(in, &n);
    ChipPatch p[8];
    char found[80], msg[96], label[16];
    const char *b = strrchr(in, '/');
    int w, k;
    if (!d) { fprintf(stderr, "cannot read %s\n", in); return 1; }
    snprintf(label, sizeof label, "%s", b ? b + 1 : in);
    if (strchr(label, '.')) *strchr(label, '.') = 0;
    if (!chiplab_wsg_rom(d, n, label, p, found, sizeof found, msg, sizeof msg)) { fprintf(stderr, "%s: %s\n", in, msg); free(d); return 1; }
    free(d);
    printf("%s: sound PROM %s\n", in, found);
    for (w = 0; w < 8; w++) {
        printf("wave %d:", w);
        for (i = 0; i < 32; i++) printf(" %X", (unsigned)((p[w].u.wave.wave[i] + 128) >> 4));
        printf("\n");
    }
    if (out) {
        Song *s = song_new();
        int ok;
        k = chiplab_to_song(s, 1, p, 8, 25, 800, 400, 22050, NULL);
        ok = k == 8 && ilmd_save(s, out);
        song_free(s);
        if (!ok) { fprintf(stderr, "cannot write %s\n", out); return 1; }
        printf("%s: 8 chip instruments\n", out);
    }
    return 0;
}

static int cmd_toilmd(const char *in, const char *out)
{
    Song *s = song_new();
    int ok;
    if (!load_any(s, in)) return 1;
    ok = ilmd_save(s, out);
    song_free(s);
    return ok ? 0 : 1;
}

static int cmd_tomed(const char *in, const char *out, int ver)
{
    Song *s = song_new();
    MedExportReport rep;
    char err[128], text[2048];
    int ok;
    if (!load_any(s, in)) return 1;
    ok = med_export(s, ver, out, &rep, err, sizeof err);
    if (!ok) fprintf(stderr, "%s\n", err);
    else { med_export_report_text(&rep, text, sizeof text); fputs(text, stderr); }
    song_free(s);
    return ok ? 0 : 1;
}

/* A small demo exercising chip instruments and effects */
/* an SPC as the chip plays it, echo included; ILA_SPC_VOICES=1,3: those voices only (tools/premix/strict.py) */
static int cmd_spcwav(const uint8_t *d, uint32_t n, const char *out, int sec)
{
    const char *e = getenv("ILA_SPC_VOICES");
    uint32_t frames = (uint32_t)sec * 32000;
    int16_t *o = (int16_t *)malloc((size_t)frames * 4 + 4);
    int keep = e ? 0 : 0xFF, ok;
    for (; e && *e; e++) if (*e >= '1' && *e <= '8') keep |= 1 << (*e - '1');
    ok = o && spc_render(d, n, o, frames, 0xFF & ~keep) && write_wav(out, o, frames, 32000);
    free(o);
    return ok ? 0 : 1;
}

static int cmd_vgm(const char *in, const char *out, int maxsec)
{
    {
        uint32_t sn;
        uint8_t *sd = ila_load_file(in, &sn);
        if (sd && spc_probe(sd, sn)) { const int r = cmd_spcwav(sd, sn, out, maxsec); free(sd); return r; }
        free(sd);
    }
    uint32_t n, frames, rate = 44100;
    uint8_t *d = ila_load_file(in, &n);
    VgmFile v;
    VgmPlayer p;
    char err[96];
    int16_t *buf;
    if (!d) { fprintf(stderr, "cannot read %s\n", in); return 1; }
    if (!vgm_parse(&v, d, n, err, sizeof(err))) { fprintf(stderr, "%s: %s\n", in, err); free(d); return 1; }
    free(d);
    VgmFile opl;
    /* one channel only: by the chips and numbers the conversions use */
    const VgmFile *play = getenv("ILA_VGM_ONLY") || getenv("ILA_VGM_VIEW") ? vgm_opl_view(&v, &opl) : &v;
    if (!vgmplay_open(&p, play, rate)) { fprintf(stderr, "player init failed\n"); vgm_free(&v); return 1; }
    frames = (uint32_t)((uint64_t)v.total_samples * rate / 44100);
    if (frames > (uint32_t)maxsec * rate) frames = (uint32_t)maxsec * rate;
    buf = (int16_t *)malloc((size_t)frames * 4);
    vgmplay_start(&p, 0, 0);
    if (getenv("ILA_VGM_ONLY")) {             /* debug: "chip,inst,ch" = hear one channel only */
        int oc = -1, oi = 0, och = 0, c, i;
        sscanf(getenv("ILA_VGM_ONLY"), "%d,%d,%d", &oc, &oi, &och);
        if (oc == VC_YM3812 && !play->clock[VC_YM3812]) oc = VC_YM3526;
        for (c = 0; c < VC_COUNT; c++)
            for (i = 0; i < 2; i++) {
                uint32_t keep = c == oc && i == oi ? 1u << (c == VC_YM2612 && och == 6 ? 5 : och) : 0;
                vgmplay_set_mute(&p, (VgmChip)c, i, 0x3FFFF & ~keep);
            }
    }
    vgmplay_render(&p, buf, frames);
    write_wav(out, buf, frames, rate);
    printf("%s: %.1f s, %lu events%s\n", in, frames / (double)rate, (unsigned long)v.nev,
           p.missing ? " (some chips have no core)" : "");
    free(buf);
    vgmplay_close(&p);
    vgm_opl_view_free(play, &opl);
    vgm_free(&v);
    return 0;
}

static void print_progress(void *ud, int percent) { (void)ud; fprintf(stderr, "progress %d %ld\n", percent, (long)clock()); }

static int cmd_compact(const char *in, const char *out, const char *cols, int kb)
{
    uint32_t n;
    uint8_t *d = ila_load_file(in, &n);
    VgmFile v;
    V2SOptions o;
    static V2SReport r;
    V2COptions c;
    V2CReport cr;
    Song *s;
    char err[96];
    V2CSource src;
    char msg[200];
    int i, col = 0, ok, mchip = 0, spc;
    spc = d && spc_probe(d, n);
    if (!spc && (!d || !vgm_parse(&v, d, n, err, sizeof(err)))) { fprintf(stderr, "cannot read %s\n", in); free(d); return 1; }
    if (!spc) free(d), d = NULL;
    v2s_defaults(&o);
    if (getenv("ILA_V2C_ROW")) o.row_samples = (uint32_t)atoi(getenv("ILA_V2C_ROW"));
    if (getenv("ILA_PROGRESS")) o.progress = print_progress;
    if (spc) {                            /* channels are the eight voices; the SPC's bytes stay until the end */
        memset(&v, 0, sizeof v);
        if (!spc_compact_open(d, n, 0, &src, &r, msg, sizeof msg)) { fprintf(stderr, "%s\n", msg); free(d); return 1; }
        spc_compact_echo(&src, getenv("ILA_SPC_DRY") == NULL);
        printf("%s\n", msg);
    } else vgm_analyse(&v, &o, &r);
    memset(&c, 0, sizeof c); memset(c.col, V2C_OUT, sizeof c.col);
    c.max_bytes = kb * 1000; c.keep_order = getenv("ILA_V2C_ORDER") != NULL;
    c.both_sides = getenv("ILA_V2C_BOTH") != NULL;
    if (getenv("ILA_V2C_ZONE")) c.zone = atoi(getenv("ILA_V2C_ZONE"));
    c.by_length = getenv("ILA_V2C_LEN") != NULL;
    if (getenv("ILA_V2C_ZONE_COLS")) {
        const char *z;
        for (z = getenv("ILA_V2C_ZONE_COLS"); *z; z++) if (*z >= '1' && *z <= '8') c.zone_cols |= 1 << (*z - '1');
    }
    if (getenv("ILA_V2C_RATE")) c.rate = atoi(getenv("ILA_V2C_RATE"));
    if (getenv("ILA_V2C_ATTACK")) c.attack_ms = atoi(getenv("ILA_V2C_ATTACK"));
    if (getenv("ILA_V2C_KEEP")) c.keep_ms = atoi(getenv("ILA_V2C_KEEP"));
    if (!cols || !strcmp(cols, "auto")) {  /* the proposal */
        cols = "";
        if (!(spc ? v2s_compact_propose_src(&src, &o, &r, &c) : v2s_compact_propose(&v, &o, &r, &c))) { fprintf(stderr, "%s\n", r.msg); vgm_free(&v); return 1; }
        for (col = 0; col < 4; col++) { printf("%s", col ? " |" : "columns:"); for (i = 0; i < r.nchan; i++) if (c.col[i] == col) printf(" %s", r.chan[i].name); }
        printf("\n");
    }
    {   /* a bare number is a channel of the chip that plays most notes */
        int cnt[VC_COUNT] = { 0 };
        for (i = 0; i < r.nchan; i++) cnt[r.chan[i].chip] += r.chan[i].notes;
        for (i = 0; i < VC_COUNT; i++) if (cnt[i] > cnt[mchip]) mchip = i;
    }
    while (*cols) {
        char name[16] = ""; int ch = 0, l = 0, found = -1;
        if (*cols == ';') { col++; cols++; continue; }
        if (*cols == ',' || *cols == ' ') { cols++; continue; }
        if (sscanf(cols, "%15[^:;,]:%d%n", name, &ch, &l) != 2) { name[0] = 0; if (sscanf(cols, "%d%n", &ch, &l) != 1) break; }
        {   /* "name#2": the second chip of that kind */
            char *h = strchr(name, '#');
            int inst = -1;
            if (h) { inst = atoi(h + 1) - 1; *h = 0; }
            for (i = 0; i < r.nchan && found < 0; i++) if (r.chan[i].ch == ch - 1 && (inst < 0 || r.chan[i].inst == inst) && (name[0] ? !strcmp(name, vgm_chip_name(r.chan[i].chip)) : (int)r.chan[i].chip == mchip)) found = i;
            if (h) *h = '#';
        }
        cols += l;
        if (found < 0 || col >= V2C_COLS) { fprintf(stderr, "no channel %s%s%d, or more than eight columns\n", name, name[0] ? ":" : "", ch); vgm_free(&v); return 1; }
        c.col[found] = (uint8_t)col;
        if (col >= c.ncol) c.ncol = col + 1;
        if (*cols == '-') { char *e; c.db[found] = (int8_t)strtol(cols, &e, 10); cols = e; }
        if (*cols == '*') { c.whole[found] = 1; cols++; }
    }
    s = song_new();
    ok = spc ? v2s_compact_src(&src, &o, &c, s, &r, &cr) : v2s_compact(&v, &o, &c, s, &r, &cr);
    printf("%s\n", r.msg);
    if (ok) printf("row %u samples, BPM %.2f, TPL %d, %d rows, samples step %d, lost %d, size %u%s\n", (unsigned)r.row_samples, r.bpm, r.tpl, r.rows, cr.step, cr.lost, (unsigned)cr.size, cr.fits ? "" : " (over the limit)");
    if (ok) ok = ilmd_save(s, out);
    song_free(s); vgm_free(&v);
    if (spc) spc_compact_close(&src), free(d);
    return ok ? 0 : 1;
}

static int cmd_remix(const char *in, const char *out, int kb, const char *cols, int sfx)
{
    uint32_t n;
    uint8_t *d = ila_load_file(in, &n);
    VgmFile v;
    V2SOptions o;
    static V2SReport r;
    static V2ROptions c;
    static V2RReport rr;
    Song *s;
    char err[96];
    int i, col = 0, ok, mchip = 0;
    if (!d || !vgm_parse(&v, d, n, err, sizeof(err))) { fprintf(stderr, "cannot read %s\n", in); free(d); return 1; }
    free(d);
    v2s_defaults(&o);
    if (getenv("ILA_RMX_ROW")) o.row_samples = (uint32_t)atoi(getenv("ILA_RMX_ROW"));
    vgm_analyse(&v, &o, &r);
    memset(c.col, V2R_OUT, sizeof c.col);
    c.max_bytes = kb * 1000; c.sfx = sfx >= 1 && sfx <= 4 ? sfx - 1 : 3;
    if (cols && (!strcmp(cols, "+") || !strcmp(cols, "+~"))) c.chords[2] = 1;      /* proposed, the harmony mixed from the chip */
    if (cols && (!strcmp(cols, "~") || !strcmp(cols, "+~") || !strcmp(cols, "-~"))) memset(c.move, 1, sizeof c.move);
    if (cols && strcmp(cols, "+") && strcmp(cols, "-") && strcmp(cols, "auto") && strcmp(cols, "~") && strcmp(cols, "+~") && strcmp(cols, "-~")) {
        int cnt[VC_COUNT] = { 0 };
        c.given = 1;
        for (i = 0; i < r.nchan; i++) cnt[r.chan[i].chip] += r.chan[i].notes;
        for (i = 0; i < VC_COUNT; i++) if (cnt[i] > cnt[mchip]) mchip = i;
        while (*cols) {                   /* channels as for compact */
            char name[16] = "", *h;
            int ch = 0, l = 0, found = -1, inst = -1;
            if (*cols == ';') { col++; cols++; continue; }
            if (*cols == ',' || *cols == ' ') { cols++; continue; }
            if (*cols == '+') { if (col < 4) c.chords[col] = 1; cols++; continue; }
            if (sscanf(cols, "%15[^:;,]:%d%n", name, &ch, &l) != 2) { name[0] = 0; if (sscanf(cols, "%d%n", &ch, &l) != 1) break; }
            h = strchr(name, '#');
            if (h) { inst = atoi(h + 1) - 1; *h = 0; }
            for (i = 0; i < r.nchan && found < 0; i++) if (r.chan[i].ch == ch - 1 && (inst < 0 || r.chan[i].inst == inst) && (name[0] ? !strcmp(name, vgm_chip_name(r.chan[i].chip)) : (int)r.chan[i].chip == mchip)) found = i;
            cols += l;
            if (found < 0 || col >= 4) { fprintf(stderr, "no channel %s%s%d, or more than four columns\n", name, name[0] ? ":" : "", ch); vgm_free(&v); return 1; }
            c.col[found] = (uint8_t)col;
            if (*cols == '-') { char *e; c.db[found] = (int8_t)strtol(cols, &e, 10); cols = e; }
            while (*cols == '*' || *cols == '~') { if (*cols == '*') c.whole[found] = 1; else c.move[found] = 1; cols++; }
        }
    }
    s = song_new();
    ok = v2s_remix(&v, &o, &c, s, &r, &rr);
    printf("%s\n", r.msg);
    if (ok) {
        printf("row %u samples, BPM %.2f, TPL %d, %d rows, step %d\n", (unsigned)r.row_samples, r.bpm, r.tpl, r.rows, rr.step);
        for (col = 0; col < 4; col++) {
            printf("column %d%s%s:", col + 1, c.chords[col] ? " (mixed from the chip)" : "", col == V2R_SFX ? " (may be stolen)" : "");
            for (i = 0; i < r.nchan; i++) if (c.col[i] == col) printf(" [%s]", r.chan[i].name);
            for (i = 0; i < r.nchan; i++) if (c.col[i] == col) break;
            if (i < r.nchan) printf("  -> Paula channel %d", rr.track[i] + 1);
            printf("\n");
        }
        for (i = 0; i < r.nchan; i++) if (rr.notes[i]) {
            int own = rr.lead[i] < rr.heard[i] ? rr.lead[i] : rr.heard[i];
            printf("  %-18s %5d notes: %5d as a track's note, %5d through a chord or another part, %5d lost%s%s", r.chan[i].name, rr.notes[i], own, rr.heard[i] - own, rr.notes[i] - rr.heard[i],
                   rr.drum[i] ? ", percussion" : "", c.col[i] != V2R_OUT ? "" : own ? ", no track of its own: in the others' silences" : ", left out");
            if (rr.twin[i] >= 0) printf(", doubles %s", r.chan[rr.twin[i]].name);
            printf("\n");
        }
        if (rr.mix_step >= 0) printf("  mix: samples step %d, %d notes on a row another takes\n", rr.mix_step, rr.mix_lost);
        for (i = 0; i < rr.nex; i++) {
            const V2RExcerpt *e = &rr.ex[i];
            if (e->rate) printf("  excerpt %-18s at %6.2f s: the chip %5.2f s, the track lets %5.2f, kept %5.2f at %5d Hz%s\n", r.chan[e->chan].name, e->at, e->chip, e->asked, e->kept, e->rate, e->looped ? ", its end looped" : "");
            else printf("  wave    %-18s at %6.2f s: a sample of the chip turned into a looped wave (the chip %5.2f s)\n", r.chan[e->chan].name, e->at, e->chip);
        }
        for (i = 0; i < rr.nmv; i++) {
            const V2RMoving *m = &rr.mv[i];
            printf("  moving  %-18s from %6.2f s: %2d windows, %3d ticks each, +%5d bytes, likeness %.2f, %4d notes, first at %6.2f s\n", r.chan[m->chan].name, m->at, m->windows, m->wait, m->bytes, m->change, m->notes, m->first);
        }
        ok = ilmd_save(s, out);
    }
    song_free(s); vgm_free(&v);
    return ok ? 0 : 1;
}

static int cmd_vgm2ilmd(const char *in, const char *out, int maxtr, uint32_t rowsmp)
{
    uint32_t n;
    uint8_t *d = ila_load_file(in, &n);
    VgmFile v;
    V2SOptions o;
    V2SReport r;
    Song *s;
    char err[96];
    int i, ok;
    if (!d) { fprintf(stderr, "cannot read %s\n", in); return 1; }
    if (!vgm_parse(&v, d, n, err, sizeof(err))) { fprintf(stderr, "%s\n", err); free(d); return 1; }
    v2s_defaults(&o);
    o.src_vgm = 1;                                       /* the samples linked to the file, as the windows do */
    if (maxtr) o.max_tracks = maxtr;
    o.row_samples = rowsmp;
    if (getenv("ILA_V2S_KEEP")) o.keep_tracks = 1;      /* one track per chip channel, as before */
    if (getenv("ILA_V2S_ONERANGE")) o.render_ranges = -1;  /* one instrument per chip voice, as before */
    if (getenv("ILA_V2S_QUALITY")) o.quality = atoi(getenv("ILA_V2S_QUALITY"));  /* 0 faithful, 1 balanced, 2 compact */
    if (getenv("ILA_V2S_RATE")) o.render_rate = (uint32_t)atoi(getenv("ILA_V2S_RATE"));
    if (getenv("ILA_V2S_MAXINSTR")) o.max_instr = atoi(getenv("ILA_V2S_MAXINSTR"));   /* 31: for a ProTracker MOD */
    if (getenv("ILA_V2S_OLDGRID")) o.old_grid = 1;
    if (getenv("ILA_V2S_NOPAN")) o.no_pan = 1;
    if (getenv("ILA_V2S_SHORTPCM")) o.short_pcm = 1;
    if (getenv("ILA_V2S_BEAT")) o.beat_rows = 1;
    if (getenv("ILA_V2S_LOOPS")) sscanf(getenv("ILA_V2S_LOOPS"), "%d,%d,%d", &o.loop_ms, &o.loop_rate, &o.max_bytes);
    if (getenv("ILA_V2S_REL")) o.rel_ms = atoi(getenv("ILA_V2S_REL"));
    if (getenv("ILA_TAIL_DB")) o.tail_floor_db = atoi(getenv("ILA_TAIL_DB"));
    s = song_new();
    if (getenv("ILA_PROGRESS")) o.progress = print_progress;
    if (getenv("ILA_V2S_SMALL")) {          /* the small module for games: at most these KB as ILBK */
        uint32_t size = 0;
        ok = v2s_small(&v, &o, atoi(getenv("ILA_V2S_SMALL")), s, &r, &size);
        printf("small module: ILBK %u bytes\n", (unsigned)size);
    } else
    ok = vgm_to_song(&v, &o, s, &r);
    if (ok) {
        char full[4096];
#if defined(__unix__) || defined(__APPLE__)
        if (!realpath(in, full))
#endif
            snprintf(full, sizeof full, "%s", in);
        v2s_source_add(s, full, d, n, getenv("ILA_V2S_KEEPVGM") != NULL);
        song_check_sources(s);
    }
    free(d);
    printf("%s\n", r.msg);
    if (r.notes_dropped) printf("notes dropped %d\n", r.notes_dropped);
    printf("grid %lu samples/row (%.1f ms)\n", (unsigned long)r.row_samples, r.row_samples * 1000.0 / 44100);
    if (ok) {   /* tracks that are empty in a whole block */
        int b, t, rr, empty = 0, stored = 0;
        for (b = 0; b < s->num_blocks; b++)
            for (t = 0, stored += block_width(s->blocks[b]); t < block_width(s->blocks[b]); t++) {
                int used = 0;
                for (rr = 0; rr < s->blocks[b]->rows && !used; rr++) {
                    const Cell *c = block_cell(s->blocks[b], rr, t);
                    used = c->note || c->instr || c->vol || c->cmd || c->arg || c->cmd2 || c->arg2;
                }
                empty += !used;
            }
        printf("tracks %d, blocks %d, empty block tracks %d of %d stored (%d at full width)\n", s->tracks, s->num_blocks, empty, stored, s->tracks * s->num_blocks);
    }
    for (i = 0; i < r.nchan; i++)
        printf("  %-18s notes %5d  %s\n", r.chan[i].name, r.chan[i].notes, r.chan[i].track >= 0 ? "-> track" : "(not converted)");
    for (i = 0; i < r.nchan; i++)             /* for scripts: chip, instance, channel, track, notes */
        if (getenv("ILA_CHANMAP")) printf("MAP %d %d %d %d %d %s\n", r.chan[i].chip, r.chan[i].inst, r.chan[i].ch, r.chan[i].track, r.chan[i].notes, r.chan[i].name);
    if (getenv("ILA_CHANMAP")) for (i = 0; i < VC_COUNT; i++) if (v.clock[i]) printf("GAIN %d %d\n", i, vgmplay_chip_gain(&v, (VgmChip)i, 0));
    if (ok) ok = ilmd_save(s, out);
    song_free(s);
    vgm_free(&v);
    return ok ? 0 : 1;
}

/* vgmbatch out.ilmd in1.vgm in2.vgz ...: every file a song of one project, instruments shared */
/* resample in.ilmd instr rate out.ilmd: as the instrument window's Resample (from the linked VGM when found) */
static int cmd_resample(int argc, char **argv)
{
    Song *s = song_new();
    char err[256];
    int ix = (int)strtol(argv[3], NULL, 16), ok;
    uint32_t n = 0;
    uint8_t *v;
    if (!s || !ilmd_load(s, argv[2], err, sizeof err)) { fprintf(stderr, "%s\n", s ? err : "out of memory"); return 1; }
    v = ix >= 1 && ix <= MAX_INSTR ? v2s_source_load(s, s->instr[ix].src.vgm, argv[2], &n) : NULL;
    if (ix >= 1 && ix <= MAX_INSTR && s->instr[ix].src.vgm && !v) printf("VGM source %d not found: %s\n", s->instr[ix].src.vgm, s->vsrc[s->instr[ix].src.vgm - 1].path);
    ok = v2s_resample(s, ix, (uint32_t)atoi(argv[4]), v, n, err, sizeof err);
    free(v);
    printf("%s\n", err);
    if (ok) ok = ilmd_save(s, argv[5]);
    song_free(s);
    return ok ? 0 : 1;
}

static int cmd_vgmbatch(int argc, char **argv)
{
    Song *p = song_new();
    V2SOptions o;
    int i, ok = 0, shared_total = 0, ninstr = 0, sum_instr = 0;
    v2s_defaults(&o);
    if (getenv("ILA_V2S_KEEP")) o.keep_tracks = 1;
    if (getenv("ILA_V2S_QUALITY")) o.quality = atoi(getenv("ILA_V2S_QUALITY"));
    if (getenv("ILA_V2S_LOOPS")) sscanf(getenv("ILA_V2S_LOOPS"), "%d,%d,%d", &o.loop_ms, &o.loop_rate, &o.max_bytes);
    if (getenv("ILA_V2S_BEAT")) o.beat_rows = 1;
    if (getenv("ILA_V2S_KEEPVGM")) o.keep_vgm = 1;        /* a copy of each VGM in the project */
    for (i = 3; i < argc; i++) {
        V2SReport r;
        char msg[512];
        char full[4096];
        int sh = 0, at;
#if defined(__unix__) || defined(__APPLE__)
        if (!realpath(argv[i], full))          /* the samples are linked to the file by its full path */
#endif
            snprintf(full, sizeof full, "%s", argv[i]);
        at = v2s_add_file(p, full, &o, &r, &sh, msg, sizeof msg);
        printf("%s%s\n", at < 0 ? "FAILED " : "", msg);
        if (at < 0) continue;
        ok++;
        shared_total += sh;
        sum_instr += r.instruments;
        if (sh) printf("  %d instruments shared with the songs before\n", sh);
    }
    for (i = 1; i <= MAX_INSTR; i++) if (p->instr[i].type != INST_EMPTY || p->instr[i].smp.length) ninstr++;
    printf("%d songs, %d instruments in the project (%d converted, %d shared)\n", song_count(p), ninstr, sum_instr, shared_total);
    if (ok) ok = song_select(p, 0) && ilmd_save(p, argv[2]);
    song_free(p);
    return ok ? 0 : 1;
}

/* assist in.vgm out.mod [bpm tpl maxpatterns maxkb channels]: 0 or missing = as proposed (channels: all the song's) */
static int cmd_assist(int argc, char **argv)
{
    uint32_t n;
    uint8_t *d = ila_load_file(argv[2], &n);
    VgmFile v;
    V2SOptions o;
    V2SPlan pr, want;
    ModWarnings w;
    IlaBuf mod;
    Song *s;
    char err[96], msg[256];
    int i, ok;
    if (!d || !vgm_parse(&v, d, n, err, sizeof(err))) { fprintf(stderr, "cannot read %s\n", argv[2]); return 1; }
    free(d);
    v2s_defaults(&o);
    if (getenv("ILA_V2S_LOOPS")) sscanf(getenv("ILA_V2S_LOOPS"), "%d,%d,%d", &o.loop_ms, &o.loop_rate, &o.max_bytes);
    if (getenv("ILA_V2S_QUALITY")) o.quality = atoi(getenv("ILA_V2S_QUALITY"));
    s = song_new();
    if (!v2s_assist_propose(&v, &o, s, &pr, msg, sizeof(msg))) { fprintf(stderr, "%s\n", msg); return 1; }
    printf("proposed: bpm %d speed %d patterns %d channels %d size %d KB (%.1f s)\n", pr.bpm, pr.tpl, pr.patterns, pr.channels, pr.max_kb, pr.seconds);
    want = pr;
    if (argc > 4 && atoi(argv[4])) want.bpm = atoi(argv[4]);
    if (argc > 5 && atoi(argv[5])) want.tpl = atoi(argv[5]);
    want.patterns = argc > 6 && atoi(argv[6]) ? atoi(argv[6]) : V2S_MOD_MAX_PATTERNS;
    want.max_kb = argc > 7 ? atoi(argv[7]) : 0;
    if (argc > 8 && atoi(argv[8])) want.channels = atoi(argv[8]);
    memset(&w, 0, sizeof(w));
    if (argc > 6 && atoi(argv[6]) && !atoi(argv[4]) && !atoi(argv[5])) {     /* only a pattern cap: as the window does */
        v2s_assist_fit(&pr, &want);
        printf("fitted: bpm %d speed %d\n", want.bpm, want.tpl);
    }
    ok = v2s_assist_apply(&v, &o, &pr, &want, s, &mod, &w, msg, sizeof(msg));
    printf("%s: %s\n", ok ? "done" : "refused", msg);
    for (i = 0; i < w.count; i++) printf("warning: %s\n", w.msg[i]);
    if (ok) {
        FILE *f = fopen(argv[3], "wb");
        double secs = 0;
        for (i = 0; i < s->seq_len; i++) secs += s->blocks[s->seq[i]]->rows;
        secs *= 2.5 * s->tpl / (s->bpm + s->bpm_frac / 100.0);
        printf("result: %lu bytes, %d patterns, bpm %d speed %d, %.1f s\n", (unsigned long)mod.size, s->num_blocks, s->bpm, s->tpl, secs);
        if (f) { fwrite(mod.data, 1, mod.size, f); fclose(f); }
        buf_free(&mod);
    }
    song_free(s);
    vgm_free(&v);
    return ok ? 0 : 2;
}

static int cmd_info(const char *in)
{
    Song *s = song_new();
    int i;
    if (!load_any(s, in)) { fprintf(stderr, "cannot load %s\n", in); song_free(s); return 1; }
    printf("%s: %d songs\n", s->name, song_count(s));
    {
        int k, cur = s->cur_song;
        for (k = 0; k < song_count(s); k++) {
            song_select(s, k);
            printf("  song %d \"%s\": %d tracks, %d blocks, seq %d, BPM %d TPL %d\n", k, s->name, s->tracks, s->num_blocks, s->seq_len, s->bpm, s->tpl);
        }
        song_select(s, cur);
    }
    for (i = 1; i <= MAX_INSTR; i++) {
        Instrument *x = &s->instr[i];
        if (x->type == INST_EMPTY) continue;
        printf("  %02X %-5s %-24.24s hold %d/%d vol %d ft %d len %7lu rate %6lu loop %lu+%lu tr %d\n", i, x->type == INST_CHIP ? "chip" : "smp", x->name, x->hold, x->decay, x->volume, x->finetune,
               (unsigned long)x->smp.length, (unsigned long)x->smp.base_rate, (unsigned long)x->smp.loop_start, (unsigned long)x->smp.loop_len, x->transpose);
    }
    song_free(s);
    return 0;
}

static int cmd_bake(const char *in, const char *out, uint32_t a500_hz)
{
    Song *s = song_new();
    char rep[2048];
    int ok;
    if (!load_any(s, in)) return 1;
    bake_set_a500_rate(a500_hz);
    ok = bake_save(s, out, rep, sizeof rep);
    printf("%s", rep);
    song_free(s);
    return ok ? 0 : 1;
}

/* ---- gamehq: the music of a game for machines that mix in software (docs/CONVERSIONI.md, section 2c) ---- */
static int by_name(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
static int is_vgm_name(const char *n)
{
    const char *e = strrchr(n, '.');
    return n[0] != '.' && e && (e[1] | 32) == 'v' && (e[2] | 32) == 'g' && ((e[3] | 32) == 'm' || (e[3] | 32) == 'z') && !e[4];
}
static double level_db(const int16_t *s, uint32_t frames)
{
    double e = 0;
    uint32_t i;
    for (i = 0; i < frames * 2; i++) e += (double)s[i] * s[i];
    return e > 0 ? 10 * log10(e / (frames * 2.0) / (32768.0 * 32768.0)) : -120;
}

/* one song: 1 = done. The table's line is printed, its level against the original given back */
static int gamehq_song(const char *in, const char *stem, const char *out, double *diff, uint32_t *bytes)
{
    uint32_t n, size = 0, frames, pos = 0, i, clipped = 0;
    uint8_t *d = ila_load_file(in, &n), *img = NULL;
    VgmFile v;
    VgmPlayer vp;
    V2SOptions o;
    static V2SReport r;
    static char rep[4096];
    Song *s;
    Ilb *p = NULL;
    int16_t *a = NULL, *b = NULL;
    char err[96], path[4096];
    const char *w;
    int ok, peak = 0, tracks = 0;
    if (!d || !vgm_parse(&v, d, n, err, sizeof err)) { printf("%-28s cannot be read: %s\n", stem, d ? err : "no such file"); free(d); return 0; }
    v2s_defaults(&o);
    o.quality = 0;
    o.render_rate = RATE;
    if (getenv("ILA_V2S_REL")) o.rel_ms = atoi(getenv("ILA_V2S_REL"));       /* longer FM releases, for a tune that needs them */
    o.src_vgm = 1;
    if (o.max_tracks > ILB_MAX_TRACKS) o.max_tracks = ILB_MAX_TRACKS;
    s = song_new();
    ok = vgm_to_song(&v, &o, s, &r);
    if (!ok) printf("%-28s cannot be converted: %s\n", stem, r.msg);
    else {
        char full[4096];
#if defined(__unix__) || defined(__APPLE__)
        if (!realpath(in, full))
#endif
            snprintf(full, sizeof full, "%s", in);
        v2s_source_add(s, full, d, n, 0);
        song_check_sources(s);
        tracks = s->tracks;
        snprintf(path, sizeof path, "%s/%s.ilmd", out, stem);
        ok = ilmd_save(s, path);
        if (!ok) printf("%-28s cannot write %s\n", stem, path);
    }
    free(d);
    if (ok) {
        ok = bake_project(s, &img, &size, rep, sizeof rep);
        if (!ok) printf("%-28s %s\n", stem, rep);
    }
    if (ok) {
        snprintf(path, sizeof path, "%s/%s.ilb", out, stem);
        ok = ila_save_file(path, img, size);
        if (!ok) printf("%-28s cannot write %s\n", stem, path);
    }
    if (ok) {               /* the original and what the game will play, over the same time */
        frames = v.total_samples;
        a = (int16_t *)calloc(frames + 1, 4);
        b = (int16_t *)calloc(frames + 1, 4);
        p = (Ilb *)calloc(1, sizeof *p);
        ok = a && b && p && vgmplay_open(&vp, &v, RATE);
        if (ok) {
            vgmplay_start(&vp, 0, 0);
            vgmplay_render(&vp, a, frames);
            vgmplay_close(&vp);
            ok = ilb_open(p, img, size) > 0;
            if (ok) { ilb_set_linear(p, 1); ok = ilb_start(p, 0, 0, RATE); }
        }
        if (!ok) printf("%-28s converted, but it cannot be played for the check\n", stem);
        while (ok && pos < frames) {
            uint32_t k = frames - pos > 1024 ? 1024 : frames - pos;
            ilb_mix(p, b + (size_t)pos * 2, k);
            pos += k;
        }
        for (i = 0; ok && i < frames * 2; i++) {
            int x = b[i] < 0 ? -b[i] : b[i];
            if (x > peak) peak = x;
            clipped += x >= 32767;
        }
        if (ok) {
            *diff = level_db(b, frames) - level_db(a, frames);
            *bytes = size;
            printf("%-28s %4.0f s  %2d tracks  %5u KB  level %+5.1f dB  peak %5.1f dB", stem, frames / (double)RATE, tracks, (unsigned)((size + 1023) / 1024), *diff, peak ? 20 * log10(peak / 32768.0) : -120.0);
            if (clipped) printf("  CLIPPED: %u samples", (unsigned)clipped);
            if (r.notes_dropped) printf("  %d NOTES LOST", r.notes_dropped);
            printf("\n");
            for (w = strchr(rep, '\n'); w && w[1]; w = strchr(w + 1, '\n'))       /* what the bake left out (not how other machines play it) */
                if (!strncmp(w + 1, "- ", 2) && strncmp(w + 3, "Amiga 500", 9) && strncmp(w + 3, "more than 4 tracks", 18) && strncmp(w + 3, "4 tracks or fewer", 17)) {
                    const char *e = strchr(w + 1, '\n');
                    printf("    %.*s\n", e ? (int)(e - w - 1) : (int)strlen(w + 1), w + 1);
                }
        }
    }
    free(a); free(b); free(p); free(img);
    song_free(s);
    vgm_free(&v);
    fflush(stdout);
    return ok;
}

static int cmd_gamehq(const char *in, const char *out)
{
    DIR *dir = opendir(in);
    struct dirent *e;
    char **name = NULL, path[4096], stem[256];
    int n = 0, i, done = 0, bad = 0;
    double lo = 1e9, hi = -1e9, diff;
    uint32_t total = 0, bytes;
    if (!dir) { fprintf(stderr, "cannot read the folder %s\n", in); return 1; }
    while ((e = readdir(dir))) {
        char **more;
        if (!is_vgm_name(e->d_name) || strlen(e->d_name) >= sizeof stem) continue;
        more = (char **)realloc(name, (size_t)(n + 1) * sizeof *name);
        if (!more || !(more[n] = (char *)malloc(strlen(e->d_name) + 1))) { fprintf(stderr, "out of memory\n"); return 1; }
        name = more;
        strcpy(name[n++], e->d_name);
    }
    closedir(dir);
    if (!n) { fprintf(stderr, "no .vgm or .vgz in %s\n", in); return 1; }
    if (mkdir(out, 0777)) {     /* always a new folder: files already heard and approved are never written over */
        fprintf(stderr, "%s cannot be made, or it is already there: give a new folder\n", out);
        return 1;
    }
    qsort(name, (size_t)n, sizeof *name, by_name);
    for (i = 0; i < n; i++) {
        int k;
        strcpy(stem, name[i]);
        *strrchr(stem, '.') = 0;
        for (k = 0; k < i; k++) if (strlen(name[k]) == strlen(name[i]) && !strncmp(name[k], stem, strlen(stem)) && name[k][strlen(stem)] == '.') break;
        if (k < i) strcpy(stem, name[i]);      /* a.vgm and a.vgz: both */
        snprintf(path, sizeof path, "%s/%s", in, name[i]);
        if (!gamehq_song(path, stem, out, &diff, &bytes)) { bad++; continue; }
        done++;
        total += bytes;
        if (diff < lo) lo = diff;
        if (diff > hi) hi = diff;
    }
    for (i = 0; i < n; i++) free(name[i]);
    free(name);
    printf("%d songs, %u KB", done, (unsigned)((total + 1023) / 1024));
    if (done) printf(", levels against the originals from %+.1f to %+.1f dB%s", lo, hi, hi - lo <= 3 ? ": one volume for all is enough" : ": more than 3 dB apart, set them song by song");
    printf("\n");
    if (bad) printf("%d files FAILED\n", bad);
    return bad ? 1 : 0;
}

/* plays a baked file with the C player (software mixer) into a WAV: the check of the converter and the player */
static int cmd_ilbplay(const char *in, const char *out, int song, int maxsec, int rate)
{
    FILE *f = fopen(in, "rb");
    uint8_t *d;
    long n;
    Ilb *p = (Ilb *)malloc(sizeof *p);
    int16_t *pcm;
    uint32_t max = (uint32_t)maxsec * (uint32_t)rate, pos = 0;
    if (!f) return 1;
    fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
    d = (uint8_t *)malloc((size_t)n);
    if (fread(d, 1, (size_t)n, f) != (size_t)n) return 1;
    fclose(f);
    if (!ilb_open(p, d, (uint32_t)n)) { fprintf(stderr, "not an ILBK file\n"); return 1; }
    ilb_set_linear(p, getenv("ILA_LINEAR") != NULL);      /* the mixer that interpolates */
    if (!getenv("ILA_NOECHO")) {                 /* the song's echo, if it has one */
        uint32_t fr = ilb_echo_frames(p, song, (uint32_t)rate);
        if (fr) ilb_set_echo_buffer(p, (int32_t *)calloc(fr * 2, sizeof(int32_t)), fr);
    }
    if (!ilb_start(p, song, 0, (uint32_t)rate)) { fprintf(stderr, "no such song\n"); return 1; }
    if (getenv("ILA_SOLO")) { int k, solo = atoi(getenv("ILA_SOLO")); for (k = 0; k < ILB_MAX_TRACKS; k++) if (k != solo) p->v[k].tvol = 0; }
    pcm = (int16_t *)malloc((size_t)max * 4);
    while (pos < max && !p->stopped) {
        uint32_t k = max - pos > 1024 ? 1024 : max - pos;
        ilb_mix(p, pcm + (size_t)pos * 2, k);
        pos += k;
        if (getenv("ILA_POS")) {                  /* debug: when each sequence position starts */
            static int last = -1;
            if (p->seq_pos != last) { last = p->seq_pos; fprintf(stderr, "%8.3f s  seq %3d  bpm %u tpl %d\n", pos / (double)rate, p->seq_pos, (unsigned)p->bpm, p->tpl); }
        }
    }
    printf("played %u frames (%.2f s)\n", pos, pos / (double)rate);
    write_wav(out, pcm, pos, (uint32_t)rate);
    free(pcm); free(d); free(p);
    return 0;
}

static int cmd_join(int argc, char **argv)
{
    Song *p = song_new();
    int i, ok = 0, n = (int)strlen(argv[2]);
    if (!load_any(p, argv[3])) return 1;
    for (i = 4; i < argc; i++) {
        Song *t = song_new();
        if (!load_any(t, argv[i])) return 1;
        if (song_merge(p, t) < 0) { fprintf(stderr, "%s: no room for its songs or instruments\n", argv[i]); return 1; }
        song_free(t);
    }
    if (n > 4 && !strcmp(argv[2] + n - 4, ".mod")) {
        ModExportOpts eo;
        ModWarnings w;
        modexp_default_opts(&eo, p);
        ok = mod_export(p, &eo, argv[2], &w);
        for (i = 0; i < w.count; i++) fprintf(stderr, "warning: %s\n", w.msg[i]);
    } else ok = ilmd_save(p, argv[2]);
    printf("%d songs written to %s\n", song_count(p), argv[2]);
    song_free(p);
    return ok ? 0 : 1;
}

/* 40 short sine "drums" on 4 tracks: exercises composite MOD samples */
static int cmd_demo40(const char *out)
{
    Song *s = song_new();
    int i, r, ok;
    s->tracks = 4; s->bpm = 125; s->tpl = 6;
    strcpy(s->name, "40 instruments");
    for (i = 1; i <= 40; i++) {
        Instrument *in = &s->instr[i];
        uint32_t len = 1500 + (uint32_t)i * 97, k;
        int16_t *d = (int16_t *)malloc(len * 2);
        double f = 110.0 * ila_exp2(i / 12.0);
        for (k = 0; k < len; k++) {
            double env = 1.0 - (double)k / len, ph = k * f / 8287.0;
            d[k] = (int16_t)(20000 * env * ((ph - (int)ph) < 0.5 ? 1 : -1) * (i % 2 ? 1 : 0.6));
        }
        instr_set_sample(in, d, len, 8287);
        in->volume = (uint8_t)(40 + (i % 3) * 12);
        snprintf(in->name, sizeof(in->name), "tone %d", i);
        free(d);
    }
    for (r = 0; r < 64; r++) {
        int tr = r % 4;
        Cell *c = block_cell(s->blocks[0], r, tr);
        c->note = 13;                  /* C-2 */
        c->instr = (uint8_t)(1 + (r * 7) % 40);
    }
    ok = ilmd_save(s, out);
    song_free(s);
    return ok ? 0 : 1;
}

static int cmd_dump(const char *in, int track, int rows)
{
    Song *s = song_new();
    int seqi, r, n = 0;
    if (!load_any(s, in)) { song_free(s); return 1; }
    for (seqi = 0; seqi < s->seq_len && n < rows; seqi++) {
        Block *b = s->blocks[s->seq[seqi]];
        for (r = 0; r < b->rows && n < rows; r++) {
            Cell *c = block_cell(b, r, track);
            char nn[4];
            if (!c->note && !c->instr && !c->cmd && !c->arg && !c->cmd2 && !c->arg2 && !c->vol) continue;
            note_name(c->note, nn);
            printf("seq %3d row %3d  %s %02X %02X%02X %02X%02X vol %d\n", seqi, r, nn, c->instr, c->cmd, c->arg, c->cmd2, c->arg2, c->vol ? c->vol - 1 : -1);
            n++;
        }
    }
    song_free(s);
    return 0;
}

static int cmd_demo(const char *out)
{
    Song *s = song_new();
    Block *b;
    int r, ok;
    static const int bass[16] = { 13, 0, 13, 25, 0, 13, 0, 20, 18, 0, 18, 30, 0, 18, 0, 23 };
    static const int lead[8] = { 37, 41, 44, 49, 48, 44, 41, 39 };
    Instrument *in;

    strcpy(s->name, "IlaMED chip demo");
    s->tracks = 4;
    s->bpm = 125; s->tpl = 6;

    in = &s->instr[1]; instr_clear(in); in->type = INST_CHIP; strcpy(in->name, "YM2612 bass");
    chippatch_default(&in->patch, CHIP_YM2612); in->chip_note = 36; in->chip_hold_ms = 400; in->chip_rel_ms = 200; in->chip_dirty = 1;
    in = &s->instr[2]; instr_clear(in); in->type = INST_CHIP; strcpy(in->name, "SCC lead");
    chippatch_default(&in->patch, CHIP_K051649); in->chip_note = 72; in->chip_hold_ms = 500; in->chip_rel_ms = 0; in->chip_dirty = 1;
    in = &s->instr[3]; instr_clear(in); in->type = INST_CHIP; strcpy(in->name, "AY noise hat");
    chippatch_default(&in->patch, CHIP_AY8910); in->patch.u.psg.tone = 0; in->patch.u.psg.noise = 1; in->patch.u.psg.noise_period = 2;
    in->patch.macro.len = 6; { int k; for (k = 0; k < 6; k++) in->patch.macro.vol[k] = (uint8_t)(15 - k * 3); }
    in->chip_note = 60; in->chip_hold_ms = 120; in->chip_rel_ms = 0; in->chip_dirty = 1;
    in = &s->instr[4]; instr_clear(in); in->type = INST_CHIP; strcpy(in->name, "OPM pad");
    chippatch_default(&in->patch, CHIP_YM2151); in->chip_note = 60; in->chip_hold_ms = 1500; in->chip_rel_ms = 500; in->chip_dirty = 1;

    b = s->blocks[0];
    for (r = 0; r < 64; r++) {
        Cell *c;
        if (bass[r % 16]) { c = block_cell(b, r, 0); c->note = (uint8_t)bass[r % 16]; c->instr = 1; }
        if (r % 4 == 2) { c = block_cell(b, r, 2); c->note = 25; c->instr = 3; }
        if (r % 8 == 0) { c = block_cell(b, r, 1); c->note = (uint8_t)lead[(r / 8) % 8]; c->instr = 2; c->cmd = 0x04; c->arg = 0x34; }
        if (r % 8 == 4) { c = block_cell(b, r, 1); c->cmd = 0x0A; c->arg = 0x02; }
        if (r == 0 || r == 32) { c = block_cell(b, r, 3); c->note = r ? 32 : 25; c->instr = 4; c->vol = 41; }
    }
    song_add_block(s, 32);
    b = s->blocks[1];
    for (r = 0; r < 32; r++) {
        Cell *c = block_cell(b, r, 0);
        if (r % 2 == 0) { c->note = (uint8_t)(r % 4 ? 20 : 8); c->instr = 1; }
        if (r == 0) { c = block_cell(b, r, 1); c->note = 49; c->instr = 2; }
        if (r == 1) { c = block_cell(b, r, 1); c->cmd = 0x03; c->arg = 0x08; c->note = 44; }
        if (r % 2) { c = block_cell(b, r, 2); c->note = 25; c->instr = 3; c->vol = 30; }
    }
    s->seq_len = 3; s->seq[0] = 0; s->seq[1] = 1; s->seq[2] = 0;
    for (r = 1; r <= 4; r++) instr_render_chip(&s->instr[r], RATE, 1);
    ok = ilmd_save(s, out);
    song_free(s);
    return ok ? 0 : 1;
}

static int cmd_spc2ilmd(const char *in, const char *out)
{
    uint32_t size;
    uint8_t *d = ila_load_file(in, &size);
    Song *s = song_new();
    char msg[256] = "cannot read";
    int ok = d && s && spc_import_mem(s, d, size, msg, sizeof(msg));
    printf("%s\n", msg);
    if (ok) ok = ilmd_save(s, out);
    if (s) song_free(s);
    free(d);
    return ok ? 0 : 1;
}

/* the original sound (32000 Hz stereo WAV); ILA_SPC_MUTE = voice mask */
static int cmd_spc(const char *in, const char *out, int secs)
{
    uint32_t size, frames = (uint32_t)secs * 32000, bytes = frames * 4, k;
    uint8_t *d = ila_load_file(in, &size);
    int16_t *pcm = (int16_t *)calloc(frames, 4);
    static const uint8_t head[44] = { 'R','I','F','F',0,0,0,0,'W','A','V','E','f','m','t',' ',16,0,0,0,1,0,2,0,
                                      0x00,0x7D,0,0, 0x00,0xF4,1,0, 4,0,16,0,'d','a','t','a',0,0,0,0 };
    uint8_t h[44];
    FILE *f;
    if (!d || !pcm || !spc_render(d, size, pcm, frames, getenv("ILA_SPC_MUTE") ? atoi(getenv("ILA_SPC_MUTE")) : 0)) return 1;
    f = fopen(out, "wb");
    if (!f) return 1;
    memcpy(h, head, 44);
    for (k = 0; k < 4; k++) { h[4 + k] = (uint8_t)((bytes + 36) >> (8 * k)); h[40 + k] = (uint8_t)(bytes >> (8 * k)); }
    fwrite(h, 1, 44, f);
    for (k = 0; k < frames * 2; k++) { fputc(pcm[k] & 255, f); fputc((pcm[k] >> 8) & 255, f); }
    fclose(f);
    free(pcm); free(d);
    return 0;
}

/* stream: a song, a VGM, an SPC or a WAV (a MAME recording) -> .ilastream, two ready-made channels for player/ils.c.
 * bits 4 (compressed) or 8; for a WAV: start, loop (-1 none) and end in seconds */
static int cmd_stream(int argc, char **argv)
{
    const char *in = argv[2], *outp = argv[3];
    int bits4 = argc > 4 ? atoi(argv[4]) != 8 : 1, ok = 0;
    uint32_t n, size = 0;
    uint8_t *d = ila_load_file(in, &n), *f = NULL;
    StreamReport rep;
    char err[160] = "", text[800];
    VgmFile v;
    if (!d) { fprintf(stderr, "cannot read %s\n", in); return 1; }
    if (n > 12 && !memcmp(d, "RIFF", 4) && !memcmp(d + 8, "WAVE", 4))
        ok = stream_from_wav(d, n, argc > 5 ? atof(argv[5]) : 0, argc > 6 ? atof(argv[6]) : -1, argc > 7 ? atof(argv[7]) : 0,
                             bits4, &f, &size, &rep, err, sizeof err);
    else if (spc_probe(d, n)) ok = stream_from_spc(d, n, bits4, &f, &size, &rep, err, sizeof err);
    else if (vgm_parse(&v, d, n, err, sizeof err)) {           /* a VGM: the chips to its end, the loop from its header */
        ok = stream_from_vgm(&v, bits4, &f, &size, &rep, err, sizeof err);
        vgm_free(&v);
    } else {
        Song *s = song_new();
        err[0] = 0;
        if (load_any(s, in)) {
            if (getenv("ILA_SONG") && !song_select(s, atoi(getenv("ILA_SONG")))) snprintf(err, sizeof err, "no such song");
            else ok = stream_from_song(s, bits4, &f, &size, &rep, err, sizeof err);
        } else snprintf(err, sizeof err, "not a song, a VGM, an SPC or a WAV");
        song_free(s);
    }
    free(d);
    if (ok && !ila_save_file(outp, f, size)) { ok = 0; snprintf(err, sizeof err, "cannot write %s", outp); }
    free(f);
    if (!ok) { fprintf(stderr, "%s: %s\n", in, err); return 1; }
    stream_report_text(&rep, text, sizeof text);
    printf("%s", text);
    return 0;
}

/* wav: the same WAV as Export > WAV (a song, once, as the editor plays it) and the VGM editor's Export (a VGM to its end) */
static int cmd_wav(const char *in, const char *outp)
{
    uint32_t n, size = 0;
    uint8_t *d = ila_load_file(in, &n), *f = NULL;
    char err[160] = "", note[200] = "";
    VgmFile v;
    int ok = 0;
    if (!d) { fprintf(stderr, "cannot read %s\n", in); return 1; }
    if (vgm_parse(&v, d, n, err, sizeof err)) { ok = wav_from_vgm(&v, &f, &size, note, sizeof note, err, sizeof err); vgm_free(&v); }
    else {
        Song *s = song_new();
        err[0] = 0;
        if (load_any(s, in)) {
            if (getenv("ILA_SONG") && !song_select(s, atoi(getenv("ILA_SONG")))) snprintf(err, sizeof err, "no such song");
            else ok = wav_from_song(s, &f, &size, note, sizeof note, err, sizeof err);
        } else snprintf(err, sizeof err, "not a song or a VGM");
        song_free(s);
    }
    free(d);
    if (ok && !ila_save_file(outp, f, size)) { ok = 0; snprintf(err, sizeof err, "cannot write %s", outp); }
    free(f);
    if (!ok) { fprintf(stderr, "%s: %s\n", in, err); return 1; }
    printf("%s: %.2f s, 16 bits stereo at 44100 Hz. %s\n", outp, (size - 44) / 4 / 44100.0, note);
    return 0;
}

/* speech: a WAV (16 bits, mono or stereo, any rate) -> a mono .ilastream at about hz, played once, for a second player
 * context on the free Paula channels (player/ils.h) */
static int cmd_speech(int argc, char **argv)
{
    uint32_t hz = argc > 5 ? (uint32_t)atoi(argv[5]) : 0, piece = argc > 6 ? (uint32_t)atoi(argv[6]) : 0;
    char text[800];
    if (!stream_speech_file(argv[2], argv[3], argc > 4 ? atoi(argv[4]) != 8 : 1, hz, piece, text, sizeof text)) {
        fprintf(stderr, "%s: %s\n", argv[2], text);
        return 1;
    }
    printf("%s", text);
    return 0;
}

/* streamplay: what the player plays, as a WAV at the Paula rate: the intro and the loop `loops` times (a mono file: once,
 * at its own rate, on both sides) */
static int cmd_streamplay(const char *in, const char *outp, int loops)
{
    uint32_t n, ns, i, k = 0, total, ls;
    uint8_t *d = ila_load_file(in, &n);
    int8_t *l, *r;
    int16_t *o;
    int32_t loop;
    int t;
    if (d && n > 12 && stream_decode_mono(d, n, &l, &ns)) {
        uint32_t hz = (uint32_t)(3546895.0 / (d[8] << 8 | d[9]) + 0.5);
        free(d);
        o = (int16_t *)malloc((size_t)ns * 4 + 4);
        if (!o) { free(l); return 1; }
        for (i = 0; i < ns; i++) o[2 * i] = o[2 * i + 1] = (int16_t)(l[i] * 256);
        write_wav(outp, o, ns, hz);
        printf("%.2f s at %u Hz, mono\n", ns / (double)hz, (unsigned)hz);
        free(o); free(l);
        return 0;
    }
    if (!d || !stream_decode(d, n, &l, &r, &ns)) { fprintf(stderr, "%s: not a valid .ilastream\n", in); free(d); return 1; }
    loop = (int32_t)((uint32_t)d[16] << 24 | (uint32_t)d[17] << 16 | (uint32_t)d[18] << 8 | d[19]);
    free(d);
    ls = loop >= 0 ? (uint32_t)loop : ns;
    total = ns + (loop >= 0 && loops > 1 ? (uint32_t)(loops - 1) * (ns - ls) : 0);
    o = (int16_t *)malloc((size_t)total * 4 + 4);
    if (!o) { free(l); free(r); return 1; }
    for (t = 0; t < (loop >= 0 && loops > 1 ? loops : 1); t++)
        for (i = t ? ls : 0; i < ns; i++) { o[2 * k] = (int16_t)(l[i] * 256); o[2 * k + 1] = (int16_t)(r[i] * 256); k++; }
    write_wav(outp, o, k, 10981);
    printf("%.1f s at 10981 Hz%s\n", k / 10981.0, loop >= 0 ? ", the loop included" : "");
    free(o); free(l); free(r);
    return 0;
}

int main(int argc, char **argv)
{
    /* optional QSound DSP ROM (MAME qsound.zip: dl-1425.bin) */
    {
        const char *dsp = getenv("ILA_QSOUND_DSP");     /* dl-1425.bin or qsound.zip */
        if (dsp && !vgmplay_load_qsound_rom(dsp)) fprintf(stderr, "cannot load QSound DSP ROM from %s\n", dsp);
    }
    if (getenv("ILA_NES_FILTERS")) ila_nes_filters(atoi(getenv("ILA_NES_FILTERS")));     /* the NES's 90 / 440 Hz and 14 kHz filters */
    if (argc >= 4 && !strcmp(argv[1], "render")) return cmd_render(argv[2], argv[3], argc > 4 ? atoi(argv[4]) : 300);
    if (argc >= 4 && !strcmp(argv[1], "tomod")) return cmd_tomod(argv[2], argv[3], argc > 4 ? argv[4] : NULL);
    if (argc >= 4 && !strcmp(argv[1], "assist")) return cmd_assist(argc, argv);
    if (argc >= 4 && !strcmp(argv[1], "tomed")) return cmd_tomed(argv[2], argv[3], argc > 4 ? atoi(argv[4]) | (strchr(argv[4], 'h') ? MEDEXP_HW8 : 0) : 3);
    if (argc >= 4 && !strcmp(argv[1], "toilmd")) return cmd_toilmd(argv[2], argv[3]);
    if (argc >= 3 && !strcmp(argv[1], "demo")) return cmd_demo(argv[2]);
    if (argc >= 3 && !strcmp(argv[1], "wsgrom")) return cmd_wsgrom(argv[2], argc > 3 ? argv[3] : NULL);
    if (argc >= 3 && !strcmp(argv[1], "demo40")) return cmd_demo40(argv[2]);
    if (argc >= 5 && !strcmp(argv[1], "join")) return cmd_join(argc, argv);
    if (argc >= 4 && !strcmp(argv[1], "bake")) return cmd_bake(argv[2], argv[3], argc > 4 ? (uint32_t)atoi(argv[4]) : 0);
    if (argc >= 4 && !strcmp(argv[1], "a500")) {
        uint32_t frames = 0;
        int16_t *pcm = a500_render(argv[2], argc > 4 ? atoi(argv[4]) : 0, argc > 5 ? atoi(argv[5]) : 60, argc > 6 ? atoi(argv[6]) : 0, argc > 7 ? (int)strtol(argv[7], 0, 0) : 0, &frames);
        if (!pcm) return 1;
        write_wav(argv[3], pcm, frames, 44100);
        free(pcm);
        return 0;
    }
    if (argc >= 4 && !strcmp(argv[1], "ilbplay")) return cmd_ilbplay(argv[2], argv[3], argc > 4 ? atoi(argv[4]) : 0, argc > 5 ? atoi(argv[5]) : 60, 44100);
    if (argc >= 4 && !strcmp(argv[1], "stream")) return cmd_stream(argc, argv);
    if (argc >= 4 && !strcmp(argv[1], "wav")) return cmd_wav(argv[2], argv[3]);
    if (argc >= 4 && !strcmp(argv[1], "speech")) return cmd_speech(argc, argv);
    if (argc >= 4 && !strcmp(argv[1], "streamplay")) return cmd_streamplay(argv[2], argv[3], argc > 4 ? atoi(argv[4]) : 2);
    if (argc >= 4 && !strcmp(argv[1], "gamehq")) return cmd_gamehq(argv[2], argv[3]);
    if (argc >= 3 && !strcmp(argv[1], "info")) return cmd_info(argv[2]);
    if (argc >= 4 && !strcmp(argv[1], "midi")) return cmd_midi(argv[2], atof(argv[3]));
    if (argc >= 4 && !strcmp(argv[1], "dump")) return cmd_dump(argv[2], atoi(argv[3]), argc > 4 ? atoi(argv[4]) : 40);
    if (argc >= 4 && !strcmp(argv[1], "vgmbatch")) return cmd_vgmbatch(argc, argv);
    if (argc >= 6 && !strcmp(argv[1], "resample")) return cmd_resample(argc, argv);
    if (argc >= 4 && !strcmp(argv[1], "compact")) return cmd_compact(argv[2], argv[3], argc > 4 ? argv[4] : NULL, argc > 5 ? atoi(argv[5]) : 0);
    if (argc >= 4 && !strcmp(argv[1], "remix")) return cmd_remix(argv[2], argv[3], argc > 4 ? atoi(argv[4]) : 50, argc > 5 ? argv[5] : NULL, argc > 6 ? atoi(argv[6]) : 4);
    if (argc >= 4 && !strcmp(argv[1], "vgm2ilmd")) return cmd_vgm2ilmd(argv[2], argv[3], argc > 4 ? atoi(argv[4]) : 0, argc > 5 ? (uint32_t)atoi(argv[5]) : 0);
    if (argc >= 4 && !strcmp(argv[1], "spc2ilmd")) return cmd_spc2ilmd(argv[2], argv[3]);
    if (argc >= 4 && !strcmp(argv[1], "spc")) return cmd_spc(argv[2], argv[3], argc > 4 ? atoi(argv[4]) : 30);
    if (argc >= 4 && !strcmp(argv[1], "vgm")) return cmd_vgm(argv[2], argv[3], argc > 4 ? atoi(argv[4]) : 600);
    fprintf(stderr, "usage: ilarender render|tomod|toilmd|demo|bake|remix|gamehq|ilbplay|a500|stream|speech|streamplay|wav ...\n");
    return 2;
}
