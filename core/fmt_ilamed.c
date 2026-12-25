/* IlaMED - native format. License: GPL-2.0-or-later */
#include "fmt_ilamed.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static uint32_t chunk_begin(IlaBuf *b, const char *id)
{
    buf_put(b, id, 4);
    buf_be32(b, 0);
    return b->size;
}
static void chunk_end(IlaBuf *b, uint32_t start)
{
    if (b->error) return;
    wr_be32(b->data + start - 4, b->size - start);
    if (b->size & 1) buf_u8(b, 0);
}
static void put_str(IlaBuf *b, const char *s, uint32_t n)
{
    char tmp[256];
    memset(tmp, 0, sizeof(tmp));
    { size_t l = strlen(s); memcpy(tmp, s, l < n - 1 ? l : n - 1); }
    buf_put(b, tmp, n);
}

/* One song's chunks: SONG, XTRA and its BLCKs (the first song of the project at the top level, the others inside SBSG) */
static void put_song(IlaBuf *b, const SubSong *s)
{
    uint32_t c;
    int i;
    c = chunk_begin(b, "SONG");
    put_str(b, s->name, 64);
    put_str(b, s->author, 64);
    buf_u8(b, (uint8_t)s->tracks); buf_u8(b, (uint8_t)(s->bpm > 255 ? 255 : s->bpm)); buf_u8(b, (uint8_t)s->tpl);
    buf_u8(b, (uint8_t)s->lpb); buf_u8(b, (uint8_t)s->master_vol); buf_u8(b, 0);
    buf_be16(b, (uint16_t)s->num_blocks);
    buf_be16(b, (uint16_t)s->seq_len);
    for (i = 0; i < s->seq_len; i++) buf_be16(b, s->seq[i]);
    for (i = 0; i < MAX_TRACKS; i++) {
        buf_u8(b, (uint8_t)s->track[i].volume);
        buf_u8(b, (uint8_t)s->track[i].pan);
        buf_u8(b, s->track[i].mute);
    }
    chunk_end(b, c);

    /* XTRA: values that do not fit the version 1 SONG layout */
    c = chunk_begin(b, "XTRA");
    buf_be16(b, (uint16_t)s->bpm);
    buf_be32(b, s->flags);
    buf_u8(b, (uint8_t)s->bpm_frac);
    buf_u8(b, s->echo_type); buf_u8(b, s->echo_depth); buf_be16(b, s->echo_ms);
    buf_be16(b, s->mix_gain);
    buf_u8(b, (uint8_t)s->med_sep);
    buf_u8(b, s->echo_level); buf_u8(b, (uint8_t)s->echo_fb);
    {
        int k, j;
        for (k = 0; k < 8; k++) buf_u8(b, (uint8_t)s->echo_fir[k]);
        for (k = 0; k < 8; k++) {               /* tracks left out of the echo: one bit each */
            uint8_t bits = 0;
            for (j = 0; j < 8; j++) if (s->track[k * 8 + j].no_echo) bits |= (uint8_t)(1 << j);
            buf_u8(b, bits);
        }
    }
    chunk_end(b, c);

    for (i = 0; i < s->num_blocks; i++) {
        const Block *bl = s->blocks[i];
        int w = block_width(bl), r, t;            /* only the tracks the block uses: its width comes back from it */
        c = chunk_begin(b, "BLCK");
        buf_be16(b, bl->rows);
        put_str(b, bl->name, 32);
        buf_u8(b, (uint8_t)w);
        buf_u8(b, sizeof(Cell));
        for (r = 0; r < bl->rows; r++)
            for (t = 0; t < w; t++) {
                const Cell *ce = &bl->cells[(size_t)r * bl->tracks + t];
                uint8_t raw[8] = { ce->note, ce->instr, ce->cmd, ce->arg, ce->cmd2, ce->arg2, ce->vol, 0 };
                buf_put(b, raw, 8);
            }
        chunk_end(b, c);
    }

}

