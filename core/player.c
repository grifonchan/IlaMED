/* IlaMED - replayer. License: GPL-2.0-or-later */
#include "player.h"
#include "ila_math.h"
#include <stdlib.h>
#include <string.h>

#define PAL_CLOCK 3546895u
#define PT_C2_RATE 8287u        /* PAL_CLOCK / 428 */
#define PERIOD_MIN (113 * 16 / 2)   /* allow one octave above PT range */
#define PERIOD_MAX (856 * 16 * 4)

static const uint8_t sine_tab[32] = {
    0, 24, 49, 74, 97, 120, 141, 161, 180, 197, 212, 224, 235, 244, 250, 253,
    255, 253, 250, 244, 235, 224, 212, 197, 180, 161, 141, 120, 97, 74, 49, 24
};

/* period table: notes 1..96 x finetune -8..7, built once */
static int32_t g_ptab[NOTE_MAX + 1][16];
static int32_t g_paula[NOTE_MAX + 1][16];      /* the same in Paula's whole periods: ProTracker's table, and over it rounded as the game player does */
static int g_ptab_ok;

static void build_ptab(void)
{
    int n, f;
    for (n = 1; n <= NOTE_MAX; n++)
        for (f = 0; f < 16; f++) {
            double semis = (n - NOTE_BASE) + (f - 8) / 8.0;
            double c2 = (double)(uint32_t)((double)PAL_CLOCK / (PT_C2_RATE * ila_exp2((f - 8) / 96.0)) * 256.0 + 0.5) / 256.0;
            g_ptab[n][f] = (int32_t)(428.0 * 16.0 / ila_exp2(semis / 12.0) + 0.5);
            g_paula[n][f] = (n <= 36 ? pt_periods[(f - 8) & 15][n - 1] : (int32_t)(c2 / ila_exp2((n - NOTE_BASE) / 12.0) + 0.5)) * 16;
        }
    g_ptab_ok = 1;
}

int32_t player_note_period(int note, int finetune)
{
    if (!g_ptab_ok) build_ptab();
    if (note < 1) note = 1;
    if (note > NOTE_MAX) note = NOTE_MAX;
    if (finetune < -8) finetune = -8;
    if (finetune > 7) finetune = 7;
    return g_ptab[note][finetune + 8];
}

/* A ProTracker song plays on Paula's whole periods, as the game player and the Amiga: the fraction of a period would slide the
 * phase between the channels, and where they sound together the level comes out different. */
static int whole_periods(const Player *p, const Instrument *in)
{
    return (p->song->flags & SONGF_PT_SWAP) && in->type == INST_SAMPLE && !in->synth && in->smp.base_rate == PT_C2_RATE;
}

/* a chip instrument has no lowest note: its transpose may take it below C-1
 * (low drums and basses of converted VGMs), an octave down = twice the period */
static int32_t instr_period(const Player *p, const Instrument *in, int note, int finetune)
{
    int k = 0;
    if (whole_periods(p, in) && note >= 1 && note <= NOTE_MAX && finetune >= -8 && finetune <= 7) {
        if (!g_ptab_ok) build_ptab();
        return g_paula[note][finetune + 8];
    }
    if (in->type == INST_CHIP)
        while (note < 1 && k < 5) { note += 12; k++; }
    return player_note_period(note, finetune) << k;
}

static void calc_tick_len(Player *p)
{
    /* tick = 2.5 / BPM seconds (CIA timing), 24.8 fixed frames */
    uint32_t b100 = (uint32_t)(p->bpm < BPM_MIN ? BPM_MIN : p->bpm > BPM_MAX ? BPM_MAX : p->bpm) * 100u;
    if (p->bpm >= BPM_MIN && p->bpm < BPM_MAX && p->bpm_frac > 0 && p->bpm_frac < 100) b100 += (uint32_t)p->bpm_frac;
    p->tick_frames = (uint32_t)(((uint64_t)p->mix->rate * 5 * 256 * 100) / (2 * (uint64_t)b100));
}

void player_init(Player *p, Song *s, Mixer *m)
{
    const uint8_t keys = p->keys_synth;  /* a setting of the program's, not of the song: it stays */
    memset(p, 0, sizeof(*p));        /* tick_hook too: the host re-attaches it */
    p->keys_synth = keys;
    p->song = s;
    p->mix = m;
    p->tpl = s->tpl;
    p->bpm = s->bpm;
    p->bpm_frac = s->bpm_frac;
    p->next_row = p->next_seq = -1;
    m->master = s->master_vol;          /* song master volume */
    m->gain = s->mix_gain ? s->mix_gain : 100;
    mixer_set_echo_levels(m, s->echo_level, s->echo_fb, s->echo_fir);
    mixer_set_echo(m, s->echo_type, s->echo_depth, s->echo_ms);
    mixer_set_med_sep(m, s->med_sep);
    if (!g_ptab_ok) build_ptab();
    calc_tick_len(p);
    {
        int i;
        for (i = 0; i < MAX_TRACKS; i++) { p->t[i].midi_ch = p->t[i].midi_note = p->t[i].midi_pending = -1; p->t[i].midi_hold = -1; }
        for (i = 0; i < 16; i++) p->midi_prog[i] = -1;
        for (i = 0; i < 4; i++) p->jam_midi[i][0] = p->jam_midi[i][1] = -1;
    }
}

/* the ProTracker limit does not apply to IlaMED's chip instruments: they are rendered at the
 * mix rate, where it would flatten every note more than half an octave above the rendered one */
static int32_t per_min(const Instrument *in) { return in->type == INST_CHIP ? 16 : PERIOD_MIN; }

/* playback frequency (16.16 Hz) of a period (1/16 units) for an instrument */
static uint64_t per_hz16(const Instrument *in, int32_t per)
{
    return ((uint64_t)PAL_CLOCK * 16 * 65536 / (uint64_t)per) * in->smp.base_rate / PT_C2_RATE;
}

static int32_t hz_per(const Instrument *in, int32_t hz)
{
    uint64_t d = (uint64_t)PT_C2_RATE * (uint64_t)(hz > 0 ? hz : 1);
    uint64_t per = ((uint64_t)PAL_CLOCK * 16 * in->smp.base_rate + d / 2) / d;
    return per < (uint64_t)per_min(in) ? per_min(in) : per > PERIOD_MAX ? PERIOD_MAX : (int32_t)per;
}

/* OctaMED Mix mode pitch slides (Player_mix.code, checked by recording OctaMED 1.03c):
 * the pitch is a frequency F in whole Hz (16 bits);
 * 01/02 (and 11/12): P = 3579545 / F, P -= / += level, F = 3579545 / P;
 * 21/22: F +/-= F * level >> 11 (a fixed ratio, the same speed at every pitch) */
static void med_mix_slide(Player *p, PlayTrack *t, int cmd, int arg)
{
    const Instrument *in = (t->instr > 0 && t->instr <= MAX_INSTR) ? &p->song->instr[t->instr] : NULL;
    int32_t f;
    if (!in || t->period <= 0 || !in->smp.base_rate) return;
    if (t->freq_per != t->period) t->freq = (int32_t)(per_hz16(in, t->period) >> 16);
    f = t->freq;
    if (f < 1) f = 1;
    switch (cmd) {
    case 0x01: case 0x11: case 0x02: case 0x12: {
        int32_t per = 3579545 / f + ((cmd == 0x01 || cmd == 0x11) ? -arg : arg);
        if (per > 0) f = 3579545 / per;
        break;
    }
    case 0x21: f += (int32_t)(((uint32_t)f * (uint32_t)arg) >> 11); if (f > 0xFFFF) f = 0xFFFF; break;
    case 0x22: f -= (int32_t)(((uint32_t)f * (uint32_t)arg) >> 11); if (f < 1) f = 1; break;
    }
    t->freq = f;
    t->period = hz_per(in, f);
    t->freq_per = t->period;
}

static void apply_voice(Player *p, int tr)
{
    PlayTrack *t = &p->t[tr];
    Song *s = p->song;
    Instrument *in = (t->instr > 0 && t->instr <= MAX_INSTR) ? &s->instr[t->instr] : NULL;
    int32_t per = t->period + t->vib_out + t->arp_out;
    int vol = t->vol + t->trem_out;
    uint64_t hz;
    if (!in || per <= 0) return;
    if (whole_periods(p, in)) per = ((t->period + t->arp_out) & ~15) + t->vib_out / 16 * 16;      /* (the vibrato is cut towards zero) */
    if (in->synth && t->syn.active) { per = medsynth_period(&t->syn, per); vol = medsynth_volume(&t->syn, vol < 0 ? 0 : vol, (s->flags & SONGF_MED_MIX) != 0); }
    if (per < per_min(in)) per = per_min(in);
    if (vol < 0) vol = 0;
    if (vol > 64) vol = 64;
    /* hz(16.16) = PAL*16/per * base/8287; OctaMED Mix slides keep an exact whole-Hz frequency */
    if ((s->flags & SONGF_MED_MIX) && t->freq_per == t->period && per == t->period && !(in->synth && t->syn.active))
        hz = (uint64_t)t->freq << 16;
    else
        hz = per_hz16(in, per);
    mixer_set_rate(p->mix, tr, hz);
    /* the volume is absolute (0-64), like ProTracker's Cxx and OctaMED's 0C */
    vol = vol * s->track[tr].volume / 64;
    if (s->track[tr].mute) vol = 0;
    mixer_set_half(p->mix, tr, (s->flags & SONGF_MED_HALVE) != 0);
    mixer_set_vol(p->mix, tr, vol, t->pan_set ? t->pan : s->track[tr].pan);
    p->mix->v[tr].dry = s->track[tr].no_echo;
}

