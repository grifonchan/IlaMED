/* IlaMED - MOD import/export. License: GPL-2.0-or-later */
#include "fmt_mod.h"
#include "ila_math.h"
#include "resample.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>


static void warn(ModWarnings *w, const char *fmt, ...)
{
    va_list ap;
    int i;
    char tmp[96];
    if (!w) return;
    va_start(ap, fmt);
    vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    for (i = 0; i < w->count; i++) if (!strcmp(w->msg[i], tmp)) return;
    if (w->count < MODEXP_MAX_WARN) strcpy(w->msg[w->count++], tmp);
}

/* ================================================================== */
/* Import                                                              */
/* ================================================================== */
static int mod_channels(const uint8_t *tag)
{
    if (!memcmp(tag, "M.K.", 4) || !memcmp(tag, "M!K!", 4) || !memcmp(tag, "FLT4", 4) || !memcmp(tag, "4CHN", 4)) return 4;
    if (!memcmp(tag, "8CHN", 4) || !memcmp(tag, "CD81", 4) || !memcmp(tag, "OKTA", 4) || !memcmp(tag, "OCTA", 4)) return 8;
    if (tag[0] >= '1' && tag[0] <= '9' && !memcmp(tag + 1, "CHN", 3)) return tag[0] - '0';
    if (tag[0] >= '1' && tag[0] <= '3' && tag[1] >= '0' && tag[1] <= '9' && tag[2] == 'C' && (tag[3] == 'H' || tag[3] == 'N')) {
        int n = (tag[0] - '0') * 10 + tag[1] - '0';
        return n <= 32 ? n : 0;
    }
    return 0;
}

int mod_probe(const uint8_t *d, uint32_t size)
{
    return size >= 1084 && mod_channels(d + 1080) > 0;
}

static int period_to_note(int per)
{
    int i, best = 0, bd = 100000;
    if (!per) return 0;
    for (i = 0; i < 36; i++) {
        int dd = per > pt_periods[0][i] ? per - pt_periods[0][i] : pt_periods[0][i] - per;
        if (dd < bd) { bd = dd; best = i; }
    }
    return best + 1;
}

static void pt_to_med(int fx, int par, uint8_t *cmd, uint8_t *arg)
{
    *cmd = 0; *arg = 0;
    switch (fx) {
    case 0x0: if (par) { *cmd = 0x00; *arg = (uint8_t)par; } break;
    case 0x1: case 0x2: case 0x3: case 0x4: case 0x5: case 0x6: case 0x7:
        *cmd = (uint8_t)fx; *arg = (uint8_t)par; break;
    case 0x9: *cmd = 0x19; *arg = (uint8_t)par; break;
    case 0xA: *cmd = 0x0A; *arg = (uint8_t)par; break;
    case 0xB: *cmd = 0x0B; *arg = (uint8_t)par; break;
    case 0xC: *cmd = 0x0C; *arg = (uint8_t)(par > 64 ? 64 : par); break;
    case 0xD: *cmd = 0x1D; *arg = (uint8_t)((par >> 4) * 10 + (par & 15)); break;
    case 0xE: {
        int x = par >> 4, y = par & 15;
        switch (x) {
        case 0x0: *cmd = 0x0F; *arg = y & 1 ? 0xF8 : 0xF9; break;           /* the Amiga's filter: E01 off, E00 on */
        case 0x3: case 0x4: case 0x7: case 0xF: *cmd = 0x23; *arg = (uint8_t)par; break;   /* glissando, waveforms, invert loop */
        case 0x1: *cmd = 0x11; *arg = (uint8_t)y; break;
        case 0x2: *cmd = 0x12; *arg = (uint8_t)y; break;
        case 0x5: *cmd = 0x15; *arg = (uint8_t)(y > 7 ? y - 16 : y); break;
        case 0x6: *cmd = 0x16; *arg = (uint8_t)y; break;
        case 0x9: *cmd = 0x1F; *arg = (uint8_t)y; break;
        case 0xA: *cmd = 0x1A; *arg = (uint8_t)y; break;
        case 0xB: *cmd = 0x1B; *arg = (uint8_t)y; break;
        case 0xC: *cmd = 0x18; *arg = (uint8_t)y; break;
        case 0xD: *cmd = 0x1F; *arg = (uint8_t)(y << 4); break;
        case 0xE: *cmd = 0x1E; *arg = (uint8_t)y; break;
        }
        break;
    }
    case 0xF:
        if (par == 0) { *cmd = 0x0F; *arg = 0xFE; break; }               /* F00: PT stops the song */
        if (par < 0x20) { *cmd = 0x09; *arg = (uint8_t)par; }
        else if (par > 0xF0) { *cmd = 0x2B; *arg = (uint8_t)(par - 240); }   /* 0FF1-FF are special in MED */
        else { *cmd = 0x0F; *arg = (uint8_t)par; }
        break;
    }
}

/* The songs of a multi-song MOD (the ILMS trailer, see the export): the whole thing was read as one song, now each song
 * gets its own blocks (copies of the patterns it plays), its own sequence and its name. Instruments stay shared. */
static void split_songs(Song *s, const uint8_t *t, uint32_t tlen, int n, int songlen)
{
    enum { REC = 29 };
    static SubSong whole;
    SubSong *made[MAX_SONGS];
    int k, i, nm = 0;
    if (n < 2 || n > MAX_SONGS || tlen < (uint32_t)n * REC) return;
    song_fields_park(s, &whole);
    for (k = 0; k < n; k++) {
        const uint8_t *rec = t + k * REC;
        int from = rd_be16(rec), cnt = rd_be16(rec + 2), tracks = rec[4], q, r, c, nb = 0;
        static int map[256];
        SubSong *u = (SubSong *)malloc(sizeof *u);
        if (!u) break;
        song_fields_restore(s, &whole);                   /* the whole song's settings as a start (name, tempo, tracks) */
        s->num_blocks = 0; memset(s->blocks, 0, sizeof s->blocks);
        s->seq_len = 0;
        if (from < 0 || from >= songlen || cnt < 1) cnt = 0;
        if (from + cnt > songlen) cnt = songlen - from;
        memset(map, -1, sizeof map);
        for (q = 0; q < cnt; q++) {
            int pi = whole.seq[from + q];
            Block *src = whole.blocks[pi], *cp;
            if (map[pi] < 0) {
                cp = block_new(src->rows, src->tracks);
                if (!cp) break;
                memcpy(cp->cells, src->cells, (size_t)src->rows * src->tracks * sizeof(Cell));
                for (r = 0; r < cp->rows; r++)
                    for (c = 0; c < cp->tracks; c++) {
                        Cell *ce = block_cell(cp, r, c);
                        if (ce->cmd == 0x0B) ce->arg = (uint8_t)(ce->arg >= from ? ce->arg - from : 0);
                        if (ce->cmd2 == 0x0B) ce->arg2 = (uint8_t)(ce->arg2 >= from ? ce->arg2 - from : 0);
                    }
                map[pi] = nb;
                s->blocks[nb++] = cp;
            }
            s->seq[s->seq_len++] = (uint16_t)map[pi];
        }
        if (cnt > 0 && nb) {          /* the loop-back that closes the song in the file (Bxx to its own start) is not part of the song */
            Block *lb = s->blocks[s->seq[s->seq_len - 1]];
            for (c = 0; c < lb->tracks; c++) {
                Cell *ce = block_cell(lb, lb->rows - 1, c);
                if (ce->cmd == 0x0B && ce->arg == 0) ce->cmd = ce->arg = 0;
                if (ce->cmd2 == 0x0B && ce->arg2 == 0) ce->cmd2 = ce->arg2 = 0;
            }
        }
        if (!nb) { s->blocks[0] = block_new(64, whole.tracks); nb = s->blocks[0] ? 1 : 0; s->seq[0] = 0; s->seq_len = 1; }
        s->num_blocks = nb;
        if (tracks > whole.tracks) tracks = whole.tracks;
        if (tracks >= 1 && tracks <= MAX_TRACKS) song_set_tracks(s, tracks);
        memcpy(s->name, rec + 5, 23); s->name[23] = 0;
        song_fields_park(s, u);
        made[nm++] = u;
    }
    for (i = 0; i < whole.num_blocks; i++) block_free(whole.blocks[i]);
    if (!nm) { song_fields_restore(s, &whole); return; }
    song_fields_restore(s, made[0]);
    free(made[0]);
    for (k = 1; k < nm; k++) song_adopt_parked(s, made[k]);
}

/* The usual multi-song MOD (game players start a song at an order position): every song ends with a Bxx that jumps back
 * to the position where that song starts. Found that way, the songs are split like the ones of the ILMS trailer. */
static int loop_songs(const Song *s, uint8_t *tr)
{
    int p, from = 0, n = 0, t, r;
    for (p = 0; p < s->seq_len; p++) {
        const Block *b = s->blocks[s->seq[p]];
        int hit = 0;
        for (r = 0; r < b->rows && !hit; r++)
            for (t = 0; t < b->tracks; t++) {
                const Cell *ce = block_cell((Block *)b, r, t);
                if ((ce->cmd == 0x0B && ce->arg == from) || (ce->cmd2 == 0x0B && ce->arg2 == from)) hit = 1;
            }
        if (hit && p + 1 < s->seq_len && n < MAX_SONGS - 1) {
            uint8_t *rec = tr + 6 + n * 29;
            rec[0] = (uint8_t)(from >> 8); rec[1] = (uint8_t)from; rec[2] = (uint8_t)((p + 1 - from) >> 8); rec[3] = (uint8_t)(p + 1 - from);
            rec[4] = (uint8_t)s->tracks;
            snprintf((char *)rec + 5, 24, n ? "%.18s %d" : "%.20s", s->name, n + 1);
            n++;
            from = p + 1;
        }
    }
    if (n) {
        uint8_t *rec = tr + 6 + n * 29;
        rec[0] = (uint8_t)(from >> 8); rec[1] = (uint8_t)from; rec[2] = (uint8_t)((s->seq_len - from) >> 8); rec[3] = (uint8_t)(s->seq_len - from);
        rec[4] = (uint8_t)s->tracks;
        snprintf((char *)rec + 5, 24, "%.18s %d", s->name, n + 1);
        n++;
    }
    return n;
}

