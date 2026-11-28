/* IlaMED - MIDI checks not covered by midi_ref.py (the OctaMED capture): messages 10xx,
 * controller commands 31-3F, sample after MIDI on one track, keyboard preview, stop,
 * the timing queue and the .ilmd round trip. License: GPL-2.0-or-later */
#include "player.h"
#include "fmt_ilamed.h"
#include "midiq.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL: %s\n", m); fails++; } else printf("ok: %s\n", m); } while (0)

static char log_[8192];
static void out_cb(void *ud, const uint8_t *msg, int len, uint32_t frame)
{
    size_t n = strlen(log_);
    int i;
    (void)ud; (void)frame;
    if (!msg || len < 1) return;                     /* the player's "drop what is pending" */
    for (i = 0; i < len && n + 4 < sizeof(log_); i++) n += (size_t)sprintf(log_ + n, "%02X ", msg[i]);
    if (n + 2 < sizeof(log_)) { log_[n++] = '|'; log_[n] = 0; }
}

static void put(Song *s, int row, int tr, int note, int ins, int cmd, int arg)
{
    Cell *c = block_cell(s->blocks[0], row, tr);
    c->note = (uint8_t)note; c->instr = (uint8_t)ins; c->cmd = (uint8_t)cmd; c->arg = (uint8_t)arg;
}

static void run_rows(Player *p, int rows)
{
    static int16_t pcm[2 * 64];
    uint32_t n = (uint32_t)((uint64_t)rows * p->tpl * p->tick_frames / 256);   /* the next row starts on the next call */
    while (n) { uint32_t k = n > 64 ? 64 : n; player_render(p, pcm, k); n -= k; }
}