/* is command cmd (with level arg, or any level when arg < 0) in one of the cell's columns? */
static int cell_fx(const Cell *c, int cmd, int arg)
{
    return (c->cmd == cmd && (arg < 0 || c->arg == arg)) || (c->cmd2 == cmd && (arg < 0 || c->arg2 == arg));
}

/* ---------------- MIDI (OctaMED's MIDI instruments, measured on SoundStudio 1.03c) ---------------- */
static const Instrument *track_instr(const Player *p, const PlayTrack *t)
{
    return (t->instr > 0 && t->instr <= MAX_INSTR) ? &p->song->instr[t->instr] : NULL;
}
static int track_midi(const Player *p, const PlayTrack *t)
{
    const Instrument *in = track_instr(p, t);
    return in && in->midi_ch;
}
static void midi_send(Player *p, int st, int d1, int d2, int len)
{
    uint8_t m[3];
    if (!p->midi_out) return;
    m[0] = (uint8_t)st; m[1] = (uint8_t)(d1 & 0x7F); m[2] = (uint8_t)(d2 & 0x7F);
    p->midi_out(p->midi_ud, m, len, p->render_pos);
}
static void midi_cc(Player *p, int ch, int cc, int v) { midi_send(p, 0xB0 | ch, cc, v, 3); }
static void midi_bend(Player *p, int ch, int v)
{
    v = v < -8192 ? -8192 : v > 8191 ? 8191 : v;
    p->midi_bend[ch] = (int16_t)v;
    v += 8192;
    midi_send(p, 0xE0 | ch, v & 0x7F, v >> 7, 3);
}

int player_midi_note(const Instrument *in, int note)
{
    int n = note - 1 + (in ? in->transpose : 0);   /* C-1 = MIDI note 0 */
    return n < 0 ? 0 : n > 127 ? 127 : n;
}

/* the track's MIDI note stops (next note, 0FFF, hold, stop): as OctaMED, a note on with velocity 0 */
static void midi_track_off(Player *p, PlayTrack *t)
{
    /* OctaMED never sends the note off of MIDI note 0 (C-1); IlaMED does, rather than leave it hanging */
    if (t->midi_note >= 0 && t->midi_ch >= 0 && !t->midi_nooff) midi_send(p, 0x90 | t->midi_ch, t->midi_note, 0, 3);
    t->midi_note = -1;
    t->midi_hold = -1;
}

/* MIDI sink: drop what was produced but not sent yet */
static void midi_discard(Player *p) { if (p->midi_out) p->midi_out(p->midi_ud, NULL, 0, 0); }

/* every MIDI note of the song stops now (0FFE, end of a played block...) */
static void midi_all_off(Player *p)
{
    int i;
    for (i = 0; i < MAX_TRACKS; i++) midi_track_off(p, &p->t[i]);
}

/* program change for instrument i on channel ch if the channel plays another one.
 * Extended presets above 100 go as two program changes, hundreds then the rest (OctaMED's manual) */
static void midi_program(Player *p, int instr, int ch)
{
    const Instrument *in = &p->song->instr[instr];
    int pr = p->midi_preset[instr];
    if (!pr || p->midi_prog[ch] == pr) return;
    p->midi_prog[ch] = (int16_t)pr;
    if ((in->midi_flags & MIDIF_EXT_PRESET) && pr > 100) {
        midi_send(p, 0xC0 | ch, pr / 100, 0, 2);
        midi_send(p, 0xC0 | ch, pr % 100, 0, 2);
    } else midi_send(p, 0xC0 | ch, pr - 1, 0, 2);
}

/* velocity: 2 * volume - 1, the volume scaled by the track and the master volume (64 -> 127, 1 -> 1) */
static int midi_velocity(Player *p, int tr, int vol)
{
    int v = vol > 64 ? 64 : vol;
    if (tr >= 0) {
        if (p->song->track[tr].mute) return 0;
        v = v * p->song->track[tr].volume / 64;
    }
    v = v * (p->mix ? p->mix->master : p->song->master_vol) / 64;
    return v > 0 ? 2 * v - 1 : 0;
}

/* the note of this row starts, after the row's commands (they may set the volume, the
 * pitchbend or the preset first) */
static void midi_note_start(Player *p, int tr)
{
    PlayTrack *t = &p->t[tr];
    const Instrument *in = track_instr(p, t);
    int vel, ch;
    if (t->midi_pending < 0) return;
    if (!in || !in->midi_ch) { t->midi_pending = -1; return; }
    ch = in->midi_ch - 1;
    vel = midi_velocity(p, tr, t->vol);
    if (vel) {
        midi_program(p, t->instr, ch);
        midi_send(p, 0x90 | ch, t->midi_pending, vel, 3);
        t->midi_note = t->midi_pending;
        t->midi_ch = (int8_t)ch;
        t->midi_nooff = (in->midi_flags & MIDIF_NO_NOTEOFF) != 0;
        if (t->midi_hold < 0 && in->hold) t->midi_hold = in->hold;
    }
    t->midi_pending = -1;
}

/* a note on a MIDI track: the old note stops now, the new one starts after the commands */
static void midi_trigger(Player *p, int tr, const Cell *c, const Instrument *in)
{
    PlayTrack *t = &p->t[tr];
    if (c->note == NOTE_OFF) { midi_track_off(p, t); return; }
    if (cell_fx(c, 0x03, -1)) return;                   /* (03 is the pitchbender: no new note) */
    midi_track_off(p, t);
    t->midi_pending = (int8_t)player_midi_note(in, c->note);
    t->midi_hold = -1;
}

static void midi_send_msg(Player *p, int n)
{
    const MidiMsg *m;
    if (!p->midi_out || n >= p->song->midi_nmsg) return;
    m = &p->song->midi_msg[n];
    if (m->len && m->data) p->midi_out(p->midi_ud, m->data, (int)m->len, p->render_pos);
}

/* 31-3F: the song's controller definitions; 14-bit RPN / NRPN values take an LSB command, then the MSB */
static void midi_user_ctl(Player *p, int ch, const MidiCtlDef *d, int v)
{
    int n = d->num;
    switch (d->type) {
    case MIDICTL_CC: midi_cc(p, ch, n & 0x7F, v); break;
    case MIDICTL_CC_LSB: midi_cc(p, ch, (n & 0x7F) < 32 ? (n & 0x1F) + 32 : n & 0x7F, v); break;
    case MIDICTL_RPN_MSB: case MIDICTL_RPN_LSB: case MIDICTL_NRPN_MSB: case MIDICTL_NRPN_LSB: {
        int rpn = d->type <= MIDICTL_RPN_LSB;
        midi_cc(p, ch, rpn ? 101 : 99, n >> 7);
        midi_cc(p, ch, rpn ? 100 : 98, n & 0x7F);
        midi_cc(p, ch, (d->type == MIDICTL_RPN_LSB || d->type == MIDICTL_NRPN_LSB) ? 38 : 6, v);
        break;
    }
    }
}

/* tick 0 commands of a MIDI track; returns 0 for the ones that act as usual (tempo, jumps...) */
static int midi_fx0(Player *p, int tr, const Cell *c, int cmd, int arg)
{
    PlayTrack *t = &p->t[tr];
    const Instrument *in = track_instr(p, t);
    int ch = in && in->midi_ch ? in->midi_ch - 1 : 0;
    switch (cmd) {
    case 0x00: if (arg) midi_cc(p, ch, p->midi_ctl[ch], arg == 0x80 ? 0 : arg); return 1;
    case 0x05: p->midi_ctl[ch] = (uint8_t)(arg & 0x7F); return 1;
    case 0x01: case 0x02:
        if (!arg) { if (cmd == 0x01) midi_bend(p, ch, 0); return 1; }     /* 0100 centres the pitchbender */
        midi_bend(p, ch, p->midi_bend[ch] + (cmd == 0x01 ? 8 : -8) * arg);
        return 1;
    case 0x03: if (!c->note) midi_bend(p, ch, (int8_t)arg * 64); return 1;
    case 0x13: midi_bend(p, ch, (int8_t)arg * 64); return 1;
    case 0x04: midi_cc(p, ch, 1, arg); return 1;
    case 0x08: if (c->note && c->note != NOTE_OFF) t->midi_hold = arg ? arg : -1; return 1;
    case 0x0A: if (t->midi_note >= 0 || t->midi_pending >= 0)
                   midi_send(p, 0xA0 | ch, t->midi_pending >= 0 ? t->midi_pending : t->midi_note, arg, 3);
               return 1;
    case 0x0D: midi_send(p, 0xD0 | ch, arg, 0, 2); return 1;
    case 0x0E: midi_cc(p, ch, 10, arg); return 1;
    case 0x0C: t->vol = arg > 64 ? 64 : arg; return 1;   /* the volume of the next note */
    case 0x10: midi_send_msg(p, arg); return 1;
    case 0x17: midi_cc(p, ch, 7, arg); return 1;
    case 0x1C: if (t->instr > 0) p->midi_preset[t->instr] = (uint16_t)arg; return 1;
    case 0x0F:
        if (arg == 0xFA || arg == 0xFB) { midi_cc(p, ch, 64, arg == 0xFA ? 127 : 0); return 1; }
        if (arg == 0xFF) { midi_track_off(p, t); return 1; }
        if (arg == 0xFD) return 1;
        return 0;
    case 0x06: case 0x07: return 1;
    case 0x11: case 0x12: case 0x14: case 0x15: case 0x18: case 0x19: case 0x1A: case 0x1B:
    case 0x20: case 0x21: case 0x22: case 0x2E: return 1;
    }
    if (cmd >= 0x31 && cmd <= 0x3F) { midi_user_ctl(p, ch, &p->song->midi_ctl[cmd - 0x31], arg); return 1; }
    return 0;
}