int mod_import_mem(Song *s, const uint8_t *d, uint32_t size, char *err, int errlen)
{
    int ch, npat = 0, i, songlen, p, r, c;
    uint32_t pos;
    if (!mod_probe(d, size)) { if (err) snprintf(err, (size_t)errlen, "Not a MOD file"); return 0; }
    ch = mod_channels(d + 1080);
    songlen = d[950];
    if (songlen < 1 || songlen > 128) songlen = 1;
    for (i = 0; i < 128; i++) if (d[952 + i] + 1 > npat) npat = d[952 + i] + 1;
    if (1084 + (uint32_t)npat * 64 * ch * 4 > size) { if (err) snprintf(err, (size_t)errlen, "Truncated MOD"); return 0; }

    song_clear(s);
    block_free(s->blocks[0]); s->blocks[0] = NULL; s->num_blocks = 0;
    memcpy(s->name, d, 20); s->name[20] = 0;
    s->tracks = ch;
    s->bpm = 125; s->tpl = 6;
    s->flags |= SONGF_PT_SWAP | (ch == 4 ? SONGF_PT_START : 0);
    for (i = 0; i < MAX_TRACKS; i++) s->track[i].pan = (int8_t)(((i & 3) == 0 || (i & 3) == 3) ? -16 : 16);

    for (p = 0; p < npat; p++) {
        int bi = song_add_block(s, 64);
        Block *b;
        if (bi < 0) { if (err) snprintf(err, (size_t)errlen, "Out of memory"); return 0; }
        b = s->blocks[bi];
        for (r = 0; r < 64; r++)
            for (c = 0; c < ch; c++) {
                const uint8_t *e = d + 1084 + ((p * 64 + r) * ch + c) * 4;
                Cell *ce = block_cell(b, r, c);
                int per = ((e[0] & 15) << 8) | e[1];
                ce->instr = (uint8_t)((e[0] & 0xf0) | (e[2] >> 4));
                ce->note = (uint8_t)period_to_note(per);
                pt_to_med(e[2] & 15, e[3], &ce->cmd, &ce->arg);
                /* 8xx pans in multichannel modules (00..FF); in 4 channel ones it is often something else */
                if (ch > 4 && (e[2] & 15) == 8) { ce->cmd = 0x2E; ce->arg = (uint8_t)(int8_t)((e[3] * 32 + 127) / 255 - 16); }
            }
    }
    s->seq_len = songlen;
    for (i = 0; i < songlen; i++) s->seq[i] = d[952 + i];

    pos = 1084 + (uint32_t)npat * 64 * ch * 4;
    for (i = 0; i < 31; i++) {
        const uint8_t *h = d + 20 + i * 30;
        uint32_t len = (uint32_t)rd_be16(h + 22) * 2, ls = (uint32_t)rd_be16(h + 26) * 2, ll = (uint32_t)rd_be16(h + 28) * 2, k;
        Instrument *in = &s->instr[i + 1];
        int ft = h[24] & 15;
        memcpy(in->name, h, 22); in->name[22] = 0;
        in->volume = h[25] > 64 ? 64 : h[25];
        in->finetune = (int8_t)(ft > 7 ? ft - 16 : ft);
        if (!len) continue;
        if (pos + len > size) len = pos < size ? size - pos : 0;
        if (!len) break;
        in->type = INST_SAMPLE;
        in->smp.data = (int16_t *)malloc(len * 2);
        if (!in->smp.data) break;
        for (k = 0; k < len; k++) in->smp.data[k] = (int16_t)((int8_t)d[pos + k] * 256);
        in->smp.length = len;
        in->smp.bits = 8;
        in->smp.base_rate = 8287;
        if (ll > 2 && ls + ll > len) {      /* a loop that does not fit: its start in bytes (old Soundtracker modules), or a few bytes too long */
            if (ls / 2 + ll <= len) ls /= 2;
            else if (ls < len) ll = len - ls;
        }
        if (ll > 2 && ls + ll <= len) {
            in->smp.loop_start = ls; in->smp.loop_len = ll;
            /* PT: with loop start 0 the whole sample plays once, then [0, len) loops.
             * Same result here: append the loop after the sample and loop that copy. */
            if (ls == 0 && ll < len) {
                int16_t *nd = (int16_t *)realloc(in->smp.data, (len + ll) * 2);
                if (nd) {
                    memcpy(nd + len, nd, ll * 2);
                    in->smp.data = nd;
                    in->smp.length = len + ll;
                    in->smp.loop_start = len;
                }
            }
        }
        pos += (uint32_t)rd_be16(h + 22) * 2;
    }
    if (pos + 6 <= size && !memcmp(d + pos, "ILMS", 4) && d[pos + 4] == 1) split_songs(s, d + pos + 6, size - pos - 6, d[pos + 5], songlen);
    else {
        static uint8_t tr[6 + MAX_SONGS * 29];
        int n = loop_songs(s, tr);
        if (n >= 2) split_songs(s, tr + 6, (uint32_t)n * 29, n, songlen);
    }
    return 1;
}

int mod_import(Song *s, const char *path, char *err, int errlen)
{
    uint32_t size;
    uint8_t *d = ila_load_file(path, &size);
    int ok;
    if (!d) { if (err) snprintf(err, (size_t)errlen, "Cannot read file"); return 0; }
    ok = mod_import_mem(s, d, size, err, errlen);
    free(d);
    return ok;
}

/* ================================================================== */
/* Export                                                              */
/* ================================================================== */
int modexp_channels(const Song *s, const ModExportOpts *o)
{
    int n;
    if (o->format != MODEXP_8CHN) return 4;
    n = (s->tracks + 1) & ~1;            /* trackers expect an even count */
    if (n < 4) n = 4;
    if (n > MODEXP_MAX_CH) n = MODEXP_MAX_CH;
    return n;
}

const char *modexp_tag(const Song *s, const ModExportOpts *o)
{
    static char tag[5];
    int n = modexp_channels(s, o);
    if (o->format != MODEXP_8CHN) return "M.K.";
    if (n < 10) snprintf(tag, sizeof(tag), "%dCHN", n);
    else snprintf(tag, sizeof(tag), "%dCH", n);
    return tag;
}

void modexp_default_opts(ModExportOpts *o, const Song *s)
{
    int i;
    memset(o, 0, sizeof(*o));
    o->format = s->tracks > 4 ? MODEXP_8CHN : MODEXP_MK4;
    for (i = 0; i < 4; i++) o->track_map[i] = i < s->tracks ? i : -1;
    o->dither = 1;
    o->chip_render_rate = 16574;   /* PT C-3 */
}

/* returns 0 if the effect cannot be represented */
static int med_to_pt(int cmd, int arg, int *fx, int *par)
{
    *fx = 0; *par = 0;
    switch (cmd) {
    case 0x00: *fx = 0; *par = arg; return 1;
    case 0x01: case 0x02: case 0x03: case 0x04: case 0x05: case 0x06: case 0x07:
        *fx = cmd; *par = arg; return 1;
    case 0x14: {                     /* fine vibrato: a quarter of the depth */
        int dep = arg & 15;
        *fx = 4; *par = (arg & 0xF0) | (dep ? (dep / 4 ? dep / 4 : 1) : 0);
        return 1;
    }
    case 0x09: if (!arg) return 1;   /* 09 00 does nothing: no effect */
        *fx = 0xF; *par = arg > 31 ? 31 : arg; return 1;
    case 0x0A: case 0x0D: *fx = 0xA; *par = arg; return 1;
    case 0x0B: *fx = 0xB; *par = arg; return 1;
    case 0x0C: *fx = 0xC; *par = arg > 64 ? 64 : arg; return 1;
    case 0x0F:
        if (arg == 0) { *fx = 0xD; *par = 0; return 1; }
        if (arg >= 0x20 && arg <= 0xF0) { *fx = 0xF; *par = arg; return 1; }
        if (arg == 0xFF) { *fx = 0xC; *par = 0; return 1; }
        if (arg == 0xF1) { *fx = 0xE; *par = 0x93; return 1; }   /* = 1F03 */
        if (arg == 0xF2) { *fx = 0xE; *par = 0xD3; return 1; }   /* = 1F30 */
        if (arg == 0xF3) { *fx = 0xE; *par = 0x92; return 1; }   /* = 1F02 */
        if (arg == 0xFD) { *fx = 0x3; *par = 0xFF; return 1; }   /* set pitch: fastest toneporta */
        if (arg == 0xF8 || arg == 0xF9) { *fx = 0xE; *par = arg == 0xF8; return 1; }   /* filter off, on */
        return 0;
    case 0x11: *fx = 0xE; *par = 0x10 | (arg > 15 ? 15 : arg); return 1;
    case 0x12: *fx = 0xE; *par = 0x20 | (arg > 15 ? 15 : arg); return 1;
    case 0x15: *fx = 0xE; *par = 0x50 | (((int8_t)arg) & 0x0F); return 1;   /* finetune -8..7 -> E5x (PT nibble) */
    case 0x16: *fx = 0xE; *par = 0x60 | (arg > 15 ? 15 : arg); return 1;
    case 0x18: *fx = 0xE; *par = 0xC0 | (arg > 15 ? 15 : arg); return 1;
    case 0x19: *fx = 0x9; *par = arg; return 1;
    case 0x1A: *fx = 0xE; *par = 0xA0 | (arg > 15 ? 15 : arg); return 1;
    case 0x1B: *fx = 0xE; *par = 0xB0 | (arg > 15 ? 15 : arg); return 1;
    case 0x1D: *fx = 0xD; *par = ((arg / 10) << 4) | (arg % 10); return 1;
    case 0x1E: *fx = 0xE; *par = 0xE0 | (arg > 15 ? 15 : arg); return 1;
    case 0x1F:
        if (arg >> 4) { *fx = 0xE; *par = 0xD0 | (arg >> 4); return 1; }
        *fx = 0xE; *par = 0x90 | (arg & 15); return 1;
    case 0x23:
        if (arg >> 4 != 3 && arg >> 4 != 4 && arg >> 4 != 7 && arg >> 4 != 15) return 0;
        *fx = 0xE; *par = arg; return 1;
    case 0x2B: *fx = 0xF; *par = arg > 15 ? 0xFF : 240 + arg; return 1;      /* above 255 BPM: as fast as PT goes */
    case 0x2C: {                                      /* OctaMED SPD tempo */
        int bpm = (arg * 1000 + 132) / 264;
        if (arg < 8) return 0;
        *fx = 0xF; *par = bpm > 255 ? 255 : bpm < 32 ? 32 : bpm; return 1;
    }
    case 0x2D:                                        /* OctaMED 8-channel tempo: the nearest whole BPM */
        if (!arg) return 0;
        *fx = 0xF; *par = (int)(1953.125 / (10 + (arg > 10 ? 10 : arg)) + 0.5); return 1;
    case 0x2E: {                                      /* pan -16..16 -> 8xx 00..FF (not in original PT) */
        int pn = (int8_t)arg;
        if (pn < -16) pn = -16;
        if (pn > 16) pn = 16;
        *fx = 0x8; *par = (pn + 16) * 255 / 32; return 1;
    }
    }
    return 0;
}

typedef struct { uint8_t e[4]; int has_fx; } ModCell;

/* period of PT note n (1 = C-1) detuned by ft eighths of a semitone */
static double fine_period(int n, int ft) { return 856.0 * ila_exp2(-((n - 1) * 8 + ft) / 96.0); }

static int clamp_ft(int ft) { return ft < -8 ? -8 : ft > 7 ? 7 : ft; }

/* largest pitch change, in period units, made by fine slides before the note
 * is played again instead */
#define SLIDE_MAX 60