int ilmd_save_mem(const Song *s, IlaBuf *b)
{
    uint32_t form, c;
    int i, k;
    buf_init(b);
    buf_put(b, "FORM", 4); buf_be32(b, 0);
    form = b->size;
    buf_put(b, "ILMD", 4);

    c = chunk_begin(b, "VERS"); buf_be16(b, ILMD_VERSION); chunk_end(b, c);

    {
        static SubSong scratch;     /* a SubSong is 3.5 KB: not on a small stack */
        put_song(b, song_view(s, 0, &scratch));
    }

    for (i = 1; i <= MAX_INSTR; i++) {
        const Instrument *in = &s->instr[i];
        if (in->type == INST_EMPTY && !in->smp.length && !in->midi_ch) continue;
        c = chunk_begin(b, "INST");
        buf_u8(b, (uint8_t)i);
        buf_u8(b, (uint8_t)in->type);
        put_str(b, in->name, 40);
        buf_u8(b, in->volume); buf_u8(b, (uint8_t)in->transpose); buf_u8(b, (uint8_t)in->finetune);
        buf_u8(b, in->hold); buf_u8(b, in->decay); buf_u8(b, in->chip_note);
        buf_be16(b, in->chip_hold_ms); buf_be16(b, in->chip_rel_ms);
        buf_be32(b, in->smp.base_rate);
        buf_be32(b, in->smp.loop_start);
        buf_be32(b, in->smp.loop_len);
        buf_be32(b, in->smp.length);
        buf_u8(b, in->smp.bits ? in->smp.bits : 16);
        buf_u8(b, in->chip_dirty);
        if (in->type == INST_CHIP) {
            uint8_t ser[CHIPPATCH_SER_SIZE];
            chippatch_serialize(&in->patch, ser);
            buf_u8(b, 1);
            buf_put(b, ser, CHIPPATCH_SER_SIZE);
        } else buf_u8(b, 0);
        if (buf_reserve(b, in->smp.length * 2)) {
            for (k = 0; k < (int)in->smp.length; k++) wr_be16(b->data + b->size + k * 2, (uint16_t)in->smp.data[k]);
            b->size += in->smp.length * 2;
        }
        if (in->midi_ch) {                   /* MIDI, after the sample data (older readers stop before it) */
            buf_u8(b, in->midi_ch); buf_be16(b, in->midi_preset); buf_u8(b, in->midi_flags);
        }
        chunk_end(b, c);
        if (in->src.vgm) {                   /* where a converted sample came from (after its INST) */
            const InstrSrc *q = &in->src;
            c = chunk_begin(b, "ISRC");
            buf_u8(b, (uint8_t)i); buf_u8(b, q->vgm); buf_u8(b, q->chip); buf_u8(b, q->inst);
            buf_be32(b, q->start); buf_be32(b, q->end); buf_be32(b, q->loop); buf_be32(b, q->param);
            buf_be32(b, q->rate_mhz); buf_be32(b, q->cur_rate);
            buf_put(b, q->regs, sizeof q->regs);
            chunk_end(b, c);
        }
        if (in->type == INST_CHIP && in->chip_rate) {   /* its own render rate (after its INST) */
            c = chunk_begin(b, "ICRT");
            buf_u8(b, (uint8_t)i);
            buf_be32(b, in->chip_rate);
            chunk_end(b, c);
        }
        if (in->steps) {                     /* played in steps, no interpolation (after its INST) */
            c = chunk_begin(b, "ISTP");
            buf_u8(b, (uint8_t)i); buf_u8(b, 1);
            chunk_end(b, c);
        }
        if (in->wave_step) {                 /* a moving loop (after its INST) */
            c = chunk_begin(b, "IWAV");
            buf_u8(b, (uint8_t)i);
            buf_be32(b, in->wave_first); buf_be16(b, in->wave_step); buf_u8(b, in->wave_wait);
            chunk_end(b, c);
        }
        if (in->synth) {                     /* OctaMED synth tables and waveforms (after its INST) */
            c = chunk_begin(b, "MSYN");
            buf_u8(b, (uint8_t)i);
            medsynth_save(in->synth, b);
            chunk_end(b, c);
        }
    }

    for (i = 1; i < song_count(s); i++) {         /* the other songs of the project */
        static SubSong scratch;
        c = chunk_begin(b, "SBSG");
        put_song(b, song_view(s, i, &scratch));
        chunk_end(b, c);
    }

    {   /* MIDI controller commands 31-3F and messages (10xx) */
        int used = s->midi_nmsg > 0;
        for (i = 0; i < 15; i++) if (s->midi_ctl[i].type) used = 1;
        if (used) {
            c = chunk_begin(b, "MIDI");
            for (i = 0; i < 15; i++) { buf_u8(b, s->midi_ctl[i].type); buf_be16(b, s->midi_ctl[i].num); }
            buf_be16(b, (uint16_t)s->midi_nmsg);
            for (i = 0; i < s->midi_nmsg; i++) {
                put_str(b, s->midi_msg[i].name, 24);
                buf_be32(b, s->midi_msg[i].len);
                if (s->midi_msg[i].len) buf_put(b, s->midi_msg[i].data, s->midi_msg[i].len);
            }
            chunk_end(b, c);
        }
    }

    for (i = 0; i < s->nvsrc; i++) {             /* the VGM files the instruments came from */
        const VgmSource *v = &s->vsrc[i];
        uint16_t pl = (uint16_t)strlen(v->path);
        int k, used = 0;
        /* only those an instrument still comes from: a link nobody asked to keep (its instruments deleted, an
         * Undo of their import) does not stay in the project. Its number stays free: the loader leaves it empty */
        for (k = 1; k <= MAX_INSTR && !used; k++) used = s->instr[k].src.vgm == i + 1;
        if (!used || !v->size) continue;
        /* the VGM of the VGM Editor (VGMD below) is not stored twice: the loader finds it there */
        const int copy = v->data && !(s->vgm_data && s->vgm_size == v->size && !memcmp(s->vgm_data, v->data, v->size));
        c = chunk_begin(b, "VSRC");
        buf_u8(b, (uint8_t)i); buf_u8(b, copy ? 1 : 0);
        buf_be32(b, v->size); buf_be32(b, v->crc);
        buf_be16(b, pl); buf_put(b, v->path, pl);
        if (copy) buf_put(b, v->data, v->size);
        chunk_end(b, c);
    }

    if (s->vgm_data && s->vgm_size) {
        c = chunk_begin(b, "VGMD");
        buf_put(b, s->vgm_data, s->vgm_size);
        chunk_end(b, c);
    }

    if (b->error) { buf_free(b); return 0; }
    wr_be32(b->data + form - 4, b->size - form);
    return 1;
}