static void midi_tick(Player *p, int tr)
{
    PlayTrack *t = &p->t[tr];
    const Instrument *in = track_instr(p, t);
    int k, ch = in && in->midi_ch ? in->midi_ch - 1 : 0;
    for (k = 0; k < 2; k++) {
        int cmd = t->cmd[k], arg = t->arg[k];
        if ((cmd == 0x01 || cmd == 0x02) && arg) midi_bend(p, ch, p->midi_bend[ch] + (cmd == 0x01 ? 8 : -8) * arg);
    }
    if (t->midi_hold > 0 && --t->midi_hold == 0) midi_track_off(p, t);
}

#define PT_PAST 0xFFFFFFFFu
static int strike(Player *p, int tr, uint32_t offset);

/* the sample of an instrument as the song has it now: with 23Fy, the copy whose loop changes */
static int16_t *inverted(Player *p, int n)
{
    const Sample *s = &p->song->instr[n].smp;
    return p->inv[n] && p->inv_src[n] == s->data && p->inv_len[n] == s->length ? p->inv[n] : NULL;
}
static const int16_t *smp_data(Player *p, int n) { const int16_t *d = inverted(p, n); return d ? d : p->song->instr[n].smp.data; }

static void inv_free(Player *p)
{
    int i;
    for (i = 0; i <= MAX_INSTR; i++) { free(p->inv[i]); p->inv[i] = NULL; }
}

static void inv_start(Player *p)
{
    Song *s = p->song;
    uint8_t mark[MAX_INSTR + 1];
    int i;
    inv_free(p);
    memset(mark, 0, sizeof mark);
    if (!blocks_invert(s->blocks, s->num_blocks, mark)) return;
    for (i = 1; i <= MAX_INSTR; i++) {
        const Instrument *in = &s->instr[i];
        if (!mark[i] || in->synth || !in->smp.data || in->smp.loop_len <= 2 || in->smp.loop_start + in->smp.loop_len > in->smp.length) continue;
        p->inv[i] = (int16_t *)malloc(in->smp.length * sizeof(int16_t));
        if (!p->inv[i]) continue;                /* no memory: this loop stays as it is */
        memcpy(p->inv[i], in->smp.data, in->smp.length * sizeof(int16_t));
        p->inv_src[i] = in->smp.data; p->inv_len[i] = in->smp.length; p->inv_twin[i] = (uint8_t)sample_loop_twin(&in->smp);
    }
}

/* 23Fy, once per tick but the first of a new row: ProTracker inverts the next byte of the loop when the speeds added up reach 128 */
static void invert_loop(Player *p, PlayTrack *t)
{
    const Sample *s;
    int16_t *d;
    if (!t->inv) return;
    t->inv_cnt = (uint8_t)(t->inv_cnt + invert_speed[t->inv]);
    if (t->inv_cnt < 128) return;
    t->inv_cnt = 0;
    if (t->instr < 1 || t->instr > MAX_INSTR || !(d = inverted(p, t->instr))) return;
    s = &p->song->instr[t->instr].smp;
    if (++t->inv_pos >= s->loop_len) t->inv_pos = 0;
    d[s->loop_start + t->inv_pos] ^= (int16_t)-256;      /* the byte a MOD has */
    if (p->inv_twin[t->instr]) d[t->inv_pos] ^= (int16_t)-256;
}

/* ProTracker's 9xx moves the start of the sample on from where it is: it does so before the note, and once more after it */
static void move_start(Player *p, PlayTrack *t, int instr)
{
    const Sample *s = &p->song->instr[instr].smp;
    uint32_t end = s->loop_len ? s->loop_start + s->loop_len : s->length;
    if (t->start == PT_PAST || !t->last_offset) return;
    t->start += t->last_offset;
    if (t->start >= end) t->start = PT_PAST;
}

static void trigger(Player *p, int tr, const Cell *c, uint32_t offset)
{
    PlayTrack *t = &p->t[tr];
    Song *s = p->song;
    Instrument *in;
    int empty;
    if (c->instr) {
        t->instr = c->instr;
        in = &s->instr[t->instr];
        t->vol = in->volume > 64 ? 64 : in->volume;   /* default volume of the note (as PT/MED) */
        t->inv_pos = 0;
    }
    in = (t->instr > 0 && t->instr <= MAX_INSTR) ? &s->instr[t->instr] : NULL;
    if (in && in->midi_ch) {
        if (c->note) { mixer_stop(p->mix, tr); midi_trigger(p, tr, c, in); }
        return;
    }
    if (t->midi_note >= 0 && (c->note || c->instr)) midi_track_off(p, t);   /* a sample after a MIDI note */
    if (c->note == NOTE_OFF) { mixer_stop(p->mix, tr); t->syn.active = 0; return; }   /* the synth script stops too */
    if (!c->note) return;
    empty = !in || in->type == INST_EMPTY || !in->smp.length;
    if (empty && (!in || !(s->flags & SONGF_PT_SWAP))) { mixer_stop(p->mix, tr); return; }      /* (ProTracker: silence at the note's pitch) */
    if (in->type == INST_CHIP && (in->chip_dirty || !in->smp.data)) return;  /* not frozen yet */
    {
        int n = c->note + in->transpose, ft = in->finetune;
        /* 15 xx: finetune of this note (-8..7), as ProTracker E5x */
        if (c->cmd == 0x15) ft = (int8_t)c->arg;
        else if (c->cmd2 == 0x15) ft = (int8_t)c->arg2;
        if (n < 1 && in->type != INST_CHIP) n = 1;
        if (n > NOTE_MAX) n = NOTE_MAX;
        t->note = n < 1 ? 1 : n;
        /* OctaMED hold/decay (samples; synths do it in their volume table):
         * note + instrument, not with toneporta (rules of libxmp's MED player) */
        if (c->instr && c->cmd != 0x03 && c->cmd != 0x05 && !cell_fx(c, 0x0F, 0xFD) && !in->synth) {
            t->hold = in->hold > 0 ? in->hold : -1;
            t->decay = in->hold > 0 ? in->decay : -1;
        }
        /* porta does not retrigger */
        if ((c->cmd == 0x03 || c->cmd == 0x05) && (t->period || !(s->flags & SONGF_PT_SWAP))) {      /* (ProTracker songs: the first note of a track sounds all the same) */
            t->porta_target = instr_period(p, in, n, ft);
            return;
        }
        /* 0FFD: the pitch becomes the new note's, the sample is not replayed */
        if (cell_fx(c, 0x0F, 0xFD)) {
            t->period = t->porta_target = instr_period(p, in, n, ft);
            return;
        }
        t->period = instr_period(p, in, n, ft);
    }
    if (!(t->wave & 0x04)) t->vib_pos = 0;
    if (!(t->wave & 0x40)) t->trem_pos = 0;
    if (in->synth) medsynth_trigger(&t->syn); else t->syn.active = 0;
    if (empty) { mixer_stop(p->mix, tr); p->mix->v[tr].ended = 1; return; }
    if (!strike(p, tr, offset)) return;
    if ((c->cmd == 0x20 && !c->arg) || (c->cmd2 == 0x20 && !c->arg2)) mixer_set_reverse(p->mix, tr, 1);
}

static void do_volslide(PlayTrack *t, int arg)
{
    int up = arg >> 4, dn = arg & 15;
    if (up) t->vol += up; else t->vol -= dn;
    if (t->vol < 0) t->vol = 0;
    if (t->vol > 64) t->vol = 64;
}

static void do_porta(PlayTrack *t)
{
    int sp = t->porta_speed * 16;
    if (!t->porta_target) return;
    if (t->period < t->porta_target) { t->period += sp; if (t->period > t->porta_target) t->period = t->porta_target; }
    else if (t->period > t->porta_target) { t->period -= sp; if (t->period < t->porta_target) t->period = t->porta_target; }
    if ((t->period + 8) >> 4 == (t->porta_target + 8) >> 4) t->period = t->porta_target;      /* on the same Paula period: there */
    if (t->period == t->porta_target) t->porta_target = 0;     /* arrived: a later 03 00 does nothing */
}

/* ProTracker's waveforms (234y, 237y): 0 sine, 1 ramp, 2 and 3 square; the second half is subtracted */
static int wave_at(int type, int pos, int second)
{
    type &= 3;
    if (!type) return sine_tab[pos & 31];
    if (type == 1) return second ? 255 - ((pos & 31) << 3) : (pos & 31) << 3;
    return 255;
}