/* A ProTracker sample slot: one instrument, or a "composite" of several
 * non-looping instruments laid end to end (each start 256-byte aligned and
 * reachable with 9xx), the last one possibly looping. */
#define SLOT_MAX_MEM 64
typedef struct {
    int      n;
    int      mem[SLOT_MAX_MEM];   /* song instrument numbers */
    uint32_t off[SLOT_MAX_MEM];   /* byte offset of each member */
    uint32_t len;                 /* total bytes */
} ModSlot;

static uint32_t align256(uint32_t v) { return (v + 255) & ~255u; }

/* can 'add' (length len) join slot sl? members sorted by length, the
 * longest last: every start but the last must be <= 0xFF00 (9xx range)
 * and the whole sample <= 131070 bytes */
static int slot_try(const ModSlot *sl, const uint32_t *elen, int add, uint32_t *offs_out, int *order_out)
{
    int ord[SLOT_MAX_MEM + 1], n = sl->n + 1, i, j;
    uint32_t pos = 0;
    if (n > SLOT_MAX_MEM) return 0;
    for (i = 0; i < sl->n; i++) ord[i] = sl->mem[i];
    ord[sl->n] = add;
    for (i = 1; i < n; i++) { int v = ord[i]; j = i - 1; while (j >= 0 && elen[ord[j]] > elen[v]) { ord[j + 1] = ord[j]; j--; } ord[j + 1] = v; }
    for (i = 0; i < n; i++) {
        if (pos > 0xFF00) return 0;
        if (offs_out) offs_out[i] = pos;
        if (order_out) order_out[i] = ord[i];
        pos = i + 1 < n ? align256(pos + elen[ord[i]] + 2) : pos + elen[ord[i]];
    }
    return pos <= 131070;
}

/* where each sequence position of the song just exported starts in the MOD's order list (set by export_song) */
static int mod_seq_pos[MAX_SEQ + 1];