int ilmd_probe(const uint8_t *d, uint32_t size)
{
    return size >= 12 && !memcmp(d, "FORM", 4) && !memcmp(d + 8, "ILMD", 4);
}

#define SERR(...) do { if (err) snprintf(err, (size_t)errlen, __VA_ARGS__); return -1; } while (0)
/* The chunks of one song (SONG, BLCK, XTRA), into the live fields of s: 1 handled, 0 not a song chunk, -1 bad. */
/* A block saved with all the song's tracks follows the song's tracks (width 0); a narrower one keeps its own */
static void full_width(Song *s)
{
    int i;
    for (i = 0; i < s->num_blocks; i++)
        if (s->blocks[i] && s->blocks[i]->width >= s->tracks) s->blocks[i]->width = 0;
}

static int song_chunk(Song *s, const uint8_t *id, const uint8_t *p, uint32_t len, int *pblk, int *got_song, char *err, int errlen)
{
    int i, nblk = *pblk;
    if (0) {
        } else if (!memcmp(id, "SONG", 4)) {
            uint32_t need;
            int sl, ntrs;
            if (len < 138) SERR("Bad SONG chunk");
            memcpy(s->name, p, 63); s->name[63] = 0;
            memcpy(s->author, p + 64, 63); s->author[63] = 0;
            s->tracks = p[128]; s->bpm = p[129]; s->tpl = p[130]; s->lpb = p[131]; s->master_vol = p[132];
            if (s->tracks < 1 || s->tracks > MAX_TRACKS) s->tracks = 4;
            if (s->tpl < 1) s->tpl = 6;
            if (s->bpm < 32) s->bpm = 125;
            sl = rd_be16(p + 136);
            /* version 1 stored 8 track settings, version 2 stores MAX_TRACKS (64) */
            need = 138 + (uint32_t)sl * 2 + 8 * 3;
            if (len < need || sl > MAX_SEQ) SERR("Bad sequence");
            s->seq_len = sl;
            for (i = 0; i < sl; i++) s->seq[i] = rd_be16(p + 138 + i * 2);
            ntrs = (int)((len - 138 - (uint32_t)sl * 2) / 3);
            if (ntrs > MAX_TRACKS) ntrs = MAX_TRACKS;
            for (i = 0; i < ntrs; i++) {
                const uint8_t *t = p + 138 + sl * 2 + i * 3;
                s->track[i].volume = (int8_t)t[0]; s->track[i].pan = (int8_t)t[1]; s->track[i].mute = t[2];
            }
            *got_song = 1;
        } else if (!memcmp(id, "BLCK", 4)) {
            int rows, ntr, csz, r, t;
            Block *bl;
            if (len < 36 || nblk >= MAX_BLOCKS) SERR("Bad block");
            rows = rd_be16(p);
            ntr = p[34]; csz = p[35];
            if (rows < 1 || rows > MAX_ROWS || ntr < 1 || csz < 7 || len < 36 + (uint32_t)rows * ntr * csz) SERR("Bad block data");
            bl = block_new(rows, ntr);
            if (!bl) SERR("Out of memory");
            memcpy(bl->name, p + 2, 31); bl->name[31] = 0;
            for (r = 0; r < rows; r++)
                for (t = 0; t < ntr && t < MAX_TRACKS; t++) {
                    const uint8_t *raw = p + 36 + (r * ntr + t) * csz;
                    Cell *ce = block_cell(bl, r, t);
                    ce->note = raw[0]; ce->instr = raw[1]; ce->cmd = raw[2]; ce->arg = raw[3];
                    ce->cmd2 = raw[4]; ce->arg2 = raw[5]; ce->vol = raw[6];
                }
            bl->width = (uint16_t)ntr;        /* narrower than the song: the block uses only these tracks */
            s->blocks[nblk++] = bl;
            s->num_blocks = nblk;
        } else if (!memcmp(id, "XTRA", 4)) {
            if (len >= 2) { int bpm = rd_be16(p); if (bpm >= BPM_MIN && bpm <= BPM_MAX) s->bpm = bpm; }
            if (len >= 6) s->flags = rd_be32(p + 2);
            if (len >= 7 && p[6] < 100) s->bpm_frac = p[6];
            if (len >= 11) { s->echo_type = p[7] <= 3 ? p[7] : 0; s->echo_depth = p[8]; s->echo_ms = rd_be16(p + 9); }
            if (len >= 13) { int g = rd_be16(p + 11); s->mix_gain = (uint16_t)(g < 1 ? 1 : g > 800 ? 800 : g); }
            if (len >= 14) { int v = (int8_t)p[13]; s->med_sep = (int8_t)(v < -4 ? -4 : v > 4 ? 4 : v); }
            if (len >= 16) { s->echo_level = p[14]; s->echo_fb = (int8_t)p[15]; }
            if (len >= 32) {
                int k;
                memcpy(s->echo_fir, p + 16, 8);
                for (k = 0; k < 64; k++) s->track[k].no_echo = (p[24 + k / 8] >> (k % 8)) & 1;
            }
    } else return 0;
    *pblk = nblk;
    return 1;
}