/* glissando (2331): the slide goes on as it is, what is heard is the semitone at its pitch or just above, on Paula's whole periods */
static void glissando(Player *p, PlayTrack *t)
{
    const Instrument *in = (t->instr > 0 && t->instr <= MAX_INSTR) ? &p->song->instr[t->instr] : NULL;
    int lo = 1, hi = NOTE_MAX;
    int32_t per = (t->period + 8) >> 4;
    if (!in || !(t->wave & 8)) return;
    while (lo < hi) {
        int n = (lo + hi) / 2;
        if ((instr_period(p, in, n, in->finetune) + 8) >> 4 <= per) hi = n; else lo = n + 1;
    }
    t->arp_out = instr_period(p, in, lo, in->finetune) - t->period;
}

static void med_mix_porta(Player *p, PlayTrack *t);
static void tone_porta(Player *p, PlayTrack *t)
{
    if (!t->porta_target) return;
    if (p->song->flags & SONGF_MED_MIX) med_mix_porta(p, t); else do_porta(t);
    glissando(p, t);
}

static void do_vibrato(PlayTrack *t, int fine)
{
    int d = wave_at(t->wave, t->vib_pos, t->vib_pos & 32) * t->vib_depth;
    d = fine ? d >> 7 : d >> 5;           /* in 1/16 period units: PT >>7 then *16 -> >>3 */
    t->vib_out = (t->vib_pos & 32) ? -d * 4 : d * 4;
    t->vib_pos = (t->vib_pos + t->vib_speed) & 63;
}

/* OctaMED Mix mode portamento and vibrato (measured on 1.03c): like its slides they work on the
 * NTSC period of the real frequency, P = 3579545 / F. The portamento moves P by the speed every
 * tick; the vibrato adds sine * depth >> 6 (04/06) or >> 7 (14) to P on every tick, tick 0
 * included, so it runs on smoothly across the lines (ProTracker recentres it at every line). */
static void med_mix_porta(Player *p, PlayTrack *t)
{
    const Instrument *in = (t->instr > 0 && t->instr <= MAX_INSTR) ? &p->song->instr[t->instr] : NULL;
    int32_t f, ft, per, pt;
    if (!in || !t->porta_target || t->period <= 0 || !in->smp.base_rate) return;
    if (t->freq_per != t->period) t->freq = (int32_t)(per_hz16(in, t->period) >> 16);
    f = t->freq < 1 ? 1 : t->freq;
    ft = (int32_t)(per_hz16(in, t->porta_target) >> 16);
    if (ft < 1) ft = 1;
    per = 3579545 / f; pt = 3579545 / ft;
    if (per < pt) { per += t->porta_speed; if (per >= pt) per = pt; }
    else if (per > pt) { per -= t->porta_speed; if (per <= pt) per = pt; }
    if (per == pt) {
        t->period = t->porta_target; t->porta_target = 0;
        t->freq = ft; t->freq_per = t->period;
        return;
    }
    t->freq = 3579545 / (per > 0 ? per : 1);
    t->period = hz_per(in, t->freq);
    t->freq_per = t->period;
}

static void med_mix_vibrato(Player *p, PlayTrack *t, int fine)
{
    const Instrument *in = (t->instr > 0 && t->instr <= MAX_INSTR) ? &p->song->instr[t->instr] : NULL;
    int32_t f, per, d;
    t->vib_out = 0;
    if (!in || t->period <= 0 || !in->smp.base_rate) return;
    f = (t->freq_per == t->period) ? t->freq : (int32_t)(per_hz16(in, t->period) >> 16);
    if (f < 1) f = 1;
    d = (wave_at(t->wave, t->vib_pos, t->vib_pos & 32) * t->vib_depth) >> (fine ? 7 : 6);
    if (t->vib_pos & 32) d = -d;
    per = 3579545 / f + d;
    if (per > 0) t->vib_out = hz_per(in, 3579545 / per) - t->period;
    t->vib_pos = (t->vib_pos + t->vib_speed) & 63;
}

/* arpeggio: a temporary offset from the current period (as PT writes only to Paula).
 * ProTracker plays note, +x, +y on ticks 0, 1, 2 (mod 3); OctaMED's Mix player +x, +y, note
 * (measured), and on tick 0 too */
static void do_arpeggio(Player *p, PlayTrack *t, int arg)
{
    int ph = p->tick % 3, x;
    if (!arg || !t->instr || t->period <= 0) return;
    if (p->song->flags & SONGF_MED_MIX) x = ph == 0 ? arg >> 4 : ph == 1 ? arg & 15 : 0;
    else x = ph == 1 ? arg >> 4 : ph == 2 ? arg & 15 : 0;
    if (x && whole_periods(p, &p->song->instr[t->instr])) {      /* ProTracker: up its table from the first note that is not over the pitch */
        int n = 1, f = p->song->instr[t->instr].finetune + 8;
        if (!g_ptab_ok) build_ptab();
        while (n <= 36 && g_paula[n][f & 15] > t->period) n++;
        if (n + x <= 36) { t->arp_out = g_paula[n + x][f & 15] - t->period; return; }
    }
    t->arp_out = x ? (int32_t)((double)t->period / ila_exp2(x / 12.0) + 0.5) - t->period : 0;
}

/* tremolo: ProTracker adds sine * depth >> 6 to the volume; OctaMED's Mix player (measured)
 * only sine * depth >> 8, on every tick (tick 0 too), running on across the lines */
static void do_tremolo(PlayTrack *t, int mix)
{
    int d = (wave_at(t->wave >> 4, t->trem_pos, t->vib_pos & 32) * t->trem_depth) >> (mix ? 8 : 6);   /* (the ramp looks at the vibrato's half: ProTracker's slip) */
    t->trem_out = (t->trem_pos & 32) ? -d : d;
    t->trem_pos = (t->trem_pos + t->trem_speed) & 63;
}

/* the track's instrument plays from offset; past the end: a looping sample continues in its loop (PT), 0 = silence */
static int strike(Player *p, int tr, uint32_t offset)
{
    PlayTrack *t = &p->t[tr];
    const Sample *s = &p->song->instr[t->instr].smp;
    if (offset >= s->length) {
        if (!s->loop_len) { mixer_stop(p->mix, tr); p->mix->v[tr].ended = 1; return 0; }
        offset = s->loop_start;
    }
    {
        const Instrument *in = &p->song->instr[t->instr];
        uint32_t ls = s->loop_start;
        t->wave_cnt = 0;
        if (instr_wave(in)) { ls = t->wave_pos = in->wave_first; t->wave_cnt = in->wave_wait + 1; }
        mixer_play(p->mix, tr, smp_data(p, t->instr), s->length, ls, s->loop_len, offset);
        mixer_set_steps(p->mix, tr, in->steps);
    }
    t->snd = t->snd_next = t->instr;
    return 1;
}

/* a moving loop, once a tick */
static void wave_tick(Player *p, int tr)
{
    PlayTrack *t = &p->t[tr];
    const Instrument *in;
    if (!t->wave_cnt || --t->wave_cnt) return;
    if (t->snd <= 0 || t->snd > MAX_INSTR || t->snd_next != t->snd) return;
    in = &p->song->instr[t->snd];
    if (!instr_wave(in)) return;
    t->wave_cnt = in->wave_wait;
    t->wave_pos += in->wave_step;
    if (t->wave_pos >= in->smp.loop_start) { t->wave_pos = in->smp.loop_start; t->wave_cnt = 0; }
    mixer_window(p->mix, tr, t->wave_pos);
}

/* the sample of the track starts again: period, volume and vibrato phase stay */
static void retrigger(Player *p, int tr)
{
    PlayTrack *t = &p->t[tr];
    Instrument *in = &p->song->instr[t->instr];
    if (in->smp.length) strike(p, tr, t->start);
    else if (p->song->flags & SONGF_PT_SWAP) { mixer_stop(p->mix, tr); p->mix->v[tr].ended = 1; }
}