static int export_song(Song *s, const ModExportOpts *o, IlaBuf *b, ModWarnings *w)
{
    uint32_t sample_budget = 0;
    int nch = modexp_channels(s, o);
    static int smap[MAX_INSTR + 1];      /* song instr -> mod slot 1..31, -1 dropped */
    static uint32_t moff[MAX_INSTR + 1]; /* member byte offset inside its slot */
    static int shift[MAX_INSTR + 1], oct[MAX_INSTR + 1], used[MAX_INSTR + 1];
    static int16_t *edata[MAX_INSTR + 1];
    static uint32_t elen[MAX_INSTR + 1], els[MAX_INSTR + 1], ell[MAX_INSTR + 1];
    ModSlot slot[32];
    int nslot = 0, nused = 0, composite = 0;
    int i, c, r, npat = 0, nord = 0, seqi;
    int blk_first_pat[MAX_BLOCKS], blk_npat[MAX_BLOCKS];
    ModCell *pats = NULL;
    uint8_t orders[128];
    int dropped_fx = 0, dropped_notes = 0, dropped_vol = 0, tempo_placed = 0, unstopped = 0;
    int replayed = 0;
    static int rem[MAX_INSTR + 1], maxvol[MAX_INSTR + 1];
    static double dgain[MAX_INSTR + 1], vgain[MAX_INSTR + 1];
    static uint8_t start_in[MAX_BLOCKS][MODEXP_MAX_CH];
    static uint8_t seen[MAX_BLOCKS], target_blk[MAX_BLOCKS];
    int nojump = 0;

    buf_init(b);
    memset(smap, 0, sizeof(smap));
    memset(moff, 0, sizeof(moff));
    memset(used, 0, sizeof(used));
    memset(edata, 0, sizeof(edata));
    memset(slot, 0, sizeof(slot));
    memset(orders, 0, sizeof(orders));

    if (o->format == MODEXP_MK4 && s->tracks > 4) {
        int kept = 0;
        for (c = 0; c < 4; c++) if (o->track_map[c] >= 0) kept++;
        warn(w, "M.K.: %d of %d tracks exported", kept, s->tracks);
    }
    if (o->format == MODEXP_8CHN) if (s->bpm > 255) warn(w, "Tempo %d BPM: ProTracker stops at 255", s->bpm);
    if (o->format == MODEXP_8CHN || nch != 4) warn(w, "%s: original ProTracker cannot load it", modexp_tag(s, o));
    if (o->format == MODEXP_8CHN && s->tracks > MODEXP_MAX_CH) warn(w, "Only tracks 1-%d exported (of %d)", MODEXP_MAX_CH, s->tracks);

    /* ---- instruments actually used (on exported tracks), in order ---- */
    for (seqi = 0; seqi < s->seq_len; seqi++) {
        Block *bl = s->blocks[s->seq[seqi]];
        for (r = 0; r < bl->rows; r++)
            for (c = 0; c < nch; c++) {
                int tr = o->format == MODEXP_MK4 ? o->track_map[c] : c, in;
                if (tr < 0 || tr >= s->tracks) continue;
                in = block_cell(bl, r, tr)->instr;
                if (in && !used[in] && s->instr[in].type != INST_EMPTY) used[in] = ++nused;
            }
    }

    /* ---- per-instrument pitch shift (base rate + transpose + finetune) ---- */
    for (i = 1; i <= MAX_INSTR; i++) {
        Instrument *in = &s->instr[i];
        double semis;
        int t8;
        if (!used[i]) continue;
        if (in->type == INST_CHIP) {
            if (in->chip_dirty || !in->smp.data) instr_render_chip(in, o->chip_render_rate, 1);
            warn(w, "Chip instruments rendered to 8-bit samples");
        }
        semis = 12.0 * ila_log2((double)(in->smp.base_rate ? in->smp.base_rate : 8287) / 8287.0) + in->transpose + in->finetune / 8.0;
        t8 = (int)(semis * 8.0 + (semis >= 0 ? 0.5 : -0.5));
        shift[i] = (t8 >= 0 ? (t8 + 4) : (t8 - 3)) / 8;
        rem[i] = t8 - shift[i] * 8;
        if (in->smp.bits == 16 || in->type == INST_CHIP) warn(w, "16-bit samples converted to 8-bit");
    }

    /* ---- the instrument in effect on each channel when a block starts, and the
     * loudest volume each instrument is played at ---- */
    memset(start_in, 0, sizeof(start_in));
    memset(seen, 0, sizeof(seen));
    for (i = 1; i <= MAX_INSTR; i++) maxvol[i] = used[i] ? s->instr[i].volume : 0;
    {
        int last[MAX_TRACKS];
        memset(last, 0, sizeof(last));
        for (seqi = 0; seqi < s->seq_len; seqi++) {
            Block *bl = s->blocks[s->seq[seqi]];
            if (!seen[s->seq[seqi]]) {
                seen[s->seq[seqi]] = 1;
                for (c = 0; c < nch; c++) {
                    int tr = o->format == MODEXP_MK4 ? o->track_map[c] : c;
                    if (tr >= 0 && tr < s->tracks) start_in[s->seq[seqi]][c] = (uint8_t)last[tr];
                }
            }
            for (r = 0; r < bl->rows; r++)
                for (c = 0; c < s->tracks; c++) {
                    Cell *ce = block_cell(bl, r, c);
                    if (ce->instr) last[c] = ce->instr;
                    if (ce->vol && last[c] && ce->vol - 1 > maxvol[last[c]]) maxvol[last[c]] = ce->vol - 1;
                }
        }
    }

    /* ---- per-instrument shift so the used notes fit C-1..B-3: whole octaves,
     * or single semitones when no octave does it (the sample is resampled) ---- */
    {
        static int lo[MAX_INSTR + 1], hi[MAX_INSTR + 1];
        int last[MAX_TRACKS];
        for (i = 0; i <= MAX_INSTR; i++) { lo[i] = 1000; hi[i] = -1000; oct[i] = 0; }
        for (c = 0; c < MAX_TRACKS; c++) last[c] = 0;
        for (seqi = 0; seqi < s->seq_len; seqi++) {
            Block *bl = s->blocks[s->seq[seqi]];
            for (r = 0; r < bl->rows; r++)
                for (c = 0; c < s->tracks; c++) {
                    Cell *ce = block_cell(bl, r, c);
                    if (ce->instr) last[c] = ce->instr;
                    if (ce->note && ce->note != NOTE_OFF && last[c] && used[last[c]]) {
                        int n = ce->note + shift[last[c]];
                        if (n < lo[last[c]]) lo[last[c]] = n;
                        if (n > hi[last[c]]) hi[last[c]] = n;
                    }
                }
        }
        for (i = 1; i <= MAX_INSTR; i++) {
            int k = 0;
            if (!used[i] || hi[i] < lo[i]) continue;
            while (hi[i] + k > 36 && lo[i] + k - 12 >= 1) k -= 12;
            while (lo[i] + k < 1 && hi[i] + k + 12 <= 36) k += 12;
            if ((lo[i] + k < 1 || hi[i] + k > 36) && hi[i] - lo[i] <= 35) {
                k = 1 - lo[i];                       /* lowest note on C-1 ... */
                if (k > 0 || hi[i] <= 36) ;          /* ... or highest on B-3 */
                else k = 36 - hi[i];
            }
            if (k > 24) k = 24;        /* limit upsampling (memory) */
            if (k < -48) k = -48;
            oct[i] = k;
            if (hi[i] - lo[i] > 35) warn(w, "Instrument %d spans more than 3 octaves", i);
            if (k) warn(w, "Samples resampled to fit the ProTracker note range");
        }
    }

    /* ---- size limit asked for: patterns are fixed, so the samples give way.
     * First an octave off the biggest (where the notes allow), cuts come later ---- */
    if (o->max_bytes) {
        static int low[MAX_INSTR + 1];
        int last[MAX_TRACKS], guard, halved = 0, np = 0;
        uint32_t fixed;
        for (i = 0; i < s->num_blocks; i++) np += (s->blocks[i]->rows + 63) / 64;
        fixed = 1084u + (uint32_t)np * 64u * (uint32_t)nch * 4u + (uint32_t)nused * (nused > 31 ? 258u : 2u);
        sample_budget = o->max_bytes > fixed ? o->max_bytes - fixed : 1;
        for (i = 0; i <= MAX_INSTR; i++) low[i] = 1000;
        for (c = 0; c < MAX_TRACKS; c++) last[c] = 0;
        for (seqi = 0; seqi < s->seq_len; seqi++) {
            Block *bl = s->blocks[s->seq[seqi]];
            for (r = 0; r < bl->rows; r++)
                for (c = 0; c < s->tracks; c++) {
                    Cell *ce = block_cell(bl, r, c);
                    if (ce->instr) last[c] = ce->instr;
                    if (ce->note && ce->note != NOTE_OFF && last[c] && used[last[c]] && ce->note + shift[last[c]] < low[last[c]])
                        low[last[c]] = ce->note + shift[last[c]];
                }
        }
        for (guard = 0; guard < 2000; guard++) {
            uint32_t tot = 0, bestlen = 0;
            int best = 0;
            for (i = 1; i <= MAX_INSTR; i++) {
                uint32_t l;
                if (!used[i]) continue;
                l = (uint32_t)(s->instr[i].smp.length * ila_pow2_semis(oct[i]));
                if (l > 131070) l = 131070;
                tot += l;
                if (l > bestlen && l > 1024 && low[i] + oct[i] - 12 >= 1 && oct[i] > -36) { bestlen = l; best = i; }
            }
            if (tot <= sample_budget || !best) break;
            oct[best] -= 12;
            halved++;
        }
        if (halved) warn(w, "Size limit: sample rates lowered %d times (an octave each)", halved);
    }

    /* ---- memory budget: beyond 31 instruments the samples share 31 slots
     * whose members must start within 64 KB; halve the rate of the biggest
     * samples (one octave at a time) while their notes stay in range ---- */
    if (nused > 31) {
        static int lo2[MAX_INSTR + 1];
        int last[MAX_TRACKS], guard;
        const uint64_t budget = 31ull * 60000;
        for (i = 0; i <= MAX_INSTR; i++) lo2[i] = 1000;
        for (c = 0; c < MAX_TRACKS; c++) last[c] = 0;
        for (seqi = 0; seqi < s->seq_len; seqi++) {
            Block *bl = s->blocks[s->seq[seqi]];
            for (r = 0; r < bl->rows; r++)
                for (c = 0; c < s->tracks; c++) {
                    Cell *ce = block_cell(bl, r, c);
                    if (ce->instr) last[c] = ce->instr;
                    if (ce->note && ce->note != NOTE_OFF && last[c] && used[last[c]] && ce->note + shift[last[c]] < lo2[last[c]])
                        lo2[last[c]] = ce->note + shift[last[c]];
                }
        }
        for (guard = 0; guard < 1000; guard++) {
            uint64_t tot = 0;
            uint32_t bestlen = 0;
            int best = 0;
            for (i = 1; i <= MAX_INSTR; i++) {
                uint32_t l;
                if (!used[i]) continue;
                l = (uint32_t)(s->instr[i].smp.length * ila_pow2_semis(oct[i]));
                if (l > 131070) l = 131070;
                tot += l;
                if (l > bestlen && l > 4096 && lo2[i] + oct[i] - 12 >= 1 && oct[i] > -48) { bestlen = l; best = i; }
            }
            if (tot <= budget || !best) break;
            oct[best] -= 12;
            if (guard == 0) warn(w, "Large samples halved in rate to fit 31 ProTracker samples");
        }
    }

    /* ---- resample every used instrument ---- */
    for (i = 1; i <= MAX_INSTR; i++) {
        Instrument *in = &s->instr[i];
        double ratio, step;
        uint32_t len = in->smp.length, ls = in->smp.loop_start, ll = in->smp.loop_len, j;
        uint32_t nlen;
        uint64_t step16;
        if (!used[i]) continue;
        ratio = ila_pow2_semis(oct[i]);
        step = 1.0 / ratio;
        step16 = (uint64_t)(step * 65536.0 + 0.5);
        nlen = (uint32_t)(len * ratio + 0.5);
        if (nlen > 131070) { nlen = 131070; warn(w, "Samples longer than 128 KB truncated"); }
        edata[i] = (int16_t *)malloc((nlen ? nlen : 1) * sizeof(int16_t));
        if (!edata[i]) nlen = 0;
        if (step16 > 0x10000 && edata[i]) {        /* lower: through a filter */
            if (!ila_downsample(in->smp.data, len, ls, ll, step16, edata[i], nlen)) nlen = 0;
        } else for (j = 0; j < nlen && edata[i]; j++) {
            uint64_t sp = j * step16;
            uint32_t ip = (uint32_t)(sp >> 16), fr = (uint32_t)(sp & 0xffff);
            int32_t a = ip < len ? in->smp.data[ip] : 0, bb = ip + 1 < len ? in->smp.data[ip + 1] : a;
            edata[i][j] = (int16_t)(a + (((bb - a) * (int32_t)(fr >> 1)) >> 15));
        }
        ls = (uint32_t)(ls * ratio + 0.5);
        ll = (uint32_t)(ll * ratio + 0.5);
        if (ll && ls + ll > nlen) ll = nlen > ls ? nlen - ls : 0;
        /* nothing after the loop end is ever played: PT would play it on the
         * first pass when the loop starts at 0, so cut it */
        if (ll >= 2 && ls + ll < nlen) nlen = ls + ll;
        elen[i] = nlen; els[i] = ls; ell[i] = ll >= 2 ? ll : 0;
    }

    /* ---- still over the size limit: the long one shot samples are cut to a common length ---- */
    if (o->max_bytes) {
        uint32_t lo_ = 256, hi_ = 131070, tot = 0;
        int cut = 0;
        for (i = 1; i <= MAX_INSTR; i++) if (used[i]) tot += elen[i];
        if (tot > sample_budget) {
            while (lo_ < hi_) {
                uint32_t mid = (lo_ + hi_ + 1) / 2, t = 0;
                for (i = 1; i <= MAX_INSTR; i++) if (used[i]) t += !ell[i] && elen[i] > mid ? mid : elen[i];
                if (t <= sample_budget) lo_ = mid; else hi_ = mid - 1;
            }
            for (i = 1; i <= MAX_INSTR; i++) if (used[i] && !ell[i] && elen[i] > lo_) {
                uint32_t j, fade = lo_ / 8;
                for (j = 0; j < fade; j++)
                    edata[i][lo_ - fade + j] = (int16_t)(edata[i][lo_ - fade + j] * (int32_t)(fade - j) / (int32_t)fade);
                elen[i] = lo_ & ~1u;
                cut++;
            }
            if (cut) warn(w, "Size limit: %d samples shortened to %lu bytes", cut, (unsigned long)(lo_ & ~1u));
        }
    }

    /* ---- level: a MOD has no song gain. What the mix gain amplifies goes into
     * the sample data (up to full scale) and then into the volumes ---- */
    {
        double want = (s->mix_gain ? s->mix_gain : 100) / 100.0 * s->master_vol / 64.0, F = want;
        static double dmax[MAX_INSTR + 1];
        for (i = 1; i <= MAX_INSTR; i++) { dgain[i] = vgain[i] = 1.0; }
        if (want > 1.0) {
            for (i = 1; i <= MAX_INSTR; i++) {
                int32_t peak = 1; uint32_t j;
                if (!used[i]) continue;
                for (j = 0; j < elen[i]; j++) { int32_t v = edata[i][j] < 0 ? -edata[i][j] : edata[i][j]; if (v > peak) peak = v; }
                dmax[i] = peak < 32000 ? 32000.0 / peak : 1.0;
                if (maxvol[i] > 0 && dmax[i] * 64.0 / maxvol[i] < F) F = dmax[i] * 64.0 / maxvol[i];
            }
            if (F < 1.0) F = 1.0;
            for (i = 1; i <= MAX_INSTR; i++) if (used[i]) {
                dgain[i] = dmax[i] < F ? dmax[i] : F;
                vgain[i] = F / dgain[i];
            }
            if (F < want * 0.9) warn(w, "The MOD is quieter than the song (no song gain in MOD)");
        }
    }

    /* ---- sample slots: one per instrument, or composites beyond 31 ---- */
    if (nused <= 31) {
        for (i = 1; i <= MAX_INSTR; i++) if (used[i]) {
            ModSlot *sl = &slot[used[i]];
            sl->n = 1; sl->mem[0] = i; sl->off[0] = 0; sl->len = elen[i];
            smap[i] = used[i];
        }
        nslot = nused;
    } else {
        int order[MAX_INSTR + 1], no = 0, j, nloop = 0, dropped = 0;
        composite = 1;
        /* looping instruments keep their own slot */
        for (i = 1; i <= MAX_INSTR; i++) if (used[i] && ell[i]) {
            if (nslot >= 31) { smap[i] = -1; dropped++; continue; }
            ModSlot *sl = &slot[++nslot];
            sl->n = 1; sl->mem[0] = i; sl->len = elen[i];
            smap[i] = nslot; nloop++;
        }
        /* the others, longest first, into composite slots (first fit) */
        for (i = 1; i <= MAX_INSTR; i++) if (used[i] && !ell[i]) order[no++] = i;
        for (i = 1; i < no; i++) { int v = order[i]; j = i - 1; while (j >= 0 && elen[order[j]] < elen[v]) { order[j + 1] = order[j]; j--; } order[j + 1] = v; }
        for (j = 0; j < no; j++) {
            int in = order[j], k, placed = 0;
            for (k = nloop + 1; k <= nslot && !placed; k++) {
                uint32_t offs[SLOT_MAX_MEM + 1];
                int ord[SLOT_MAX_MEM + 1], m;
                if (!slot_try(&slot[k], elen, in, offs, ord)) continue;
                slot[k].n++;
                for (m = 0; m < slot[k].n; m++) { slot[k].mem[m] = ord[m]; slot[k].off[m] = offs[m]; }
                slot[k].len = offs[slot[k].n - 1] + elen[ord[slot[k].n - 1]];
                placed = 1;
            }
            if (!placed && nslot < 31) {
                ModSlot *sl = &slot[++nslot];
                sl->n = 1; sl->mem[0] = in; sl->off[0] = 0; sl->len = elen[in];
                placed = 1;
            }
            if (!placed) { smap[in] = -1; dropped++; }
        }
        for (i = 1; i <= nslot; i++) {
            int m;
            for (m = 0; m < slot[i].n; m++) { smap[slot[i].mem[m]] = i; moff[slot[i].mem[m]] = slot[i].off[m]; }
        }
        warn(w, "%d instruments packed into %d ProTracker samples (9xx offsets + stops)", nused, nslot);
        if (w) w->lost_instr = dropped;
        if (dropped) warn(w, "%d instruments did not fit in 31 samples and were dropped", dropped);
    }

    /* ---- split blocks into 64-row patterns ---- */
    for (i = 0; i < s->num_blocks; i++) {
        int rows = s->blocks[i]->rows;
        blk_first_pat[i] = npat;
        blk_npat[i] = (rows + 63) / 64;
        npat += blk_npat[i];
        if (rows % 64) warn(w, "Blocks not 64 rows long padded with pattern breaks");
        if (rows > 64) warn(w, "Blocks longer than 64 rows split");
    }
    if (npat > 100) { warn(w, "Too many patterns (%d > 100)", npat); goto fail; }
    pats = (ModCell *)calloc((size_t)npat * 64 * nch, sizeof(ModCell));
    if (!pats) goto fail;

    /* blocks a position jump (0B) lands on: entered from two places */
    memset(target_blk, 0, sizeof(target_blk));
    for (i = 0; i < s->num_blocks; i++)
        for (r = 0; r < s->blocks[i]->rows; r++)
            for (c = 0; c < s->tracks; c++) {
                Cell *ce = block_cell(s->blocks[i], r, c);
                int to = ce->cmd == 0x0B ? ce->arg : ce->cmd2 == 0x0B ? ce->arg2 : -1;
                if (to >= 0 && to < s->seq_len) target_blk[s->seq[to]] = 1;
            }

    {
    int carry_row[MODEXP_MAX_CH], carry_tick[MODEXP_MAX_CH];
    /* per channel: the period sounding (0 = unknown) and the wanted one, the
     * finetune in effect, a volume still to be written (-1 = none) */
    double cur[MODEXP_MAX_CH], target[MODEXP_MAX_CH];
    int curft[MODEXP_MAX_CH], pend[MODEXP_MAX_CH], pan_pend[MODEXP_MAX_CH], follows = 0;
    double played[MODEXP_MAX_CH] = { 0 };     /* sample bytes since the note started */
    for (c = 0; c < MODEXP_MAX_CH; c++) { carry_row[c] = -1; cur[c] = target[c] = 0; curft[c] = 0; pend[c] = -1; pan_pend[c] = -1; }
    /* a song that pans with commands: the tracks it leaves alone must not get MOD's hard left/right */
    {
        int bi, r, t, used = 0;
        for (bi = 0; bi < s->num_blocks && !used; bi++)
            for (r = 0; r < s->blocks[bi]->rows && !used; r++)
                for (t = 0; t < s->tracks; t++) {
                    const Cell *x = block_cell(s->blocks[bi], r, t);
                    if (x->cmd == 0x2E || x->cmd2 == 0x2E) { used = 1; break; }
                }
        for (c = 0; used && c < nch; c++) {
            int tr = o->format == MODEXP_MK4 ? o->track_map[c] : c;
            if (tr >= 0 && tr < s->tracks) pan_pend[c] = (s->track[tr].pan + 16) * 255 / 32;
        }
    }
    for (i = 0; i < s->num_blocks; i++) {
        Block *bl = s->blocks[i];
        int stop_row[MODEXP_MAX_CH], stop_tick[MODEXP_MAX_CH], next_ok = 1, q, last_in[MODEXP_MAX_CH];
        for (c = 0; c < nch; c++) { stop_row[c] = carry_row[c]; stop_tick[c] = carry_tick[c]; carry_row[c] = -1; last_in[c] = start_in[i][c];
            if (!follows || target_blk[i]) { cur[c] = target[c] = 0; pend[c] = -1; } }
        /* stops may continue into block i+1 only if it always follows block i */
        for (q = 0; q < s->seq_len; q++) if (s->seq[q] == i && (q + 1 >= s->seq_len || s->seq[q + 1] != i + 1)) next_ok = 0;
        for (r = 0; r < bl->rows; r++) {
            int pat = blk_first_pat[i] + r / 64, pr = r % 64;
            for (c = 0; c < nch; c++) {
                int tr = o->format == MODEXP_MK4 ? o->track_map[c] : c;
                Cell *ce;
                ModCell *mc = &pats[(pat * 64 + pr) * nch + c];
                int smp = 0, per = 0, fx = 0, par = 0, have = 0, k, in = 0;
                int n = 0, f15 = 0, has15 = 0, slide = 0, want_ft = 0, reserved, was_in;
                if (tr < 0 || tr >= s->tracks) continue;
                ce = block_cell(bl, r, tr);
                if (ce->instr && smap[ce->instr] > 0) smp = smap[ce->instr];
                if (ce->cmd == 0x15) { has15 = 1; f15 = (int8_t)ce->arg; }
                else if (ce->cmd2 == 0x15) { has15 = 1; f15 = (int8_t)ce->arg2; }
                was_in = last_in[c];
                if (ce->instr) last_in[c] = ce->instr;
                /* keep a slot free for the pattern break and for the initial tempo */
                reserved = (r == bl->rows - 1 && c == nch - 1 && (bl->rows % 64 || !next_ok)) ||
                           (s->seq_len && i == s->seq[0] && r == 0 && c < 2);
                if (ce->note && ce->note != NOTE_OFF) {
                    int hdr_ft;
                    in = last_in[c];         /* the cell's instrument or the one in effect */
                    n = ce->note + (in > 0 ? shift[in] + oct[in] : 0);
                    while (n > 36) { n -= 12; dropped_notes++; }
                    while (n < 1) { n += 12; dropped_notes++; }
                    hdr_ft = in > 0 && smap[in] > 0 && slot[smap[in]].n == 1 ? clamp_ft(rem[in]) : 0;
                    want_ft = in > 0 ? rem[in] + (has15 ? f15 - s->instr[in].finetune : 0) : has15 ? f15 : 0;
                    target[c] = fine_period(n, want_ft);
                    /* 0FFD (new pitch, no replay): PT's tone portamento does not move at
                     * speed 1, so the period follows with fine slides, made on tick 0 */
                    if (((ce->cmd == 0x0F && ce->arg == 0xFD) || (ce->cmd2 == 0x0F && ce->arg2 == 0xFD)) &&
                        (s->tpl == 1 || has15)) {
                        slide = 1;
                        if (cur[c] <= 0 || in != was_in || ila_fabs(target[c] - cur[c]) > SLIDE_MAX) { slide = 2; replayed++; }
                        if (in != was_in && in > 0 && was_in > 0) played[c] *= ila_pow2_semis(oct[in] - oct[was_in]);
                    }
                    if (slide != 1) {
                        per = pt_periods[0][n - 1];
                        if (smp) curft[c] = hdr_ft;
                        cur[c] = fine_period(n, curft[c]);
                        stop_row[c] = -1;
                        pend[c] = -1;
                    }
                } else if (ce->note == NOTE_OFF) {
                    fx = 0xC; par = 0; have = 1;
                    stop_row[c] = -1;
                    cur[c] = target[c] = 0; pend[c] = -1;
                }
                if (!have && stop_row[c] == r && (ce->cmd || ce->arg || ce->cmd2 || ce->arg2 || ce->vol)) {
                    stop_row[c] = r + 1;                     /* row busy: stop one row later */
                    stop_tick[c] = 0;
                } else if (!have && stop_row[c] == r) {
                    /* end of a composite member: silence before the next one */
                    if (stop_tick[c] > 0 && stop_tick[c] < 16) { fx = 0xE; par = 0xC0 | stop_tick[c]; }
                    else { fx = 0xC; par = 0; }
                    have = 1;
                    stop_row[c] = -1;
                    cur[c] = target[c] = 0; pend[c] = -1;
                }
                /* composite member: always give the slot and its 9xx offset */
                if (composite && per && in > 0 && smap[in] > 0) {
                    smp = smap[in];
                    if (moff[in]) { fx = 0x9; par = (int)(moff[in] >> 8); have = 1; }
                    if (slot[smp].n > 1 && elen[in]) {
                        /* when does this member end? Paula reads 3546895/period bytes per second */
                        double sec = elen[in] * (double)per / 3546895.0;
                        double rows_f = sec / (2.5 * s->tpl / s->bpm);
                        int er = r + (int)rows_f, et = (int)((rows_f - (int)rows_f) * s->tpl + 0.999);
                        if (et >= s->tpl) { er++; et = 0; }
                        if (er == r) { er = r + 1; et = 0; }
                        stop_row[c] = er; stop_tick[c] = et;
                    }
                }
                for (k = 0; k < 2; k++) {
                    int cmd = k ? ce->cmd2 : ce->cmd, arg = k ? ce->arg2 : ce->arg, f, p;
                    if (!cmd && !arg) continue;
                    if (cmd == 0x0B) continue;               /* placed below, as an order position */
                    if (cmd == 0x19 && in > 0 && oct[in]) {  /* the offset follows the sample's new rate */
                        arg = (int)(arg * ila_pow2_semis(oct[in]) + 0.5);
                        if (arg > 255) arg = 255;
                        if (!arg) continue;
                    }
                    if (cmd == 0x15 && ce->note && ce->note != NOTE_OFF) continue;   /* part of the pitch */
                    if (slide && cmd == 0x0F && arg == 0xFD) continue;
                    if (cmd == 0x2E && med_to_pt(cmd, arg, &f, &p)) {     /* beside a volume: 8xx waits for a free slot */
                        if (ce->vol || have) { pan_pend[c] = p; continue; }
                        pan_pend[c] = -1;
                    }
                    if (!med_to_pt(cmd, arg, &f, &p)) { dropped_fx++; continue; }
                    if (have) { dropped_fx++; continue; }
                    fx = f; par = p; have = 1;
                    if (f >= 1 && f <= 3) cur[c] = target[c] = 0;   /* a PT slide: pitch no longer known */
                }
                if (ce->vol) {
                    /* volumes are absolute; composite members have their
                     * instrument volume baked into the data (header 64) */
                    int v = ce->vol - 1, cin = last_in[c];
                    int memvol = cin > 0 ? s->instr[cin].volume : 64;
                    int cs = cin > 0 && smap[cin] > 0 ? smap[cin] : 0;
                    int defvol = -1;
                    if (cs && slot[cs].n > 1) { v = memvol ? v * 64 / memvol : 0; defvol = 64; }
                    else {
                        if (cs) defvol = (int)(memvol * vgain[cin] + 0.5);
                        if (cin > 0) v = (int)(v * vgain[cin] + 0.5);
                    }
                    if (v > 64) v = 64;
                    if (defvol > 64) defvol = 64;
                    pend[c] = per && smp && v == defvol ? -1 : v;   /* the note restarts at the sample volume */
                }
                /* where no note starts a new pan goes first (MOD's own is hard left or right);
                 * the volume waits one row */
                if (pan_pend[c] >= 0 && !per && !have && !reserved) { fx = 0x8; par = pan_pend[c]; have = 1; pan_pend[c] = -1; }
                if (pend[c] >= 0 && !have && !reserved) { fx = 0xC; par = pend[c]; have = 1; pend[c] = -1; }
                else if (pend[c] >= 0 && per && !reserved) { dropped_vol++; pend[c] = -1; }   /* a reserved slot: set later */
                /* a note played again for a large pitch jump goes on from where the
                 * sample had got to (9xx), without a second attack */
                if (per && slide == 2 && !have && !reserved && !composite && in > 0 && cur[c] > 0) {
                    int off = (int)(played[c] / 256.0);
                    if (off > 0 && off < 256 && (uint32_t)off * 256 < elen[in]) { fx = 0x9; par = off; have = 1; }
                    else if (off > 0 && !ell[in] && played[c] >= elen[in]) { per = 0; smp = 0; }   /* already over */
                }
                if (per && slide != 2) played[c] = 0;
                /* finetune of the new note, then whatever is left of the pitch */
                if (per && has15 && !have && !reserved && clamp_ft(want_ft) != curft[c]) {
                    curft[c] = clamp_ft(want_ft);
                    fx = 0xE; par = 0x50 | (curft[c] & 15); have = 1;
                    cur[c] = fine_period(n, curft[c]);
                }
                if (!have && !reserved && cur[c] > 0 && target[c] > 0) {
                    double d = target[c] - cur[c];
                    int units = (int)(ila_fabs(d) + 0.5);
                    if (units > 15) units = 15;
                    if (units) {
                        fx = 0xE; par = (d < 0 ? 0x10 : 0x20) | units; have = 1;
                        cur[c] += d < 0 ? -units : units;
                    }
                }
                if (pan_pend[c] >= 0 && !have && !reserved) { fx = 0x8; par = pan_pend[c]; have = 1; pan_pend[c] = -1; }
                if (cur[c] > 0) played[c] += 3546895.0 / cur[c] * 2.5 * s->tpl / s->bpm;
                mc->e[0] = (uint8_t)((smp & 0xf0) | ((per >> 8) & 15));
                mc->e[1] = (uint8_t)(per & 255);
                mc->e[2] = (uint8_t)(((smp & 15) << 4) | (fx & 15));
                mc->e[3] = (uint8_t)par;
                mc->has_fx = have && (fx || par);
            }
        }
        follows = next_ok;
        for (c = 0; c < nch; c++) if (stop_row[c] >= bl->rows) {
            if (next_ok && i + 1 < s->num_blocks) { carry_row[c] = stop_row[c] - bl->rows; carry_tick[c] = stop_tick[c]; }
            else unstopped++;
        }
        /* position jumps: the song position becomes the order of its first pattern */
        {
            int jumped_last = 0, k_;
            for (r = 0; r < bl->rows; r++)
                for (k_ = 0; k_ < s->tracks; k_++) {
                    Cell *ce = block_cell(bl, r, k_);
                    int to = ce->cmd == 0x0B ? ce->arg : ce->cmd2 == 0x0B ? ce->arg2 : -1;
                    int pat = blk_first_pat[i] + r / 64, pr = r % 64, placed = 0, ord = 0, q2;
                    if (to < 0 || to >= s->seq_len) continue;
                    for (q2 = 0; q2 < to; q2++) ord += blk_npat[s->seq[q2]];
                    for (c = nch - 1; c >= 0 && !placed; c--) {
                        ModCell *mc = &pats[(pat * 64 + pr) * nch + c];
                        if (!mc->has_fx) { mc->e[2] = (uint8_t)((mc->e[2] & 0xf0) | 0xB); mc->e[3] = (uint8_t)ord; mc->has_fx = 1; placed = 1; }
                    }
                    if (!placed) {   /* the jump matters more than what is there */
                        ModCell *mc = &pats[(pat * 64 + pr) * nch + nch - 1];
                        mc->e[2] = (uint8_t)((mc->e[2] & 0xf0) | 0xB); mc->e[3] = (uint8_t)ord; mc->has_fx = 1; nojump++;
                    }
                    if (r == bl->rows - 1) jumped_last = 1;
                }
        /* pattern break on the last row of a short final chunk (a jump there does it) */
        if (bl->rows % 64 && !jumped_last) {
            int pat = blk_first_pat[i] + blk_npat[i] - 1, pr = (bl->rows - 1) % 64, placed = 0;
            for (c = nch - 1; c >= 0 && !placed; c--) {
                ModCell *mc = &pats[(pat * 64 + pr) * nch + c];
                if (!mc->has_fx) { mc->e[2] = (uint8_t)((mc->e[2] & 0xf0) | 0xD); mc->e[3] = 0; mc->has_fx = 1; placed = 1; }
            }
            if (!placed) warn(w, "No free effect slot for a pattern break in block %d", i);
        }
        }
    }
    }

    /* ---- tempo on first row of the first pattern in the sequence ---- */
    if (s->seq_len) {
        int pat = blk_first_pat[s->seq[0]];
        int need_speed = s->tpl != 6, need_bpm = s->bpm != 125;
        for (c = 0; c < nch && (need_speed || need_bpm); c++) {
            ModCell *mc = &pats[(pat * 64) * nch + c];
            if (mc->has_fx) continue;
            if (need_speed) { mc->e[2] = (uint8_t)((mc->e[2] & 0xf0) | 0xF); mc->e[3] = (uint8_t)(s->tpl > 31 ? 31 : s->tpl); need_speed = 0; }
            else { mc->e[2] = (uint8_t)((mc->e[2] & 0xf0) | 0xF); mc->e[3] = (uint8_t)(s->bpm < 32 ? 32 : s->bpm > 255 ? 255 : s->bpm); need_bpm = 0; }
            mc->has_fx = 1;
        }
        tempo_placed = !(need_speed || need_bpm);
        if (!tempo_placed) warn(w, "No free effect slot on row 0 for the initial tempo");
    }

    /* ---- a MOD tempo is a whole number: for a fractional one alternate the two
     * around it (Fxx on free cells) so that the song does not drift ---- */
    if (s->bpm_frac && s->bpm >= 32 && s->bpm < 255 && s->seq_len) {
        int own = 0, now = s->bpm;
        double exact = 2.5 * s->tpl / (s->bpm + s->bpm_frac / 100.0), late = 0;
        static uint8_t done[100];
        for (i = 0; i < npat * 64 * nch; i++)
            if ((pats[i].e[2] & 15) == 0xF && pats[i].e[3] >= 32 && pats[i].e[3] != s->bpm) own = 1;
        memset(done, 0, sizeof(done));
        for (seqi = 0; seqi < s->seq_len && !own; seqi++) {
            int bi = s->seq[seqi];
            if (target_blk[bi]) now = 0;            /* entered from the end too: say the tempo */
            for (r = 0; r < s->blocks[bi]->rows; r++) {
                int pat = blk_first_pat[bi] + r / 64, want = late > 0 ? s->bpm + 1 : s->bpm;
                if (want != now && !done[pat])
                    for (c = nch - 1; c >= 0; c--) {
                        ModCell *mc = &pats[(pat * 64 + r % 64) * nch + c];
                        if (mc->has_fx) continue;
                        mc->e[2] = (uint8_t)((mc->e[2] & 0xf0) | 0xF); mc->e[3] = (uint8_t)want;
                        mc->has_fx = 1; now = want;
                        break;
                    }
                late += 2.5 * s->tpl / (now ? now : want) - exact;      /* positive: the MOD is behind */
            }
            for (i = 0; i < blk_npat[bi]; i++) done[blk_first_pat[bi] + i] = 1;
        }
        if (own) warn(w, "Fractional tempo rounded");
    }

    /* ---- order list ---- */
    for (seqi = 0; seqi < s->seq_len; seqi++) {
        int bi = s->seq[seqi], k;
        mod_seq_pos[seqi] = nord;
        for (k = 0; k < blk_npat[bi]; k++) {
            if (nord >= 128) { warn(w, "Sequence longer than 128 patterns truncated"); break; }
            orders[nord++] = (uint8_t)(blk_first_pat[bi] + k);
        }
    }
    mod_seq_pos[s->seq_len] = nord;
    if (nojump) warn(w, "A position jump replaced an effect");
    if (dropped_fx) warn(w, "%d effects not representable in ProTracker dropped", dropped_fx);
    if (w) w->lost_vol = dropped_vol;
    if (dropped_vol) warn(w, "%d volume column entries dropped (effect slot busy)", dropped_vol);
    if (dropped_notes) warn(w, "%d notes moved by octaves into PT range C-1..B-3", dropped_notes);
    if (replayed) warn(w, "%d large pitch jumps replay the note", replayed);
    if (unstopped) warn(w, "%d composite notes could not be stopped inside their block", unstopped);

    /* ---- write ---- */
    {
        char name[20];
        memset(name, 0, 20);
        memcpy(name, s->name, strlen(s->name) < 20 ? strlen(s->name) : 20);
        buf_put(b, name, 20);
    }
    for (i = 1; i <= 31; i++) {
        uint8_t h[30];
        memset(h, 0, 30);
        if (i <= nslot) {
            ModSlot *sl = &slot[i];
            int last = sl->mem[sl->n - 1];
            Instrument *in = &s->instr[sl->mem[0]];
            uint32_t ls = 0, ll = 0;
            int ft = 0;
            if (sl->n == 1) {
                double semis = 12.0 * ila_log2((double)(in->smp.base_rate ? in->smp.base_rate : 8287) / 8287.0) + in->transpose + in->finetune / 8.0;
                ft = (int)(semis * 8.0 + (semis >= 0 ? 0.5 : -0.5)) - shift[sl->mem[0]] * 8;
                if (ft < -8) ft = -8;
                if (ft > 7) ft = 7;
                strncpy((char *)h, in->name, 22);
                {
                    int hv = (int)(in->volume * vgain[sl->mem[0]] + 0.5);
                    h[25] = (uint8_t)(hv > 64 ? 64 : hv);
                }
            } else {
                snprintf((char *)h, 23, "composite %d (%d)", i, sl->n);
                h[25] = 64;               /* member volumes are baked into the data */
            }
            if (ell[last]) { ls = sl->off[sl->n - 1] + els[last]; ll = ell[last]; }
            wr_be16(h + 22, (uint16_t)((sl->len + 1) / 2));
            h[24] = (uint8_t)(ft & 15);
            if (ll >= 2) { wr_be16(h + 26, (uint16_t)(ls / 2)); wr_be16(h + 28, (uint16_t)(ll / 2)); }
            else { wr_be16(h + 26, 0); wr_be16(h + 28, 1); }
        } else wr_be16(h + 28, 1);
        buf_put(b, h, 30);
    }
    buf_u8(b, (uint8_t)(nord ? nord : 1));
    buf_u8(b, 127);
    buf_put(b, orders, 128);
    buf_put(b, nch != 4 || o->format == MODEXP_8CHN ? modexp_tag(s, o) : (npat > 64 ? "M!K!" : "M.K."), 4);
    for (i = 0; i < npat * 64 * nch; i++) buf_put(b, pats[i].e, 4);
    free(pats);

    for (i = 1; i <= nslot; i++) {
        ModSlot *sl = &slot[i];
        uint32_t padded = (sl->len + 1) & ~1u, base = b->size, k;
        uint32_t seed = 0x1234567;
        int m;
        if (!buf_reserve(b, padded)) break;
        memset(b->data + base, 0, padded);
        for (m = 0; m < sl->n; m++) {
            int in = sl->mem[m];
            int vol = sl->n > 1 ? s->instr[in].volume : 64;
            double g = dgain[in] * (sl->n > 1 ? vgain[in] : 1.0);
            for (k = 0; k < elen[in]; k++) {
                int32_t v = (int32_t)(edata[in][k] * g);
                if (vol < 64) v = v * vol / 64;
                if (o->dither && s->instr[in].smp.bits != 8) {
                    int32_t r1, r2;
                    seed = seed * 1103515245u + 12345u; r1 = (int32_t)((seed >> 16) & 255);
                    seed = seed * 1103515245u + 12345u; r2 = (int32_t)((seed >> 16) & 255);
                    v += r1 - r2;   /* TPDF, +-1 LSB of 8-bit */
                }
                v = (v + 128) >> 8;
                if (v > 127) v = 127;
                if (v < -128) v = -128;
                b->data[base + sl->off[m] + k] = (uint8_t)(int8_t)v;
            }
        }
        b->size = base + padded;
        /* PT convention: first 2 bytes of a non-looping sample are zero */
        if (!ell[sl->mem[sl->n - 1]] && sl->len >= 2 && sl->n == 1) { b->data[base] = 0; b->data[base + 1] = 0; }
    }
    for (i = 1; i <= MAX_INSTR; i++) free(edata[i]);
    if (b->error) { buf_free(b); return 0; }
    return 1;
fail:
    for (i = 1; i <= MAX_INSTR; i++) free(edata[i]);
    return 0;
}

