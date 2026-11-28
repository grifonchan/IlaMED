/* IlaMED - synth editor (core/synthedit.c) and synth keyboard preview checks.
 * License: GPL-2.0-or-later */
#include "synthedit.h"
#include "player.h"
#include "fmt_ilamed.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL: %s\n", m); fails++; } else printf("ok: %s\n", m); } while (0)

static int tbl_is(const MedSynth *m, int seq, const char *hex)
{
    const uint8_t *t = seq ? m->wf_tbl : m->vol_tbl;
    int i = 0;
    unsigned v;
    while (*hex && sscanf(hex, "%2x", &v) == 1) {
        if (t[i++] != v) return 0;
        hex += 2;
        while (*hex == ' ') hex++;
    }
    return 1;
}

int main(void)
{
    Song *s = song_new();
    Instrument *in = &s->instr[1];
    MedSynth *m;
    int16_t *d;
    uint32_t len;
    uint8_t role[128];

    CHECK(syned_set_type(in, SYNED_SYNTH) && (m = in->synth) != NULL, "new synth");
    CHECK(tbl_is(m, 0, "40 FF") && tbl_is(m, 1, "00 FF") && syned_lines(m, 0) == 2, "default tables 40 END / 00 END");
    CHECK(in->smp.length == 32 && in->smp.loop_len == 32, "waveform 0: 32 bytes, looped");

    /* volume: CHD 03 before the 40 */
    CHECK(syned_insert(m, 0, 0) && tbl_is(m, 0, "00 40 FF"), "insert 00");
    CHECK(syned_set_cmd(m, 0, 0, syned_key_cmd('d', 0)) && tbl_is(m, 0, "F2 00 40 FF"), "CHD adds its level line");
    CHECK(syned_set_value(m, 0, 1, 3) && tbl_is(m, 0, "F2 03 40 FF"), "level 03");
    CHECK(syned_set_cmd(m, 0, 0, syned_key_cmd('h', 0)) && tbl_is(m, 0, "FB 40 FF"), "HLT drops the level line");
    CHECK(syned_delete(m, 0, 0) && tbl_is(m, 0, "40 FF"), "delete");
    CHECK(!syned_delete(m, 0, 1) && tbl_is(m, 0, "40 FF"), "END cannot be deleted");

    /* waveform: 00 01 JMP 01 END; inserting before line 1 moves the jump target */
    syned_insert(m, 1, 1); syned_set_value(m, 1, 1, 1);
    syned_insert(m, 1, 2); syned_set_cmd(m, 1, 2, syned_key_cmd('j', 1)); syned_set_value(m, 1, 3, 1);
    CHECK(tbl_is(m, 1, "00 01 FE 01 FF"), "waveform table 00 01 JMP 01");
    syned_insert(m, 1, 0);
    CHECK(tbl_is(m, 1, "00 00 01 FE 02 FF"), "insert before the target: JMP 01 -> 02");
    syned_delete(m, 1, 0);
    CHECK(tbl_is(m, 1, "00 01 FE 01 FF"), "delete before the target: back to 01");

    /* FF as a level is not END */
    memcpy(m->vol_tbl, "\xF3\xFF\x40\xFF", 4);
    CHECK(medsynth_roles(m->vol_tbl, 128, 1, role) == 3 && role[1] == MSR_ARG, "CHU FF: FF as a level, END at line 3");
    memcpy(m->vol_tbl, "\x40\xFF", 2); memset(m->vol_tbl + 2, 0, 126);

    /* waveforms */
    CHECK(syned_add_wave(in, 0) == 1 && m->nwaves == 2 && m->wlen[1] == 32, "add waveform 1 (copy of 0)");
    CHECK(syned_set_wave_len(in, 1, 64) && m->wlen[1] == 64 && m->wave[1][40] == 0, "waveform 1 to 64 bytes");
    CHECK(syned_preset(in, 1, SYNED_SQUARE) && m->wave[1][0] == 127 * 256 && m->wave[1][63] == -128 * 256, "square preset");
    CHECK(syned_wave(in, 1, &d, &len) && len == 64, "syned_wave");
    syned_rebuild(in);

    /* .ilmd round trip of the edited synth */
    {
        IlaBuf b1, b2;
        Song *t = song_new();
        char err[128];
        buf_init(&b1); buf_init(&b2);
        CHECK(ilmd_save_mem(s, &b1), "save");
        CHECK(ilmd_load_mem(t, b1.data, b1.size, err, sizeof err) && t->instr[1].synth && t->instr[1].synth->nwaves == 2 &&
              t->instr[1].synth->wlen[1] == 64, "load: synth with 2 waveforms");
        CHECK(ilmd_save_mem(t, &b2) && b1.size == b2.size && !memcmp(b1.data, b2.data, b1.size), "resave byte-identical");
        buf_free(&b1); buf_free(&b2);
        song_free(t);
    }

    /* keyboard preview with the song stopped: the waveform table runs (00 then 01 -> waveform 1) */
    {
        Mixer mx;
        Player pl;
        static int16_t out[2 * 4096];
        memcpy(m->wf_tbl, "\x00\x01\xFF", 3); memset(m->wf_tbl + 3, 0, 125);
        syned_rebuild(in);
        mixer_init(&mx, 44100, 1024);
        player_init(&pl, s, &mx);
        player_jam(&pl, MIX_JAM, 1, 25);
        CHECK(mx.v[MIX_JAM].data == in->smp.data, "preview starts on waveform 0");
        player_render(&pl, out, 4096);
        CHECK(mx.v[MIX_JAM].active && mx.v[MIX_JAM].data == m->wave[1], "preview: the table switched to waveform 1");
        player_stop_instr(&pl, 1);
        CHECK(!mx.v[MIX_JAM].active && !pl.jam_syn, "player_stop_instr stops the preview");
        mixer_free(&mx);
    }

    CHECK(syned_set_type(in, SYNED_SAMPLE) && !in->synth, "back to a plain sample");
    song_free(s);
    printf(fails ? "synthed: %d FAILURES\n" : "synthed: all ok\n", fails);
    return fails != 0;
}