static void row_effects_tick0(Player *p, int tr, Cell *c)
{
    PlayTrack *t = &p->t[tr];
    int k;
    int midi = track_midi(p, t);
    for (k = 0; k < 2; k++) {
        int cmd = k ? c->cmd2 : c->cmd;
        int arg = k ? c->arg2 : c->arg;
        t->cmd[k] = cmd; t->arg[k] = arg;
        if (midi && midi_fx0(p, tr, c, cmd, arg)) continue;
        switch (cmd) {
        case 0x08: {                     /* OctaMED hold (low nibble) / decay (high), only beside note + instrument */
            Instrument *in = (t->instr > 0 && t->instr <= MAX_INSTR) ? &p->song->instr[t->instr] : NULL;
            if (c->note && c->note != NOTE_OFF && c->instr && in && !in->synth) {
                t->hold = (arg & 15) ? (arg & 15) : -1;
                t->decay = (arg & 15) ? (arg >> 4) : -1;
            }
            break;
        }
        case 0x03: if (arg) t->porta_speed = arg; break;
        case 0x04: case 0x14:
            if (arg >> 4) t->vib_speed = arg >> 4;
            if (arg & 15) t->vib_depth = arg & 15;
            break;
        case 0x07:
            if (arg >> 4) t->trem_speed = arg >> 4;
            if (arg & 15) t->trem_depth = arg & 15;
            break;
        case 0x09: if (arg) { p->tpl = arg > 32 ? 32 : arg; } break;
        case 0x0B: p->next_seq = arg; p->next_row = 0; break;
        case 0x0C: t->vol = arg > 64 ? 64 : arg; break;
        case 0x0F:
            if (arg == 0x00) { p->next_row = 0; if (p->next_seq < 0) p->next_seq = p->seq_pos + 1; }
            else if (arg <= 0xF0) { p->bpm = arg < BPM_MIN ? BPM_MIN : arg; p->bpm_frac = 0; calc_tick_len(p); }
            else if (arg == 0xFE) { p->mode = PLAY_STOP; p->ended = 1; }
            else if (arg == 0xFF) { mixer_stop(p->mix, tr); t->syn.active = 0; }   /* OctaMED: the synth volume stays */
            else if (arg == 0xF1) t->retrig_at = 3;       /* one replay on tick 3 (OctaMED, measured at TPL 6/7/8) */
            else if (arg == 0xF3) t->retrig = 2;          /* = 1F02 */
            else if (arg == 0xF8 || arg == 0xF9) { p->filter = arg - 0xF7; if (p->filter_out) p->filter_out(arg == 0xF9); }
            break;
        case 0x11: case 0x12:
            if (p->song->flags & SONGF_MED_MIX) { med_mix_slide(p, t, cmd, arg); break; }
            if (cmd == 0x11) { t->period -= arg * 16; if (t->period < PERIOD_MIN) t->period = PERIOD_MIN; }
            else { t->period += arg * 16; if (t->period > PERIOD_MAX) t->period = PERIOD_MAX; }
            break;
        case 0x16:
            if (!arg) t->loop_row = p->row;
            else {
                if (!t->loop_count) t->loop_count = arg;
                else t->loop_count--;
                if (t->loop_count) p->next_row = t->loop_row | 0x10000;
            }
            break;
        case 0x18: if (arg) t->cut_tick = arg; else t->vol = 0; break;
        case 0x1A: t->vol += arg; if (t->vol > 64) t->vol = 64; break;
        case 0x1B: t->vol -= arg; if (t->vol < 0) t->vol = 0; break;
        case 0x1D: p->next_row = arg; if (p->next_seq < 0) p->next_seq = p->seq_pos + 1; break;
        case 0x1E: if (!p->repeat_line) p->repeat_line = arg + 1; break;
        case 0x1F: if (arg & 15) t->retrig = arg & 15; break;
        case 0x23:
            if (arg >> 4 == 3) t->wave = (uint8_t)((t->wave & ~8) | (arg & 15 ? 8 : 0));
            else if (arg >> 4 == 4) t->wave = (uint8_t)((t->wave & ~7) | (arg & 7));
            else if (arg >> 4 == 7) t->wave = (uint8_t)((t->wave & ~0x70) | (arg & 7) << 4);
            else if (arg >> 4 == 15) { t->inv = (uint8_t)(arg & 15); invert_loop(p, t); }
            break;
        case 0x2B: p->bpm = 240 + arg; p->bpm_frac = 0; calc_tick_len(p); break;
        case 0x2D:
            if (arg) {
                uint32_t b100 = (390625u + (10u + (arg > 10 ? 10 : arg))) / (2u * (10u + (arg > 10 ? 10 : arg)));
                p->bpm = (int)(b100 / 100); p->bpm_frac = (int)(b100 % 100);
                calc_tick_len(p);
            }
            break;
        case 0x2C:
            if (arg >= 8) {
                uint32_t b100 = ((uint32_t)arg * 100000u + 132u) / 264u;
                p->bpm = (int)(b100 / 100); p->bpm_frac = (int)(b100 % 100);
                calc_tick_len(p);
            }
            break;
        case 0x2E: { int pn = (int8_t)arg; t->pan = pn < -16 ? -16 : pn > 16 ? 16 : pn; t->pan_set = 1; break; }
        case 0x21: case 0x22: if (arg) med_mix_slide(p, t, cmd, arg); break;   /* also on tick 0 */
        case 0x20:                                    /* 20xx: move the sample position by xx*256 (signed) */
            if (arg) mixer_seek_rel(p->mix, tr, (int32_t)(int8_t)arg * 256);
            break;
        case 0x2F:
            /* E1..E6: echo depth. OctaMED's mix player (measured) uses shift 7 - x: E1 = 1/64 ... E6 = 1/2,
             * the opposite of its manual: imported Mix songs (SONGF_MED_MIX) follow the program, the
             * others the manual (E1 = 1/2). D0..D4 / DC..DF: stereo separation 0..4 / -4..-1 */
            if (arg >= 0xE1 && arg <= 0xE6)
                mixer_set_echo_depth(p->mix, (p->song->flags & SONGF_MED_MIX) ? 7 - (arg - 0xE0) : arg - 0xE0);
            else if ((arg >= 0xD0 && arg <= 0xD4) || (arg >= 0xDC && arg <= 0xDF)) mixer_set_med_sep(p->mix, ((arg & 15) ^ 8) - 8);
            break;
        }
    }
    if (midi) return;                    /* the note starts after every track's row (play_row) */
    if (p->song->flags & SONGF_MED_MIX)
        for (k = 0; k < 2; k++) {
            if (t->cmd[k] == 0x04 || t->cmd[k] == 0x06) med_mix_vibrato(p, t, 0);
            else if (t->cmd[k] == 0x14) med_mix_vibrato(p, t, 1);
            else if (t->cmd[k] == 0x07) do_tremolo(t, 1);
            else if (t->cmd[k] == 0x00) do_arpeggio(p, t, t->arg[k]);
        }
    /* OctaMED (not ST-compatible) slides: they also act on the first tick */
    if (p->song->flags & SONGF_MED_SLIDES) {
        for (k = 0; k < 2; k++) {
            int cmd = t->cmd[k], arg = t->arg[k];
            switch (cmd) {
            case 0x01: case 0x02:
                if (p->song->flags & SONGF_MED_MIX) { med_mix_slide(p, t, cmd, arg); break; }
                if (cmd == 0x01) { t->period -= arg * 16; if (t->period < PERIOD_MIN) t->period = PERIOD_MIN; }
                else { t->period += arg * 16; if (t->period > PERIOD_MAX) t->period = PERIOD_MAX; }
                break;
            case 0x03: tone_porta(p, t); break;
            case 0x05: tone_porta(p, t); do_volslide(t, arg); break;
            case 0x06: do_volslide(t, arg); break;
            case 0x0A: case 0x0D: do_volslide(t, arg); break;
            }
        }
    }
    if ((p->song->flags & SONGF_PT_SWAP) && !midi && t->instr && cell_pt_retrig(c)) retrigger(p, tr);
}

static void row_effects_tick(Player *p, int tr)
{
    PlayTrack *t = &p->t[tr];
    int k, mix = (p->song->flags & SONGF_MED_MIX) != 0;
    t->vib_out = 0; t->trem_out = 0; t->arp_out = 0;
    if (track_midi(p, t)) {
        midi_tick(p, tr);
        if (((t->retrig && p->tick % t->retrig == 0) || (t->retrig_at && p->tick == t->retrig_at)) && t->midi_note >= 0) {
            int8_t n = t->midi_note;                  /* 1Fxy / 0FF1 / 0FF3: the note again */
            midi_track_off(p, t);
            t->midi_pending = n;
            midi_note_start(p, tr);
        }
        return;
    }
    for (k = 0; k < 2; k++) {
        int cmd = t->cmd[k], arg = t->arg[k];
        switch (cmd) {
        case 0x00: do_arpeggio(p, t, arg); break;
        case 0x01: case 0x02:
            if (p->song->flags & SONGF_MED_MIX) { med_mix_slide(p, t, cmd, arg); break; }
            if (cmd == 0x01) { t->period -= arg * 16; if (t->period < PERIOD_MIN) t->period = PERIOD_MIN; }
            else { t->period += arg * 16; if (t->period > PERIOD_MAX) t->period = PERIOD_MAX; }
            break;
        case 0x21: case 0x22: if (arg) med_mix_slide(p, t, cmd, arg); break;
        case 0x03: tone_porta(p, t); break;
        case 0x04: if (mix) med_mix_vibrato(p, t, 0); else do_vibrato(t, 0); break;
        case 0x14: if (mix) med_mix_vibrato(p, t, 1); else do_vibrato(t, 1); break;
        case 0x05: tone_porta(p, t); do_volslide(t, arg); break;
        case 0x06: if (mix) med_mix_vibrato(p, t, 0); else do_vibrato(t, 0); do_volslide(t, arg); break;
        case 0x07: do_tremolo(t, mix); break;
        case 0x0A: case 0x0D: do_volslide(t, arg); break;
        }
    }
    if (t->cut_tick && p->tick == t->cut_tick) { t->vol = 0; t->cut_tick = 0; }
    if (((t->retrig && p->tick % t->retrig == 0) || (t->retrig_at && p->tick == t->retrig_at)) && t->instr) {
        retrigger(p, tr);
    }
}

/* ProTracker's instrument number without a note (or with a portamento): the sound that plays gives way to the loop of the
 * new one when it comes to its end */
static void pt_swap(Player *p, int tr)
{
    PlayTrack *t = &p->t[tr];
    const Instrument *in = &p->song->instr[t->instr];
    if (!p->mix->v[tr].nx_on) t->snd = t->snd_next;
    t->snd_next = t->instr;
    mixer_next(p->mix, tr, smp_data(p, t->instr), in->type == INST_EMPTY ? 0 : in->smp.length, in->smp.loop_start, in->smp.loop_len);
}