/* An instrument played over more than ProTracker's three octaves is exported as
 * several copies, one per register: for the time of the export the song gets the
 * copies in free instrument slots and its notes point at them */
typedef struct { Cell *cell; uint8_t instr, vol; } Moved;

static int export_parts(Song *s, const ModExportOpts *o, IlaBuf *b, ModWarnings *w)
{
    Instrument *saved = NULL;
    int slot_of[8], saved_at[64], nsaved = 0, i, q, r, c, ok;
    Moved *moved = NULL;
    int nmoved = 0, cap = 0;

    saved = (Instrument *)malloc(64 * sizeof(Instrument));
    for (i = 1; saved && i <= MAX_INSTR; i++) {
        int lo = 1000, hi = -1000, parts, k, last[MAX_TRACKS], count = 0, last_free = MAX_INSTR;
        if (s->instr[i].type == INST_EMPTY) continue;
        memset(last, 0, sizeof(last));
        for (q = 0; q < s->seq_len; q++) {
            Block *bl = s->blocks[s->seq[q]];
            for (r = 0; r < bl->rows; r++)
                for (c = 0; c < s->tracks; c++) {
                    Cell *ce = block_cell(bl, r, c);
                    if (ce->instr) last[c] = ce->instr;
                    if (ce->note && ce->note != NOTE_OFF && last[c] == i) {
                        if (ce->note < lo) lo = ce->note;
                        if (ce->note > hi) hi = ce->note;
                    }
                }
        }
        if (hi - lo <= 35) continue;
        parts = (hi - lo) / 36 + 1;
        if (parts > 8) parts = 8;
        slot_of[0] = i;
        for (k = 1; k < parts && nsaved < 64; k++) {
            while (last_free > 0 && s->instr[last_free].type != INST_EMPTY) last_free--;
            if (!last_free) break;
            if (s->instr[i].type == INST_CHIP && (s->instr[i].chip_dirty || !s->instr[i].smp.data))
                instr_render_chip(&s->instr[i], o->chip_render_rate, 1);
            saved[nsaved] = s->instr[last_free];
            saved_at[nsaved++] = last_free;
            s->instr[last_free] = s->instr[i];        /* the sample data is shared */
            slot_of[k] = last_free;
            count++;
        }
        parts = count + 1;
        if (parts < 2) continue;
        warn(w, "Instrument %d split by register into %d samples", i, parts);
        {
        int vol[MAX_TRACKS], now[MAX_TRACKS];   /* volume, and the copy loaded */
        memset(last, 0, sizeof(last));
        for (c = 0; c < MAX_TRACKS; c++) { vol[c] = 0; now[c] = 0; }
        for (q = 0; q < s->seq_len; q++) {
            Block *bl = s->blocks[s->seq[q]];
            for (r = 0; r < bl->rows; r++)
                for (c = 0; c < s->tracks; c++) {
                    Cell *ce = block_cell(bl, r, c);
                    int part, play = ce->note && ce->note != NOTE_OFF;
                    if (ce->instr) { last[c] = ce->instr == i ? i : ce->instr; vol[c] = s->instr[ce->instr].volume; }
                    if (ce->vol) vol[c] = ce->vol - 1;
                    if (last[c] != i) { now[c] = 0; continue; }
                    if (!play) continue;
                    part = (ce->note - lo) / 36;
                    if (part < 0) part = 0;
                    if (part >= parts) part = parts - 1;
                    /* the cell names a sample when it has to (the original number, or
                     * a change of register); a change keeps the volume */
                    if (!ce->instr && part == now[c]) continue;
                    if (ce->instr == i && !part) { now[c] = 0; continue; }
                    if (nmoved >= cap) {
                        Moved *n = (Moved *)realloc(moved, (size_t)(cap + 1024) * sizeof(Moved));
                        if (!n) continue;
                        moved = n; cap += 1024;
                    }
                    moved[nmoved].cell = ce; moved[nmoved].vol = ce->vol; moved[nmoved++].instr = ce->instr;
                    if (!ce->instr && !ce->vol) ce->vol = (uint8_t)(vol[c] + 1);
                    ce->instr = (uint8_t)slot_of[part];
                    now[c] = part;
                }
        }
        }
    }
    ok = export_song(s, o, b, w);
    while (nmoved) { nmoved--; moved[nmoved].cell->instr = moved[nmoved].instr; moved[nmoved].cell->vol = moved[nmoved].vol; }
    while (nsaved) { nsaved--; s->instr[saved_at[nsaved]] = saved[nsaved]; }
    free(moved);
    free(saved);
    return ok;
}