int main(void)
{
    Song *s = song_new();
    Mixer mx;
    Player pl;
    static const uint8_t sysex[] = { 0xF0, 0x41, 0x10, 0x42, 0x12, 0xF7 };
    Instrument *in = &s->instr[1];

    in->midi_ch = 3; in->midi_preset = 10; in->volume = 64;
    s->instr[2].midi_ch = 3; s->instr[2].midi_flags = MIDIF_NO_NOTEOFF; s->instr[2].volume = 32;
    { static int16_t smp[64]; instr_set_sample(&s->instr[3], smp, 64, 8287); s->instr[3].smp.loop_len = 64; }   /* looped */
    s->midi_ctl[0].type = MIDICTL_CC; s->midi_ctl[0].num = 74;                 /* 31xx = CC 74 */
    s->midi_ctl[1].type = MIDICTL_NRPN_MSB; s->midi_ctl[1].num = 300;          /* 32xx = NRPN 300 */
    s->midi_msg = (MidiMsg *)calloc(1, sizeof(MidiMsg));
    s->midi_msg[0].data = (uint8_t *)malloc(sizeof(sysex));
    memcpy(s->midi_msg[0].data, sysex, sizeof(sysex));
    s->midi_msg[0].len = sizeof(sysex);
    strcpy(s->midi_msg[0].name, "GS reset");
    s->midi_nmsg = 1;

    put(s, 0, 0, 25, 1, 0x10, 0x00);       /* message 0, then the note (messages before notes) */
    put(s, 1, 0, 0, 0, 0x31, 0x40);
    put(s, 2, 0, 0, 0, 0x32, 0x05);
    put(s, 3, 0, 27, 3, 0, 0);             /* a sample on the MIDI track: the MIDI note stops */
    put(s, 4, 0, 25, 2, 0, 0);             /* suppress note off, volume 32 */
    put(s, 5, 0, 27, 2, 0, 0);

    mixer_init(&mx, 44100, 1024);
    player_init(&pl, s, &mx);
    pl.midi_out = out_cb;
    player_start(&pl, PLAY_BLOCK, 0, 0, 0);
    run_rows(&pl, 1);
    CHECK(!strcmp(log_, "F0 41 10 42 12 F7 |C2 09 |92 18 7F |"), "10xx message, program change, note");
    log_[0] = 0; run_rows(&pl, 1);
    CHECK(!strcmp(log_, "B2 4A 40 |"), "31xx: CC 74");
    log_[0] = 0; run_rows(&pl, 1);
    CHECK(!strcmp(log_, "B2 63 02 |B2 62 2C |B2 06 05 |"), "32xx: NRPN 300 data entry");
    log_[0] = 0; run_rows(&pl, 1);
    CHECK(!strcmp(log_, "92 18 00 |") && mx.v[0].active, "sample after MIDI: note off, sample plays");
    log_[0] = 0; run_rows(&pl, 2);
    CHECK(!strcmp(log_, "92 18 3F |92 1A 3F |") && !mx.v[0].active, "suppress note off, velocity 63");
    log_[0] = 0; player_stop(&pl);
    CHECK(!strcmp(log_, ""), "stop: no note off for a suppressing instrument");

    /* preview on the keyboard */
    log_[0] = 0;
    player_jam(&pl, MIX_JAM, 1, 37);
    player_jam_off(&pl, MIX_JAM);
    CHECK(!strcmp(log_, "92 24 7F |92 24 00 |"), "keyboard preview: note on / off");
    log_[0] = 0;
    player_jam(&pl, MIX_JAM + 1, 1, 13);
    player_midi_silence(&pl, 1);
    CHECK(!strcmp(log_, "92 0C 7F |92 0C 00 |"), "silence: preview note off");
    mixer_free(&mx);

    /* timing queue */
    {
        static MidiQ q;
        MidiQEv e;
        const uint8_t a[3] = { 0x90, 60, 100 }, b[3] = { 0x80, 60, 0 };
        midiq_init(&q);
        midiq_put(&q, 1000, a, 3);
        midiq_put(&q, 3000, b, 3);
        CHECK(!midiq_get(&q, 999, &e) && midiq_wait(&q, 500) == 500, "queue: not due yet");
        CHECK(midiq_get(&q, 1000, &e) && e.msg[0] == 0x90 && !midiq_get(&q, 2000, &e), "queue: first due");
        CHECK(midiq_get(&q, 0xFFFFFFF0u + 0x1000u, &e) && e.msg[0] == 0x80 && midiq_wait(&q, 0) == -1, "queue: clock wrap, empty");
    }
    /* MidiOut: rendered messages at buffer time + latency + offset, the others at once, flush on stop */
    {
        static MidiOut o;
        MidiQEv e;
        int32_t w;
        const uint8_t a[3] = { 0x90, 60, 100 }, b[3] = { 0x80, 60, 0 };
        midiout_init(&o, 44100);
        midiout_render_begin(&o, 5000, 4410);            /* heard 100 ms from now */
        midiout_player_cb(&o, a, 3, 441);                /* + 10 ms */
        midiout_render_end(&o);
        midiout_player_cb(&o, b, 3, 0);                  /* preview: at once */
        CHECK(midiout_next(&o, 5000, &e, &w) && e.msg[0] == 0x80, "MidiOut: immediate first");
        CHECK(!midiout_next(&o, 5000, &e, &w) && w == 110000, "MidiOut: rendered note due at +110 ms");
        CHECK(midiout_next(&o, 115000, &e, &w) && e.msg[0] == 0x90, "MidiOut: sent when due");
        midiout_render_begin(&o, 6000, 0);
        midiout_player_cb(&o, a, 3, 44100);
        midiout_player_cb(&o, b, 3, 44100);
        midiout_render_end(&o);
        midiout_flush(&o);
        CHECK(midiout_next(&o, 7000, &e, &w) && e.msg[0] == 0x80 && !midiout_next(&o, 2000000, &e, &w) && w == -1,
              "MidiOut: flush drops what was not sent, the note offs go at once");
    }
    {
        int n, v;
        const uint8_t on[3] = { 0x93, 60, 100 }, off0[3] = { 0x93, 60, 0 }, cc[3] = { 0xB3, 7, 1 };
        CHECK(midiin_note(on, 3, 0, &n, &v) == 1 && n == 61 && v == 100, "MIDI in: note on, MIDI 60 = C-6");
        CHECK(midiin_note(off0, 3, 4, &n, &v) == 2 && midiin_note(on, 3, 5, &n, &v) == 0 && midiin_note(cc, 3, 0, &n, &v) == 0,
              "MIDI in: velocity 0 = off, input channel, controllers ignored");
        CHECK(midiin_vel_to_vol(127) == 64 && midiin_vel_to_vol(63) == 32 && midiin_vel_to_vol(1) == 1, "MIDI in: velocity -> volume");
    }

    /* no hanging notes through the timing queue: stop while playing, start while playing, 0FFE */
    {
        static MidiOut o;
        Song *t = song_new();
        Mixer m2;
        Player p2;
        static int16_t pcm[2 * 1024];
        int scen;
        t->instr[1].midi_ch = 1; t->instr[1].volume = 64;
        { int r; for (r = 0; r < 64; r++) { Cell *c = block_cell(t->blocks[0], r, 0); c->note = (uint8_t)(13 + r % 12); c->instr = 1; } }
        for (scen = 0; scen < 3; scen++) {
            uint32_t now = 0;
            int k, on[128], bad = 0, sent = 0;
            MidiQEv e;
            int32_t w;
            memset(on, 0, sizeof(on));
            if (scen == 2) { Cell *c = block_cell(t->blocks[0], 5, 1); c->cmd = 0x0F; c->arg = 0xFE; }
            midiout_init(&o, 44100);
            mixer_init(&m2, 44100, 1024);
            player_init(&p2, t, &m2);
            p2.midi_out = midiout_player_cb; p2.midi_ud = &o;
            player_start(&p2, PLAY_SONG, 0, 0, 0);
            for (k = 0; k < 40; k++) {                     /* 40 buffers of 1024, heard 2048 frames later */
                midiout_render_begin(&o, now, 2048);
                player_render(&p2, pcm, 1024);
                midiout_render_end(&o);
                now += 1024u * 1000000u / 44100u;
                while (midiout_next(&o, now, &e, &w)) {      /* what is due now goes out */
                    int n = e.msg[1];
                    sent++;
                    if (getenv("MIDI_TEST_V")) printf("    %u %02X %02X %02X\n", now, e.msg[0], e.msg[1], e.msg[2]);
                    if ((e.msg[0] & 0xF0) == 0x90 && e.msg[2]) on[n]++; else if ((e.msg[0] & 0xF0) == 0x90) on[n] = 0;
                }
                if (scen == 1 && k == 20) player_start(&p2, PLAY_SONG, 0, 0, 0);   /* restart while playing */
            }
            if (scen != 2) player_stop(&p2);
            while (midiout_next(&o, now + 10000000u, &e, &w)) {
                int n = e.msg[1];
                sent++;
                if ((e.msg[0] & 0xF0) == 0x90 && e.msg[2]) on[n]++; else if ((e.msg[0] & 0xF0) == 0x90) on[n] = 0;
            }
            for (k = 0; k < 128; k++) if (on[k]) bad++;
            printf("  scenario %d: %d messages, %d notes left on\n", scen, sent, bad);
            CHECK(!bad && sent > 4, scen == 0 ? "no hanging notes: stop while playing" : scen == 1 ? "no hanging notes: restart while playing" :
                  "no hanging notes: 0FFE");
            mixer_free(&m2);
        }
        song_free(t);
    }

    /* .ilmd round trip */
    {
        IlaBuf b1, b2;
        Song *t = song_new();
        char err[128];
        buf_init(&b1); buf_init(&b2);
        CHECK(ilmd_save_mem(s, &b1), "save");
        CHECK(ilmd_load_mem(t, b1.data, b1.size, err, sizeof err) && t->instr[1].midi_ch == 3 && t->instr[1].midi_preset == 10 &&
              t->instr[2].midi_flags == MIDIF_NO_NOTEOFF && t->midi_nmsg == 1 && t->midi_msg[0].len == sizeof(sysex) &&
              !memcmp(t->midi_msg[0].data, sysex, sizeof(sysex)) && t->midi_ctl[1].type == MIDICTL_NRPN_MSB && t->midi_ctl[1].num == 300,
              "load: MIDI instruments, controllers, messages");
        CHECK(ilmd_save_mem(t, &b2) && b1.size == b2.size && !memcmp(b1.data, b2.data, b1.size), "resave byte-identical");
        buf_free(&b1); buf_free(&b2);
        song_free(t);
    }
    song_free(s);
    printf(fails ? "midi: %d FAILURES\n" : "midi: all ok\n", fails);
    return fails != 0;
}