static int seq_block(Player *p, int pos)
{
    Song *s = p->song;
    if (pos < 0 || pos >= s->seq_len) return -1;
    return s->seq[pos] < s->num_blocks ? s->seq[pos] : -1;
}

static void play_row(Player *p)
{
    Song *s = p->song;
    Block *b;
    int tr;
    if (p->block < 0 || p->block >= s->num_blocks) { p->mode = PLAY_STOP; return; }
    b = s->blocks[p->block];
    if (p->row >= b->rows) p->row = 0;
    p->vis_row = p->row; p->vis_block = p->block; p->vis_seq = p->seq_pos;
    for (tr = 0; tr < s->tracks && tr < MAX_TRACKS; tr++) {
        Cell *c = block_cell(b, p->row, tr);
        PlayTrack *t = &p->t[tr];
        uint32_t offset = 0;
        int moves = (s->flags & SONGF_PT_START) != 0, nine = c->cmd == 0x19 || c->cmd2 == 0x19, waits, strikes;
        int swap = (s->flags & SONGF_PT_SWAP) && c->instr && cell_pt_swap(c, &s->instr[c->instr]);
        t->cut_tick = 0; t->retrig = 0; t->retrig_at = 0; t->delay_tick = -1;
        t->vib_out = 0; t->trem_out = 0; t->arp_out = 0;
        if (p->repeating) {                  /* 1E / EEx: the row repeats without new notes */
            invert_loop(p, t);               /* (not on the first tick of a new row) */
            row_effects_tick0(p, tr, c);
            apply_voice(p, tr);
            continue;
        }
        if (c->cmd == 0x19 || c->cmd2 == 0x19) {
            int a = c->cmd == 0x19 ? c->arg : c->arg2;
            if (a) t->last_offset = (uint32_t)a * 256;
            offset = t->last_offset;
        }
        waits = !swap && ((c->cmd == 0x1F && (c->arg >> 4)) || (c->cmd2 == 0x1F && (c->arg2 >> 4)) || cell_fx(c, 0x0F, 0xF2) || cell_fx(c, 0x0F, 0xF4) || cell_fx(c, 0x0F, 0xF5));
        strikes = moves && nine && !waits && c->note && c->note != NOTE_OFF;
        if (moves) {
            if (c->instr && !waits) t->start = 0;
            if (strikes) move_start(p, t, c->instr ? c->instr : t->instr);
            offset = t->start;
        }
        if (swap) { trigger(p, tr, c, offset); pt_swap(p, tr); }          /* a note delay does not hold it back */
        else if (waits) {
            /* 0FF2 = 1F30; 0FF4 / 0FF5: tick TPL/3 and 2*(TPL/3), as OctaMED (integer division) */
            t->delay_tick = c->cmd == 0x1F && (c->arg >> 4) ? (c->arg >> 4) : c->cmd2 == 0x1F && (c->arg2 >> 4) ? (c->arg2 >> 4) : cell_fx(c, 0x0F, 0xF2) ? 3 :
                            cell_fx(c, 0x0F, 0xF4) ? p->tpl / 3 : 2 * (p->tpl / 3);
            t->pending = *c;
        } else trigger(p, tr, c, offset);
        if (c->vol) t->vol = c->vol - 1;
        row_effects_tick0(p, tr, c);
        if (moves && nine) move_start(p, t, t->instr);
        apply_voice(p, tr);
    }
    /* MIDI: the notes start once every track has stopped its old note and sent its commands
     * (OctaMED: all note offs of the row, then the note ons) */
    for (tr = 0; tr < s->tracks && tr < MAX_TRACKS; tr++)
        if (p->t[tr].midi_pending >= 0) midi_note_start(p, tr);
}

static void advance_row(Player *p)
{
    Song *s = p->song;
    Block *b = s->blocks[p->block];
    int held = p->repeating && (s->flags & SONGF_PT_SWAP);
    if (p->repeat_line > 1) { p->repeat_line--; p->repeating = 1; return; }
    p->repeat_line = 0;
    p->repeating = 0;
    if (p->next_row >= 0 && (p->next_row & 0x10000)) {     /* loop inside block */
        p->row = p->next_row & 0xffff;
        p->next_row = p->next_seq = -1;                    /* a jump on the same row waits for the loop's last turn */
        return;
    }
    if (p->next_seq >= 0 || p->next_row >= 0) {
        int row = (p->next_row >= 0 ? p->next_row : 0) + (held ? 1 : 0);      /* ProTracker, EEx and a jump on one row: the jump comes at once and the delay
                                                                               * goes on over there, on a row whose notes never play */
        int seq = p->next_seq >= 0 ? p->next_seq : p->seq_pos + 1;
        p->next_row = p->next_seq = -1;
        if (p->mode == PLAY_BLOCK) { p->row = 0; return; }
        if (seq >= s->seq_len || seq_block(p, seq) < 0) { seq = 0; p->ended = 1; p->loop_count++; }
        p->seq_pos = seq;
        p->block = seq_block(p, seq);
        p->row = row < s->blocks[p->block]->rows ? row : 0;
        return;
    }
    p->row++;
    if (p->row >= b->rows) {
        p->row = 0;
        if (p->mode == PLAY_SONG) {
            p->seq_pos++;
            if (p->seq_pos >= s->seq_len || seq_block(p, p->seq_pos) < 0) { p->seq_pos = 0; p->ended = 1; p->loop_count++; }
            p->block = seq_block(p, p->seq_pos);
            if (p->block < 0) p->mode = PLAY_STOP;
        }
    }
}

/* OctaMED synth: run the tables for this tick, swap the waveform if asked */
static void synth_tick(Player *p, int tr)
{
    PlayTrack *t = &p->t[tr];
    Instrument *in = (t->instr > 0 && t->instr <= MAX_INSTR) ? &p->song->instr[t->instr] : NULL;
    MedSynth *m;
    if (!in || !(m = in->synth) || !t->syn.active) return;
    if (p->tick == 0 && !p->repeating) {               /* 0E xx: jump in the waveform table */
        int k;
        for (k = 0; k < 2; k++)
            if (t->cmd[k] == 0x0E) medsynth_jump(m, &t->syn, t->arg[k], t->syn.sc[1].next == 0);
    }
    medsynth_tick(m, &t->syn, in->smp.data, in->smp.length);
    if (t->syn.wave_changed) {
        int w = t->syn.wave;
        t->syn.wave_changed = 0;
        if (w == 0) mixer_swap(p->mix, tr, in->smp.data, in->smp.length, in->smp.loop_start, in->smp.loop_len);
        else if (w > 0 && w < m->nwaves && m->wave[w]) mixer_swap(p->mix, tr, m->wave[w], m->wlen[w], 0, m->wlen[w]);
    }
    apply_voice(p, tr);
}

/* OctaMED hold/decay, once per tick: the hold counts down, then the volume
 * falls by 'decay' per tick (decay 0 = silence at once) */
static void hold_tick(PlayTrack *t)
{
    if (t->hold == 0) {
        int d = t->decay ? t->decay : t->vol;
        t->vol -= d;
        if (t->vol <= 0) { t->vol = 0; t->hold = t->decay = -1; }
    }
    if (t->hold > 0 && !t->hold_sus) t->hold--;
}

/* after a row: does the next row of this track sustain the hold?
 * (instrument without note, or note with 03 toneporta) */
static void hold_check_next(Player *p, int tr)
{
    PlayTrack *t = &p->t[tr];
    Block *b;
    Cell *n;
    t->hold_sus = 0;
    if (t->hold <= 0 || p->block < 0 || p->block >= p->song->num_blocks) return;
    b = p->song->blocks[p->block];
    if (p->row + 1 >= b->rows) return;
    n = block_cell(b, p->row + 1, tr);
    if ((!n->note && n->instr) || (n->note && n->note != NOTE_OFF && (n->cmd == 0x03 || n->cmd2 == 0x03))) t->hold_sus = 1;
}

static void jam_tick(Player *p);

static void do_tick(Player *p)
{
    int tr;
    Song *s = p->song;
    if (p->mode == PLAY_STOP) return;
    if (p->tick_hook) p->tick_hook(p->tick_ud, p->tick, p->row);
    if (p->tick == 0) {
        play_row(p);
        for (tr = 0; tr < s->tracks && tr < MAX_TRACKS; tr++) {
            if (!p->repeating) hold_check_next(p, tr);
            if (track_midi(p, &p->t[tr])) continue;
            if (p->t[tr].hold >= 0) { hold_tick(&p->t[tr]); apply_voice(p, tr); }
            synth_tick(p, tr);
        }
    } else {
        for (tr = 0; tr < s->tracks && tr < MAX_TRACKS; tr++) {
            PlayTrack *t = &p->t[tr];
            invert_loop(p, t);
            if (t->delay_tick > 0 && p->tick == t->delay_tick) {
                if (t->pending.instr) t->start = 0;
                trigger(p, tr, &t->pending, t->start);
                if (t->pending.vol) t->vol = t->pending.vol - 1;
                t->delay_tick = -1;
                if (t->midi_pending >= 0) midi_note_start(p, tr);
            }
            row_effects_tick(p, tr);
            if (p->t[tr].hold >= 0) hold_tick(&p->t[tr]);
            apply_voice(p, tr);
            synth_tick(p, tr);
        }
    }
    for (tr = 0; tr < s->tracks && tr < MAX_TRACKS; tr++) wave_tick(p, tr);
    if (p->jam_syn) jam_tick(p);
    if (++p->tick >= p->tpl) {
        p->tick = 0;
        if (p->mode != PLAY_STOP) advance_row(p);
    }
}