/* a cell as it goes into an echo channel: the notes and what shapes them, at volume g/256;
 * nothing that acts on the whole song */
static void echo_cell(const Song *s, Cell *c, const Cell *src, int instr, int g)
{
    int k;
    *c = *src;
    for (k = 0; k < 2; k++) {
        uint8_t *cmd = k ? &c->cmd2 : &c->cmd, *arg = k ? &c->arg2 : &c->arg;
        if (*cmd == 0x09 || *cmd == 0x0B || *cmd == 0x16 || *cmd == 0x1D || *cmd == 0x1E ||
            (*cmd == 0x0F && (*arg <= 0xF0 || *arg == 0xFE))) *cmd = *arg = 0;
        else if (*cmd == 0x0C) *arg = (uint8_t)(((*arg > 64 ? 64 : *arg) * g) >> 8);
    }
    if (c->vol) c->vol = (uint8_t)((((c->vol - 1) * g) >> 8) + 1);
    else if (c->note && c->note != NOTE_OFF && instr) c->vol = (uint8_t)(((s->instr[instr].volume * g) >> 8) + 1);
}

/* MOD has no echo: the repeats are written as notes in channels of their own, delayed by the
 * nearest whole number of rows. Returns the song to export (s itself when there is nothing to do) */
static Song *echo_song(Song *s, const ModExportOpts *o, ModExportOpts *eo, ModWarnings *w)
{
    int gain[2], pass, copies, ntr = 0, nsrc = 0, delay, bi, q, c, r, k, tracks;
    int src[MODEXP_MAX_CH], dst[2][MODEXP_MAX_CH];
    double row_ms;
    Song *e;
    *eo = *o;
    if (!s->echo_type || !s->echo_ms || s->bpm <= 0) return s;
    if (s->echo_type == 3) {
        int k_, sum = 0, one;
        for (k_ = 0; k_ < 8; k_++) sum += s->echo_fir[k_];
        if (sum < 0) sum = -sum;
        one = s->echo_level * sum / 64;                     /* /256 */
        gain[0] = one;
        gain[1] = one * ((s->echo_fb < 0 ? -s->echo_fb : s->echo_fb) * sum / 128) / 128;
    } else {
        gain[0] = 256 >> s->echo_depth;
        gain[1] = gain[0] >> s->echo_depth;
    }
    if (gain[0] > 256) gain[0] = 256;
    if (gain[1] > gain[0]) gain[1] = gain[0];
    if (gain[0] < 6) return s;                              /* inaudible */
    row_ms = s->tpl * 2500.0 / (s->bpm + s->bpm_frac / 100.0);
    delay = (int)(s->echo_ms / row_ms + 0.5);
    if (delay < 1) delay = 1;
    tracks = o->format == MODEXP_MK4 ? 4 : s->tracks;
    for (c = 0; c < tracks && c < MODEXP_MAX_CH; c++) {
        int tr = o->format == MODEXP_MK4 ? o->track_map[c] : c;
        if (tr >= 0 && tr < s->tracks && !s->track[tr].no_echo) src[nsrc++] = tr;
    }
    if (!nsrc) return s;
    memset(dst, -1, sizeof(dst));
    if (o->format == MODEXP_MK4) {
        copies = 1;
        for (c = 0; c < 4 && ntr < nsrc; c++)
            if (o->track_map[c] < 0 || o->track_map[c] >= s->tracks) { dst[0][ntr] = s->tracks + ntr; eo->track_map[c] = s->tracks + ntr; ntr++; }
        if (ntr < nsrc) warn(w, "Echo: %d of %d tracks (M.K. has no more free channels)", ntr, nsrc);
        nsrc = ntr;
    } else {
        int room = MODEXP_MAX_CH - s->tracks;
        copies = gain[1] >= 30 && 2 * nsrc <= room ? 2 : 1;
        if (nsrc > room) { warn(w, "Echo: only %d tracks (MOD has %d channels)", room < 0 ? 0 : room, MODEXP_MAX_CH); nsrc = room < 0 ? 0 : room; }
        for (pass = 0; pass < copies; pass++)
            for (k = 0; k < nsrc; k++) dst[pass][k] = s->tracks + ntr++;
    }
    if (!ntr || s->tracks + ntr > MAX_TRACKS) return s;
    e = (Song *)malloc(sizeof(Song));
    if (!e) return s;
    memcpy(e, s, sizeof(Song));                             /* instruments are shared, blocks are not */
    e->echo_type = 0;
    e->tracks = s->tracks + ntr;
    for (bi = 0; bi < s->num_blocks; bi++) e->blocks[bi] = NULL;
    for (bi = 0; bi < s->num_blocks; bi++) {
        const Block *from = s->blocks[bi], *prev = NULL;
        Block *to = block_new(from->rows, e->tracks);
        if (!to) goto fail;
        e->blocks[bi] = to;
        memcpy(to->name, from->name, sizeof(to->name));
        for (r = 0; r < from->rows; r++)
            for (c = 0; c < s->tracks; c++) *block_cell(to, r, c) = *block_cell((Block *)from, r, c);
        for (q = 1; q < s->seq_len; q++)                    /* the echo carries over from the block before */
            if (s->seq[q] == bi) { if (bi != s->seq[0]) prev = s->blocks[s->seq[q - 1]]; break; }
        for (pass = 0; pass < copies; pass++)
            for (k = 0; k < nsrc; k++) {
                int back = delay * (pass + 1), last = 0;
                for (r = -back; r < from->rows - back; r++) {
                    const Block *b_ = r < 0 ? prev : from;
                    int at = r < 0 ? prev ? prev->rows + r : -1 : r;
                    const Cell *in_;
                    if (!b_ || at < 0) continue;
                    in_ = block_cell((Block *)b_, at, src[k]);
                    if (in_->instr) last = in_->instr;
                    echo_cell(s, block_cell(to, r + back, dst[pass][k]), in_, last, gain[pass]);
                }
            }
    }
    for (k = 0; k < nsrc; k++)
        for (pass = 0; pass < copies; pass++) {
            e->track[dst[pass][k]] = s->track[src[k]];
            if (s->echo_type == 2 && !pass) e->track[dst[pass][k]].pan = (int8_t)-s->track[src[k]].pan;
        }
    warn(w, "Echo written as %d extra channels, %d row%s late", ntr, delay, delay > 1 ? "s" : "");
    return e;
fail:
    for (bi = 0; bi < s->num_blocks; bi++) block_free(e->blocks[bi]);
    free(e);
    *eo = *o;
    return s;
}