#define ERR(...) do { if (err) snprintf(err, (size_t)errlen, __VA_ARGS__); goto fail; } while (0)

int ilmd_load_mem(Song *s, const uint8_t *d, uint32_t size, char *err, int errlen)
{
    uint32_t pos = 12, end;
    int i, nblk = 0, got_song = 0, r;
    if (!ilmd_probe(d, size)) { if (err) snprintf(err, (size_t)errlen, "Not an IlaMED song"); return 0; }
    end = 8 + rd_be32(d + 4);
    if (end > size) end = size;
    song_clear(s);
    /* song_clear created block 0: drop it, blocks come from the file */
    block_free(s->blocks[0]); s->blocks[0] = NULL; s->num_blocks = 0;

    while (pos + 8 <= end) {
        const uint8_t *id = d + pos;
        uint32_t len = rd_be32(d + pos + 4);
        const uint8_t *p = d + pos + 8;
        if (pos + 8 + len > end) ERR("Truncated chunk %.4s", id);
        if (!memcmp(id, "VERS", 4)) {
            if (len >= 2 && rd_be16(p) > ILMD_VERSION) ERR("File needs a newer IlaMED (format %d)", rd_be16(p));
        } else if ((r = song_chunk(s, id, p, len, &nblk, &got_song, err, errlen)) != 0) {
            if (r < 0) goto fail;
        } else if (!memcmp(id, "SBSG", 4)) {              /* a further song: its chunks, read into the live fields */
            static SubSong keep;
            SubSong *u;
            uint32_t q = 0;
            int nb = 0, got = 0, rr = 1, nt;
            song_fields_park(s, &keep);
            while (q + 8 <= len && rr >= 0) {
                uint32_t l2 = rd_be32(p + q + 4);
                if (q + 8 + l2 > len) { rr = -1; break; }
                rr = song_chunk(s, p + q, p + q + 8, l2, &nb, &got, err, errlen);
                q += 8 + l2 + (l2 & 1);
            }
            nt = s->tracks;
            if (rr >= 0 && (!got || !s->num_blocks || !song_set_tracks(s, nt))) { rr = -1; if (err) snprintf(err, (size_t)errlen, "Bad song in the project"); }
            if (rr >= 0) full_width(s);
            u = rr >= 0 ? (SubSong *)malloc(sizeof *u) : NULL;
            if (rr >= 0 && !u) { rr = -1; if (err) snprintf(err, (size_t)errlen, "Out of memory"); }
            if (rr >= 0) {
                for (i = 0; i < s->seq_len; i++) if (s->seq[i] >= s->num_blocks) s->seq[i] = 0;
                if (!s->seq_len) { s->seq_len = 1; s->seq[0] = 0; }
                song_fields_park(s, u);
            } else {
                for (i = 0; i < s->num_blocks; i++) block_free(s->blocks[i]);
                s->num_blocks = 0;
            }
            song_fields_restore(s, &keep);
            if (rr < 0) goto fail;
            if (song_adopt_parked(s, u) < 0) { { for (i = 0; i < u->num_blocks; i++) block_free(u->blocks[i]); free(u); } goto fail; }
        } else if (!memcmp(id, "INST", 4)) {
            Instrument *in;
            uint32_t slen, off;
            int idx;
            if (len < 75) ERR("Bad instrument");
            idx = p[0];
            if (idx < 1 || idx > MAX_INSTR) ERR("Bad instrument index");
            in = &s->instr[idx];
            instr_clear(in);
            in->type = (InstType)p[1];
            memcpy(in->name, p + 2, 39); in->name[39] = 0;
            in->volume = p[42]; in->transpose = (int8_t)p[43]; in->finetune = (int8_t)p[44];
            in->hold = p[45]; in->decay = p[46]; in->chip_note = p[47];
            in->chip_hold_ms = rd_be16(p + 48); in->chip_rel_ms = rd_be16(p + 50);
            in->smp.base_rate = rd_be32(p + 52);
            in->smp.loop_start = rd_be32(p + 56);
            in->smp.loop_len = rd_be32(p + 60);
            slen = rd_be32(p + 64);
            in->smp.bits = p[68];
            in->chip_dirty = p[69];
            off = 71;
            if (p[70]) {
                if (len < off + CHIPPATCH_SER_SIZE || !chippatch_deserialize(&in->patch, p + off, CHIPPATCH_SER_SIZE)) ERR("Bad chip patch");
                off += CHIPPATCH_SER_SIZE;
            }
            if (len < off + slen * 2) ERR("Truncated sample");
            if (slen) {
                uint32_t k;
                in->smp.data = (int16_t *)malloc(slen * 2);
                if (!in->smp.data) ERR("Out of memory");
                for (k = 0; k < slen; k++) in->smp.data[k] = (int16_t)rd_be16(p + off + k * 2);
                in->smp.length = slen;
            }
            if (in->smp.loop_start + in->smp.loop_len > in->smp.length) in->smp.loop_start = in->smp.loop_len = 0;
            off += slen * 2;
            if (len >= off + 4 && p[off] >= 1 && p[off] <= 16) {
                in->midi_ch = p[off]; in->midi_preset = rd_be16(p + off + 1); in->midi_flags = p[off + 3];
            }
        } else if (!memcmp(id, "ICRT", 4)) {
            if (len >= 5 && p[0] >= 1) {
                uint32_t r = rd_be32(p + 1);
                s->instr[p[0]].chip_rate = r >= 4000 && r <= 96000 ? r : 0;
            }
        } else if (!memcmp(id, "ISTP", 4)) {
            if (len >= 2 && p[0] >= 1) s->instr[p[0]].steps = p[1] & 1;
        } else if (!memcmp(id, "IWAV", 4)) {
            if (len >= 8 && p[0] >= 1) {
                Instrument *in = &s->instr[p[0]];
                in->wave_first = rd_be32(p + 1); in->wave_step = rd_be16(p + 5); in->wave_wait = p[7];
            }
        } else if (!memcmp(id, "MSYN", 4)) {
            Instrument *in;
            if (len < 1 || p[0] < 1) ERR("Bad MSYN chunk");
            in = &s->instr[p[0]];
            medsynth_free(in->synth);
            in->synth = medsynth_load(p + 1, len - 1, in->hold, in->decay);
            if (!in->synth) ERR("Bad synth instrument %d", p[0]);
        } else if (!memcmp(id, "MIDI", 4)) {
            uint32_t q = 47;
            int n, k;
            if (len < 47) ERR("Bad MIDI chunk");
            for (k = 0; k < 15; k++) {
                s->midi_ctl[k].type = p[k * 3] <= MIDICTL_NRPN_LSB ? p[k * 3] : 0;
                s->midi_ctl[k].num = (uint16_t)(rd_be16(p + k * 3 + 1) & 0x3FFF);
            }
            n = rd_be16(p + 45);
            if (n > MIDI_MSG_MAX) ERR("Bad MIDI chunk");
            song_free_midi_msgs(s);
            if (n) {
                s->midi_msg = (MidiMsg *)calloc((size_t)n, sizeof(MidiMsg));
                if (!s->midi_msg) ERR("Out of memory");
            }
            for (k = 0; k < n; k++) {
                MidiMsg *m = &s->midi_msg[k];
                uint32_t ml;
                if (q + 28 > len) ERR("Bad MIDI chunk");
                memcpy(m->name, p + q, 23); m->name[23] = 0;
                ml = rd_be32(p + q + 24);
                q += 28;
                if (ml > len - q) ERR("Bad MIDI chunk");
                if (ml) {
                    m->data = (uint8_t *)malloc(ml);
                    if (!m->data) ERR("Out of memory");
                    memcpy(m->data, p + q, ml);
                    m->len = ml;
                }
                q += ml;
                s->midi_nmsg = k + 1;
            }
        } else if (!memcmp(id, "ISRC", 4)) {
            if (len >= 4 + 24 + 39 && p[0] >= 1) {
                InstrSrc *q = &s->instr[p[0]].src;
                q->vgm = p[1]; q->chip = p[2]; q->inst = p[3];
                q->start = rd_be32(p + 4); q->end = rd_be32(p + 8); q->loop = rd_be32(p + 12); q->param = rd_be32(p + 16);
                q->rate_mhz = rd_be32(p + 20); q->cur_rate = rd_be32(p + 24);
                memcpy(q->regs, p + 28, sizeof q->regs);
            }
        } else if (!memcmp(id, "VSRC", 4)) {
            if (len >= 12 && p[0] < MAX_VSRC) {
                VgmSource *v = &s->vsrc[p[0]];
                uint32_t pl = rd_be16(p + 10);
                if (len >= 12 + pl) {
                    free(v->data); memset(v, 0, sizeof *v);
                    v->size = rd_be32(p + 2); v->crc = rd_be32(p + 6);
                    memcpy(v->path, p + 12, pl < sizeof v->path ? pl : sizeof v->path - 1);
                    if ((p[1] & 1) && len >= 12 + pl + v->size) {
                        v->data = (uint8_t *)malloc(v->size ? v->size : 1);
                        if (!v->data) ERR("Out of memory");
                        memcpy(v->data, p + 12 + pl, v->size);
                    }
                    if (p[0] >= s->nvsrc) s->nvsrc = p[0] + 1;
                }
            }
        } else if (!memcmp(id, "VGMD", 4)) {
            free(s->vgm_data);
            s->vgm_data = (uint8_t *)malloc(len ? len : 1);
            if (!s->vgm_data) ERR("Out of memory");
            memcpy(s->vgm_data, p, len);
            s->vgm_size = len;
        }
        pos += 8 + len + (len & 1);
    }
    if (!got_song || !s->num_blocks) ERR("Missing song or blocks");
    { int nt = s->tracks; if (!song_set_tracks(s, nt)) ERR("Out of memory"); }
    full_width(s);
    for (i = 0; i < s->seq_len; i++) if (s->seq[i] >= s->num_blocks) s->seq[i] = 0;
    if (!s->seq_len) { s->seq_len = 1; s->seq[0] = 0; }
    song_check_sources(s);
    return 1;
fail:
    if (!s->num_blocks) song_clear(s);
    return 0;
}

int ilmd_save(const Song *s, const char *path)
{
    IlaBuf b;
    int ok;
    if (!ilmd_save_mem(s, &b)) return 0;
    ok = ila_save_file(path, b.data, b.size);
    buf_free(&b);
    return ok;
}

int ilmd_load(Song *s, const char *path, char *err, int errlen)
{
    uint32_t size;
    uint8_t *d = ila_load_file(path, &size);
    int ok;
    if (!d) { if (err) snprintf(err, (size_t)errlen, "Cannot read file"); return 0; }
    ok = ilmd_load_mem(s, d, size, err, errlen);
    free(d);
    return ok;
}