/* the song's initial tempo: its BPM / TPL, then the tempo commands on its very first row
 * (where MOD and MED songs often set it). Playback started anywhere else uses it too */
static void initial_tempo(Player *p)
{
    Song *s = p->song;
    int first = seq_block(p, 0), tr, k;
    p->tpl = s->tpl; p->bpm = s->bpm; p->bpm_frac = s->bpm_frac;
    if (first < 0) return;
    for (tr = 0; tr < s->tracks && tr < MAX_TRACKS; tr++) {
        const Cell *c = block_cell(s->blocks[first], 0, tr);
        for (k = 0; k < 2; k++) {
            int cmd = k ? c->cmd2 : c->cmd, arg = k ? c->arg2 : c->arg;
            if (cmd == 0x09 && arg) p->tpl = arg > 32 ? 32 : arg;
            else if (cmd == 0x0F && arg >= 1 && arg <= 0xF0) { p->bpm = arg < BPM_MIN ? BPM_MIN : arg; p->bpm_frac = 0; }
            else if (cmd == 0x2B) { p->bpm = 240 + arg; p->bpm_frac = 0; }
            else if (cmd == 0x2C && arg >= 8) {
                uint32_t b100 = ((uint32_t)arg * 100000u + 132u) / 264u;
                p->bpm = (int)(b100 / 100); p->bpm_frac = (int)(b100 % 100);
            }
            else if (cmd == 0x2D && arg) {
                uint32_t t = 10u + (arg > 10 ? 10 : arg), b100 = (390625u + t) / (2u * t);
                p->bpm = (int)(b100 / 100); p->bpm_frac = (int)(b100 % 100);
            }
        }
    }
}

void player_start(Player *p, PlayMode mode, int seq_pos, int block, int row)
{
    Song *s = p->song;
    int tr;
    for (tr = 0; tr < MAX_TRACKS; tr++) mixer_stop(p->mix, tr);
    inv_start(p);
    player_midi_silence(p, 0);
    for (tr = 0; tr < MAX_TRACKS; tr++) {
        mixer_stop(p->mix, tr); memset(&p->t[tr], 0, sizeof(PlayTrack));
        p->t[tr].vol = 64; p->t[tr].delay_tick = -1; p->t[tr].hold = p->t[tr].decay = -1;
        p->t[tr].midi_ch = p->t[tr].midi_note = p->t[tr].midi_pending = -1; p->t[tr].midi_hold = -1;
    }
    for (tr = 0; tr < 16; tr++) p->midi_prog[tr] = -1;     /* the first note of each instrument sends its program */
    for (tr = 1; tr <= MAX_INSTR; tr++) p->midi_preset[tr] = s->instr[tr].midi_preset;
    initial_tempo(p);
    mixer_set_echo_levels(p->mix, s->echo_level, s->echo_fb, s->echo_fir);
    mixer_set_echo(p->mix, s->echo_type, s->echo_depth, s->echo_ms);
    mixer_set_med_sep(p->mix, s->med_sep);
    p->mix->gain = s->mix_gain ? s->mix_gain : 100;
    calc_tick_len(p);
    p->seq_pos = seq_pos;
    p->block = mode == PLAY_SONG ? seq_block(p, seq_pos) : block;
    if (p->block < 0) p->block = 0;
    p->row = row;
    p->tick = 0;
    p->frames_left = 0;
    p->repeat_line = 0;
    p->repeating = 0;
    p->next_row = p->next_seq = -1;
    p->ended = 0;
    p->loop_count = 0;
    p->filter = 0;
    p->mode = mode;
}

void player_stop(Player *p)
{
    int tr;
    if (p->mode != PLAY_STOP) p->stopped_mode = p->mode;
    p->mode = PLAY_STOP;
    p->render_pos = 0;
    midi_discard(p);
    for (tr = 0; tr < MAX_TRACKS; tr++) { mixer_stop(p->mix, tr); midi_track_off(p, &p->t[tr]); }
    inv_free(p);
}

int player_continue(Player *p)
{
    Song *s = p->song;
    PlayMode mode = p->stopped_mode;
    int tr, tpl = p->tpl, bpm = p->bpm, frac = p->bpm_frac;
    int seq = p->seq_pos, block = p->block, row = p->row;
    int filter = p->filter;
    struct { int instr, vol, porta; uint8_t wave; } keep[MAX_TRACKS];
    if (mode == PLAY_STOP || p->mode != PLAY_STOP) return 0;
    /* the song may have been edited meanwhile */
    if (seq < 0 || seq >= s->seq_len) seq = 0;
    if (block < 0 || block >= s->num_blocks) block = 0;
    if (row < 0 || row >= s->blocks[mode == PLAY_SONG ? seq_block(p, seq) : block]->rows) row = 0;
    for (tr = 0; tr < MAX_TRACKS; tr++) { keep[tr].instr = p->t[tr].instr; keep[tr].vol = p->t[tr].vol; keep[tr].porta = p->t[tr].porta_speed; keep[tr].wave = p->t[tr].wave; }
    player_start(p, mode, seq, block, row);
    p->tpl = tpl; p->bpm = bpm; p->bpm_frac = frac;
    calc_tick_len(p);
    /* rows further on may rely on the track's instrument and volume */
    for (tr = 0; tr < MAX_TRACKS; tr++) { p->t[tr].instr = keep[tr].instr; p->t[tr].vol = keep[tr].vol; p->t[tr].porta_speed = keep[tr].porta; p->t[tr].wave = keep[tr].wave; }
    p->filter = filter;
    if (filter && p->filter_out) p->filter_out(filter == 2);
    return 1;
}

void player_midi_silence(Player *p, int reset)
{
    int i;
    p->render_pos = 0;
    midi_discard(p);
    for (i = 0; i < MAX_TRACKS; i++) midi_track_off(p, &p->t[i]);
    for (i = 0; i < 4; i++)
        if (p->jam_midi[i][1] >= 0) { midi_send(p, 0x90 | p->jam_midi[i][0], p->jam_midi[i][1], 0, 3); p->jam_midi[i][1] = -1; }
    if (reset)
        for (i = 0; i < 16; i++) {
            if (p->midi_bend[i]) midi_bend(p, i, 0);
            p->midi_prog[i] = -1;
        }
}

void player_jam(Player *p, int voice, int instr, int note)
{
    Song *s = p->song;
    Instrument *in;
    int32_t per;
    uint64_t hz;
    if (instr < 1 || instr > MAX_INSTR || note < 1 || note > NOTE_MAX) return;
    in = &s->instr[instr];
    if (voice >= MIX_JAM && voice < MIX_JAM + 4) {
        int8_t *jm = p->jam_midi[voice - MIX_JAM];
        if (jm[1] >= 0) { midi_send(p, 0x90 | jm[0], jm[1], 0, 3); jm[1] = -1; }
        if (in->midi_ch) {
            int ch = in->midi_ch - 1, vel = midi_velocity(p, -1, in->volume);
            p->render_pos = 0;
            if (!vel) return;
            if (!p->midi_preset[instr]) p->midi_preset[instr] = in->midi_preset;
            midi_program(p, instr, ch);
            jm[0] = (int8_t)ch; jm[1] = (int8_t)player_midi_note(in, note);
            midi_send(p, 0x90 | ch, jm[1], vel, 3);
            if (in->midi_flags & MIDIF_NO_NOTEOFF) jm[1] = -1;
            return;
        }
    }
    if (!in->smp.data) return;
    note += in->transpose;
    if (note < 1) note = 1;
    if (note > NOTE_MAX) note = NOTE_MAX;
    per = player_note_period(note, in->finetune);
    hz = ((uint64_t)PAL_CLOCK * 16 * 65536 / (uint64_t)per) * in->smp.base_rate / PT_C2_RATE;
    mixer_play(p->mix, voice, in->smp.data, in->smp.length, in->smp.loop_start, in->smp.loop_len, 0);
    mixer_set_steps(p->mix, voice, in->steps);
    mixer_set_rate(p->mix, voice, hz);
    mixer_set_vol(p->mix, voice, in->volume, 0);
    if (voice >= MIX_JAM && voice < MIX_JAM + 4) {
        int v = voice - MIX_JAM;
        PlayTrack *j = &p->jam[v];
        j->instr = instr;
        j->period = per;
        j->vol = in->volume > 64 ? 64 : in->volume;
        if (in->synth) { medsynth_trigger(&j->syn); p->jam_syn |= 1 << v; }
        else { j->syn.active = 0; p->jam_syn &= ~(1 << v); }
    }
}

void player_jam_off(Player *p, int voice)
{
    mixer_stop(p->mix, voice);
    if (voice >= MIX_JAM && voice < MIX_JAM + 4) {
        int8_t *jm = p->jam_midi[voice - MIX_JAM];
        p->render_pos = 0;
        if (jm[1] >= 0) { midi_send(p, 0x90 | jm[0], jm[1], 0, 3); jm[1] = -1; }
    }
    if (voice >= MIX_JAM && voice < MIX_JAM + 4) p->jam_syn &= ~(1 << (voice - MIX_JAM));
}