/* ---------------------------------------------------------------- several songs in one MOD
 * The MOD holds the songs one after the other in a single order list and a single set of 31 samples (so the
 * instruments are shared); IlaMED adds a trailer after the sample data, "ILMS", that says where each song starts.
 * Other players ignore the trailer and play the songs one after the other.
 *   "ILMS" u8 version(1) u8 songs, then per song: u16 first order position, u16 positions, u8 tracks, 24 name bytes */
static int mod_export_one(Song *s, const ModExportOpts *o, IlaBuf *b, ModWarnings *w);

static Song *combine_songs(const Song *s, int *seq_off, int *nused, int *tempo_lost, ModWarnings *w)
{
    Song *c = song_new();
    static SubSong scratch;
    int k, i, blocks = 0, seqn = 0, tracks = 1;
    if (!c) return NULL;
    *nused = 0;
    block_free(c->blocks[0]); c->blocks[0] = NULL; c->num_blocks = 0;
    for (i = 1; i <= MAX_INSTR; i++) c->instr[i] = s->instr[i];          /* shared, put back after the export */
    for (k = 0; k < song_count(s); k++) { const SubSong *v = song_view(s, k, &scratch); if (v->tracks > tracks) tracks = v->tracks; }
    for (k = 0; k < song_count(s); k++) {
        const SubSong *v = song_view(s, k, &scratch);
        int base = blocks, q, r, t;
        if (blocks + v->num_blocks > MAX_BLOCKS || seqn + v->seq_len > MAX_SEQ) { warn(w, "Too many blocks: songs from %d on left out", k + 1); break; }
        if (k == 0) {
            memcpy(c->name, v->name, sizeof c->name); memcpy(c->author, v->author, sizeof c->author);
            c->bpm = v->bpm, c->bpm_frac = v->bpm_frac, c->tpl = v->tpl, c->lpb = v->lpb, c->master_vol = v->master_vol;
            c->flags = v->flags, c->echo_type = v->echo_type, c->echo_depth = v->echo_depth, c->echo_ms = v->echo_ms;
            c->echo_level = v->echo_level, c->echo_fb = v->echo_fb, c->med_sep = v->med_sep, c->mix_gain = v->mix_gain;
            memcpy(c->echo_fir, v->echo_fir, sizeof c->echo_fir);
            memcpy(c->track, v->track, sizeof c->track);
        }
        seq_off[k] = seqn;
        *nused = k + 1;
        for (q = 0; q < v->num_blocks; q++) {
            Block *src = v->blocks[q], *nb = block_new(src->rows, tracks);
            if (!nb) { c->num_blocks = blocks; return c; }
            memcpy(nb->name, src->name, sizeof nb->name);
            for (r = 0; r < src->rows; r++)
                for (t = 0; t < src->tracks && t < tracks; t++) *block_cell(nb, r, t) = *block_cell(src, r, t);
            for (r = 0; r < nb->rows; r++)                              /* position jumps: seq positions of this song */
                for (t = 0; t < tracks; t++) {
                    Cell *ce = block_cell(nb, r, t);
                    if (ce->cmd == 0x0B) ce->arg = (uint8_t)(ce->arg + seqn);
                    if (ce->cmd2 == 0x0B) ce->arg2 = (uint8_t)(ce->arg2 + seqn);
                }
            c->blocks[blocks++] = nb;
        }
        c->num_blocks = blocks;
        for (q = 0; q < v->seq_len; q++) c->seq[seqn++] = (uint16_t)(v->seq[q] + base);
        if (v->seq_len && blocks < MAX_BLOCKS) {
            /* the song ends with a jump back to its start (the usual multi-song MOD: other players loop each song, a
             * game starts it at its order position). The last position gets a block of its own: the same block
             * played earlier must not jump. */
            Block *src = c->blocks[c->seq[seqn - 1]], *nb = block_new(src->rows, tracks);
            if (nb) {
                int placed = 0;
                memcpy(nb->cells, src->cells, (size_t)src->rows * tracks * sizeof(Cell));
                memcpy(nb->name, src->name, sizeof nb->name);
                for (t = 0; t < tracks && !placed; t++) {
                    Cell *ce = block_cell(nb, nb->rows - 1, t);
                    if (!ce->cmd && !ce->arg) ce->cmd = 0x0B, ce->arg = (uint8_t)seq_off[k], placed = 1;
                    else if (!ce->cmd2 && !ce->arg2) ce->cmd2 = 0x0B, ce->arg2 = (uint8_t)seq_off[k], placed = 1;
                }
                if (placed) { c->blocks[blocks++] = nb; c->num_blocks = blocks; c->seq[seqn - 1] = (uint16_t)(blocks - 1); }
                else { block_free(nb); warn(w, "Song %d: no free effect on its last row for the jump back to its start", k + 1); }
            }
        }
        if (k > 0 && v->seq_len) {                                      /* the song's own speed and tempo */
            Block *fb = c->blocks[c->seq[seq_off[k]]];
            int need[2] = { 0x09, 0x0F }, args[2], n, ok_all = 1;
            args[0] = v->tpl;
            args[1] = v->bpm < 32 ? 32 : v->bpm > 240 ? 240 : v->bpm;
            for (n = 0; n < 2; n++) {
                int placed = 0;
                if (n == 0 && v->tpl == 6 && (k == 0)) continue;
                for (t = 0; t < tracks && !placed; t++) {
                    Cell *ce = block_cell(fb, 0, t);
                    if (!ce->cmd && !ce->arg) ce->cmd = (uint8_t)need[n], ce->arg = (uint8_t)args[n], placed = 1;
                    else if (!ce->cmd2 && !ce->arg2) ce->cmd2 = (uint8_t)need[n], ce->arg2 = (uint8_t)args[n], placed = 1;
                }
                if (!placed) ok_all = 0;
            }
            if (!ok_all) (*tempo_lost)++;
        }
    }
    seq_off[*nused] = seqn;
    c->seq_len = seqn;
    c->tracks = tracks;
    return c;
}

static void free_combined(Song *c)
{
    int i;
    for (i = 0; i < c->num_blocks; i++) block_free(c->blocks[i]);
    free(c);
}

static int export_multi(Song *s, const ModExportOpts *o, IlaBuf *b, ModWarnings *w, int (*one)(Song *, const ModExportOpts *, IlaBuf *, ModWarnings *))
{
    int seq_off[MAX_SONGS + 1], lost = 0, n = 0, k, i, ok, stored = 0;
    int start[MAX_SONGS], count[MAX_SONGS];
    static SubSong scratch;
    Song *c = combine_songs(s, seq_off, &n, &lost, w);
    if (!c) return 0;
    if (lost) warn(w, "%d songs: no free effect slot on the first row for their tempo", lost);
    ok = one(c, o, b, w);
    for (i = 1; i <= MAX_INSTR; i++) s->instr[i] = c->instr[i];
    if (ok) {
        int total = mod_seq_pos[c->seq_len];
        for (k = 0; k < n; k++) {
            int from, to;
            from = mod_seq_pos[seq_off[k]];
            to = mod_seq_pos[seq_off[k + 1]];
            if (from >= 128 || from >= total) { warn(w, "Song %d does not fit in the 128 positions of a MOD", k + 1); continue; }
            start[stored] = from, count[stored] = to - from;
            if (count[stored] < 1) count[stored] = 1;
            stored++;
        }
        buf_put(b, "ILMS", 4); buf_u8(b, 1); buf_u8(b, (uint8_t)stored);
        for (k = 0, i = 0; k < n && i < stored; k++) {
            const SubSong *v = song_view(s, k, &scratch);
            char nm[24];
            if (mod_seq_pos[seq_off[k]] != start[i]) continue;
            buf_be16(b, (uint16_t)start[i]); buf_be16(b, (uint16_t)count[i]); buf_u8(b, (uint8_t)v->tracks);
            memset(nm, 0, sizeof nm); { size_t l = strlen(v->name); memcpy(nm, v->name, l < 23 ? l : 23); }
            buf_put(b, nm, 24);
            i++;
        }
        if (b->error) ok = 0;
    }
    free_combined(c);
    return ok;
}

int mod_export_mem(Song *s, const ModExportOpts *o, IlaBuf *b, ModWarnings *w)
{
    if (w) w->count = w->lost_instr = w->lost_vol = 0;
    if (o->format == MODEXP_TICK) return modtick_export(s, b, w);
    if (song_count(s) > 1) return export_multi(s, o, b, w, mod_export_one);
    return mod_export_one(s, o, b, w);
}

static int mod_export_one(Song *s, const ModExportOpts *o, IlaBuf *b, ModWarnings *w)
{
    ModExportOpts eo;
    Song *e;
    int ok, i;
    e = echo_song(s, o, &eo, w);
    ok = export_parts(e, &eo, b, w);
    if (e != s) {
        for (i = 1; i <= MAX_INSTR; i++) s->instr[i] = e->instr[i];   /* chip instruments may have been rendered */
        for (i = 0; i < s->num_blocks; i++) block_free(e->blocks[i]);
        free(e);
    }
    return ok;
}

int modexp_lost(Song *s, const ModExportOpts *o, char *q, int qlen)
{
    IlaBuf b;
    ModWarnings w, t;
    ModExportOpts k = *o;
    char what[64];
    if (o->format == MODEXP_TICK || s->tracks > 4 || song_count(s) > 1) return 0;     /* it writes one song */
    if (!mod_export_mem(s, o, &b, &w)) return 0;
    buf_free(&b);
    if (!w.lost_instr && w.lost_vol < 50) return 0;
    k.format = MODEXP_TICK;
    if (!mod_export_mem(s, &k, &b, &t)) return 0;
    buf_free(&b);
    if (w.lost_instr && w.lost_vol) snprintf(what, sizeof what, "%d sounds and %d volumes", w.lost_instr, w.lost_vol);
    else snprintf(what, sizeof what, "%d %s", w.lost_instr ? w.lost_instr : w.lost_vol, w.lost_instr ? "sounds" : "volumes");
    snprintf(q, (size_t)qlen, "%s of this song do not fit\nin a MOD of this format and would be left out.\n\"One row per tick\" keeps them all.", what);
    return 1;
}

int mod_export(Song *s, const ModExportOpts *o, const char *path, ModWarnings *w)
{
    IlaBuf b;
    int ok;
    if (!mod_export_mem(s, o, &b, w)) return 0;
    ok = ila_save_file(path, b.data, b.size);
    buf_free(&b);
    return ok;
}