void player_stop_instr(Player *p, int instr)
{
    int tr, v;
    for (tr = 0; tr < MAX_TRACKS; tr++)
        if (p->t[tr].instr == instr || (p->mix->v[tr].active && (p->t[tr].snd == instr || p->t[tr].snd_next == instr))) { mixer_stop(p->mix, tr); p->t[tr].syn.active = 0; midi_track_off(p, &p->t[tr]); }
    for (v = 0; v < 4; v++)
        if (p->jam[v].instr == instr) { mixer_stop(p->mix, MIX_JAM + v); p->jam[v].syn.active = 0; p->jam_syn &= ~(1 << v); }
    /* the audition (Sample Editor's loop play) plays the frames without an instrument number: found by its data */
    if (instr >= 1 && instr <= MAX_INSTR && p->song && p->mix->v[PLAYER_AUDITION_VOICE].active &&
        p->mix->v[PLAYER_AUDITION_VOICE].data == p->song->instr[instr].smp.data) mixer_stop(p->mix, PLAYER_AUDITION_VOICE);
    if (instr >= 0 && instr <= MAX_INSTR) { free(p->inv[instr]); p->inv[instr] = NULL; }
}

/* one tick of the synth scripts of the jam voices (keyboard preview) */
static void jam_tick(Player *p)
{
    int v;
    for (v = 0; v < 4; v++) {
        PlayTrack *j = &p->jam[v];
        Instrument *in;
        MedSynth *m;
        int32_t per;
        int vol;
        if (!(p->jam_syn & (1 << v))) continue;
        in = (j->instr > 0 && j->instr <= MAX_INSTR) ? &p->song->instr[j->instr] : NULL;
        if (!in || !(m = in->synth) || !j->syn.active || !in->smp.data) { p->jam_syn &= ~(1 << v); continue; }
        medsynth_tick(m, &j->syn, in->smp.data, in->smp.length);
        if (j->syn.wave_changed) {
            int w = j->syn.wave;
            j->syn.wave_changed = 0;
            if (w == 0) mixer_swap(p->mix, MIX_JAM + v, in->smp.data, in->smp.length, in->smp.loop_start, in->smp.loop_len);
            else if (w > 0 && w < m->nwaves && m->wave[w]) mixer_swap(p->mix, MIX_JAM + v, m->wave[w], m->wlen[w], 0, m->wlen[w]);
        }
        per = medsynth_period(&j->syn, j->period);
        vol = medsynth_volume(&j->syn, j->vol, (p->song->flags & SONGF_MED_MIX) != 0);
        if (per < per_min(in)) per = per_min(in);
        mixer_set_rate(p->mix, MIX_JAM + v, per_hz16(in, per));
        mixer_set_vol(p->mix, MIX_JAM + v, vol < 0 ? 0 : vol > 64 ? 64 : vol, 0);
    }
}

/* 0FF9: the Amiga 500's "LED" filter, 12 dB per octave from 3091 Hz (10k + 10k, 6.8 nF, 3.9 nF: Q 0.66), in integers */
static void amiga_filter(Player *p, int16_t *out, uint32_t n)
{
    int c;
    if (p->flt_rate != (int32_t)p->mix->rate) {
        double x = 3.14159265358979 * 3090.5 / p->mix->rate, x2, k, d;
        if (x > 0.7) return;                                      /* a rate so low that nothing is left to cut */
        x2 = x * x;
        k = x * (1 + x2 * (1.0 / 3 + x2 * (2.0 / 15 + x2 * (17.0 / 315 + x2 * 62.0 / 2835))));      /* tan x */
        d = 1 + k / 0.660 + k * k;
        p->flt_b = (int32_t)(k * k / d * 268435456.0);            /* 28 fraction bits */
        p->flt_a1 = (int32_t)(2 * (1 - k * k) / d * 268435456.0);
        p->flt_a2 = (int32_t)((k / 0.660 - 1 - k * k) / d * 268435456.0);
        p->flt_rate = (int32_t)p->mix->rate;
        memset(p->flt_x, 0, sizeof p->flt_x); memset(p->flt_y, 0, sizeof p->flt_y);
    }
    for (c = 0; c < 2; c++) {                                     /* samples with 8 more bits in the filter */
        int32_t x1 = p->flt_x[c][0], x2 = p->flt_x[c][1], y1 = p->flt_y[c][0], y2 = p->flt_y[c][1];
        uint32_t i;
        for (i = 0; i < n; i++) {
            int32_t in = out[2 * i + c] * 256, y, o;
            y = (int32_t)(((int64_t)p->flt_b * ((int64_t)in + 2 * (int64_t)x1 + x2) + (int64_t)p->flt_a1 * y1 + (int64_t)p->flt_a2 * y2 + 134217728) >> 28);
            x2 = x1; x1 = in; y2 = y1; y1 = y;
            o = (y + 128) >> 8;
            out[2 * i + c] = (int16_t)(o > 32767 ? 32767 : o < -32768 ? -32768 : o);
        }
        p->flt_x[c][0] = x1; p->flt_x[c][1] = x2; p->flt_y[c][0] = y1; p->flt_y[c][1] = y2;
    }
}

void player_render(Player *p, int16_t *out, uint32_t frames)
{
    uint32_t done = 0;
    while (frames) {
        uint32_t n;
        p->render_pos = done;
        if (p->mode == PLAY_STOP) {
            /* stopped: only the jam voices' synth scripts need a tick clock */
            if (!p->jam_syn || !p->tick_frames) { mixer_render(p->mix, out, frames); return; }
            if (p->jam_frames_left < 256) { jam_tick(p); p->jam_frames_left += p->tick_frames; }
            n = p->jam_frames_left >> 8;
            if (n > frames) n = frames;
            if (!n) continue;
            mixer_render(p->mix, out, n);
            p->jam_frames_left -= n << 8;
            out += n * 2;
            frames -= n;
            done += n;
            continue;
        }
        if (p->frames_left < 256) {
            do_tick(p);
            p->frames_left += p->tick_frames;
            if (p->mode == PLAY_STOP) { midi_all_off(p); continue; }   /* 0FFE or the end: MIDI notes stop */
        }
        n = p->frames_left >> 8;
        if (n > frames) n = frames;
        if (!n) continue;
        mixer_render(p->mix, out, n);
        if (p->filter == 2 && !p->filter_out) amiga_filter(p, out, n);
        p->frames_left -= n << 8;
        out += n * 2;
        frames -= n;
        done += n;
    }
    p->render_pos = 0;
}

/* ------------------------------------------------------------------ audition (fine tune window, Sample Editor) */
static void audition_loop_of(const Instrument *in, int continuous, uint32_t *ls, uint32_t *ll)
{
    *ls = in->smp.loop_start, *ll = in->smp.loop_len;
    if (*ls >= in->smp.length) *ls = 0, *ll = 0;
    if (*ls + *ll > in->smp.length) *ll = in->smp.length - *ls;
    if (!*ll && continuous) *ls = 0, *ll = in->smp.length;
}

void player_audition(Player *p, const Instrument *in, int note, int continuous)
{
    uint32_t ls, ll;
    uint64_t hz;
    if (!in || !in->smp.data || !in->smp.length) return;
    audition_loop_of(in, continuous, &ls, &ll);
    if (note > 0) {
        int32_t per;
        note += in->transpose;
        if (note < 1) note = 1;
        if (note > NOTE_MAX) note = NOTE_MAX;
        per = player_note_period(note, in->finetune);
        hz = ((uint64_t)PAL_CLOCK * 16 * 65536 / (uint64_t)per) * in->smp.base_rate / PT_C2_RATE;
    } else hz = (uint64_t)in->smp.base_rate << 16;
    mixer_play(p->mix, PLAYER_AUDITION_VOICE, in->smp.data, in->smp.length, ls, ll, 0);
    mixer_set_steps(p->mix, PLAYER_AUDITION_VOICE, in->steps);
    mixer_set_rate(p->mix, PLAYER_AUDITION_VOICE, hz);
    mixer_set_vol(p->mix, PLAYER_AUDITION_VOICE, in->volume > 64 ? 64 : in->volume, 0);
}

void player_audition_loop(Player *p, const Instrument *in, int continuous)
{
    uint32_t ls, ll;
    MixVoice *v = &p->mix->v[PLAYER_AUDITION_VOICE];
    uint32_t end;
    if (!in || !in->smp.data || !in->smp.length || !v->active) return;
    audition_loop_of(in, continuous, &ls, &ll);
    end = ll ? ls + ll : in->smp.length;              /* as mixer_play: a looping voice's length is its loop's end */
    if (v->pos >= end) { v->pos = ll ? ls : end - 1; v->frac = 0; }   /* past the new end: on into the loop */
    mixer_swap(p->mix, PLAYER_AUDITION_VOICE, in->smp.data, end, ls, ll);
}

void player_audition_off(Player *p) { mixer_stop(p->mix, PLAYER_AUDITION_VOICE); }

long player_audition_pos(const Player *p)
{
    const MixVoice *v = &p->mix->v[PLAYER_AUDITION_VOICE];
    return v->active ? (long)v->pos : -1;
}

void player_jam_release(Player *p, int voice)
{
    if (p->keys_synth) player_jam_off(p, voice);
}

void player_jam_silence(Player *p)
{
    int v;
    for (v = 0; v < 4; v++) player_jam_off(p, MIX_JAM + v);
    player_audition_off(p);
}
