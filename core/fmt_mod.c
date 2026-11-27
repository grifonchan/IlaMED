/* IlaMED - MOD import/export. License: GPL-2.0-or-later */
#include "fmt_mod.h"
#include "ila_math.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>

static const uint16_t pt_periods[36] = {
    856, 808, 762, 720, 678, 640, 604, 570, 538, 508, 480, 453,
    428, 404, 381, 360, 339, 320, 302, 285, 269, 254, 240, 226,
    214, 202, 190, 180, 170, 160, 151, 143, 135, 127, 120, 113
};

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
        int dd = per > pt_periods[i] ? per - pt_periods[i] : pt_periods[i] - per;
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
        case 0x1: *cmd = 0x11; *arg = (uint8_t)y; break;
        case 0x2: *cmd = 0x12; *arg = (uint8_t)y; break;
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
        else { *cmd = 0x0F; *arg = (uint8_t)(par > 0xF0 ? 0xF0 : par); }   /* 0FF1-FF are special in MED */
        break;
    }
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
    if (o->format == MODEXP_MK4) return 4;
    n = (s->tracks + 1) & ~1;            /* trackers expect an even count */
    if (n < 4) n = 4;
    if (n > MODEXP_MAX_CH) n = MODEXP_MAX_CH;
    return n;
}

const char *modexp_tag(const Song *s, const ModExportOpts *o)
{
    static char tag[5];
    int n = modexp_channels(s, o);
    if (o->format == MODEXP_MK4) return "M.K.";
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
    case 0x2B: *fx = 0xF; *par = 0xFF; return 1;      /* above 255 BPM: as fast as PT goes */
    case 0x2C: {                                      /* OctaMED SPD tempo */
        int bpm = (arg * 1000 + 132) / 264;
        if (arg < 8) return 0;
        *fx = 0xF; *par = bpm > 255 ? 255 : bpm < 32 ? 32 : bpm; return 1;
    }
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

int mod_export_mem(Song *s, const ModExportOpts *o, IlaBuf *b, ModWarnings *w)
{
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

    buf_init(b);
    if (w) w->count = 0;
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
    warn(w, "%s: original ProTracker cannot load it", modexp_tag(s, o));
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
        if (in->smp.bits == 16 || in->type == INST_CHIP) warn(w, "16-bit samples converted to 8-bit");
    }

    /* ---- per-instrument octave shift so the used notes fit C-1..B-3 ---- */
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
            while (hi[i] + 12 * k > 36 && lo[i] + 12 * (k - 1) >= 1) k--;
            while (lo[i] + 12 * k < 1 && hi[i] + 12 * (k + 1) <= 36) k++;
            if (k > 2) k = 2;          /* limit upsampling (memory) */
            if (k < -4) k = -4;
            oct[i] = k;
            if (hi[i] - lo[i] > 35) warn(w, "Instrument %d spans more than 3 octaves", i);
            if (k) warn(w, "Samples resampled by octaves to fit the ProTracker note range");
        }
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
                l = oct[i] >= 0 ? s->instr[i].smp.length << oct[i] : s->instr[i].smp.length >> -oct[i];
                if (l > 131070) l = 131070;
                tot += l;
                if (l > bestlen && l > 4096 && lo2[i] + 12 * (oct[i] - 1) >= 1 && oct[i] > -4) { bestlen = l; best = i; }
            }
            if (tot <= budget || !best) break;
            oct[best]--;
            if (guard == 0) warn(w, "Large samples halved in rate to fit 31 ProTracker samples");
        }
    }

    /* ---- resample (by octaves) every used instrument ---- */
    for (i = 1; i <= MAX_INSTR; i++) {
        Instrument *in = &s->instr[i];
        int k = oct[i];
        uint32_t len = in->smp.length, ls = in->smp.loop_start, ll = in->smp.loop_len, j;
        uint32_t nlen;
        if (!used[i]) continue;
        nlen = k >= 0 ? len << k : len >> -k;
        if (nlen > 131070) { nlen = 131070; warn(w, "Samples longer than 128 KB truncated"); }
        edata[i] = (int16_t *)malloc((nlen ? nlen : 1) * sizeof(int16_t));
        if (!edata[i]) nlen = 0;
        for (j = 0; j < nlen && edata[i]; j++) {
            uint64_t sp = k >= 0 ? ((uint64_t)j << 16) >> k : ((uint64_t)j << 16) << -k;
            uint32_t ip = (uint32_t)(sp >> 16), fr = (uint32_t)(sp & 0xffff);
            int32_t a = ip < len ? in->smp.data[ip] : 0, bb = ip + 1 < len ? in->smp.data[ip + 1] : a;
            if (k < 0) {   /* decimation: box filter over 2^-k source frames */
                int32_t acc = 0; uint32_t m, nn = 1u << -k;
                for (m = 0; m < nn; m++) acc += ip + m < len ? in->smp.data[ip + m] : 0;
                edata[i][j] = (int16_t)(acc / (int32_t)nn);
            } else edata[i][j] = (int16_t)(a + (((bb - a) * (int32_t)(fr >> 1)) >> 15));
        }
        ls = k >= 0 ? ls << k : ls >> -k;
        ll = k >= 0 ? ll << k : ll >> -k;
        if (ll && ls + ll > nlen) ll = nlen > ls ? nlen - ls : 0;
        /* nothing after the loop end is ever played: PT would play it on the
         * first pass when the loop starts at 0, so cut it */
        if (ll >= 2 && ls + ll < nlen) nlen = ls + ll;
        elen[i] = nlen; els[i] = ls; ell[i] = ll >= 2 ? ll : 0;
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

    {
    int carry_row[MODEXP_MAX_CH], carry_tick[MODEXP_MAX_CH];
    for (c = 0; c < MODEXP_MAX_CH; c++) carry_row[c] = -1;
    for (i = 0; i < s->num_blocks; i++) {
        Block *bl = s->blocks[i];
        int stop_row[MODEXP_MAX_CH], stop_tick[MODEXP_MAX_CH], next_ok = 1, q, last_in[MODEXP_MAX_CH];
        for (c = 0; c < nch; c++) { stop_row[c] = carry_row[c]; stop_tick[c] = carry_tick[c]; carry_row[c] = -1; last_in[c] = 0; }
        /* stops may continue into block i+1 only if it always follows block i */
        for (q = 0; q < s->seq_len; q++) if (s->seq[q] == i && (q + 1 >= s->seq_len || s->seq[q + 1] != i + 1)) next_ok = 0;
        for (r = 0; r < bl->rows; r++) {
            int pat = blk_first_pat[i] + r / 64, pr = r % 64;
            for (c = 0; c < nch; c++) {
                int tr = o->format == MODEXP_MK4 ? o->track_map[c] : c;
                Cell *ce;
                ModCell *mc = &pats[(pat * 64 + pr) * nch + c];
                int smp = 0, per = 0, fx = 0, par = 0, have = 0, k, in = 0;
                if (tr < 0 || tr >= s->tracks) continue;
                ce = block_cell(bl, r, tr);
                if (ce->instr && smap[ce->instr] > 0) smp = smap[ce->instr];
                if (ce->note && ce->note != NOTE_OFF) {
                    in = ce->instr;
                    /* instrument in effect: cell instr or the last one above */
                    if (!in) { int rr; for (rr = r - 1; rr >= 0 && !in; rr--) in = block_cell(bl, rr, tr)->instr; }
                    {
                        int n = ce->note + (in > 0 ? shift[in] + 12 * oct[in] : 0);
                        while (n > 36) { n -= 12; dropped_notes++; }
                        while (n < 1) { n += 12; dropped_notes++; }
                        per = pt_periods[n - 1];
                    }
                    stop_row[c] = -1;
                } else if (ce->note == NOTE_OFF) {
                    fx = 0xC; par = 0; have = 1;
                    stop_row[c] = -1;
                } else if (stop_row[c] == r && (ce->cmd || ce->arg || ce->cmd2 || ce->arg2 || ce->vol)) {
                    stop_row[c] = r + 1;                     /* row busy: stop one row later */
                    stop_tick[c] = 0;
                } else if (stop_row[c] == r) {
                    /* end of a composite member: silence before the next one */
                    if (stop_tick[c] > 0 && stop_tick[c] < 16) { fx = 0xE; par = 0xC0 | stop_tick[c]; }
                    else { fx = 0xC; par = 0; }
                    have = 1;
                    stop_row[c] = -1;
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
                    if (!med_to_pt(cmd, arg, &f, &p)) { dropped_fx++; continue; }
                    if (have) { dropped_fx++; continue; }
                    fx = f; par = p; have = 1;
                }
                if (ce->vol) {
                    /* volumes are absolute; composite members have their
                     * instrument volume baked into the data (header 64) */
                    int v = ce->vol - 1, cur = in > 0 ? in : last_in[c];
                    int memvol = cur > 0 ? s->instr[cur].volume : 64;
                    int defvol;
                    if (smp && slot[smp].n > 1) { v = memvol ? v * 64 / memvol : 0; defvol = 64; }
                    else defvol = smp ? s->instr[slot[smp].mem[0]].volume : -1;
                    if (v > 64) v = 64;
                    if (per && smp && v == defvol) { /* note restarts at the sample volume */ }
                    else if (!have) { fx = 0xC; par = v; have = 1; }
                    else dropped_vol++;
                }
                if (ce->instr) last_in[c] = ce->instr;
                mc->e[0] = (uint8_t)((smp & 0xf0) | ((per >> 8) & 15));
                mc->e[1] = (uint8_t)(per & 255);
                mc->e[2] = (uint8_t)(((smp & 15) << 4) | (fx & 15));
                mc->e[3] = (uint8_t)par;
                mc->has_fx = have && (fx || par);
            }
        }
        for (c = 0; c < nch; c++) if (stop_row[c] >= bl->rows) {
            if (next_ok && i + 1 < s->num_blocks) { carry_row[c] = stop_row[c] - bl->rows; carry_tick[c] = stop_tick[c]; }
            else unstopped++;
        }
        /* pattern break on the last row of a short final chunk */
        if (bl->rows % 64) {
            int pat = blk_first_pat[i] + blk_npat[i] - 1, pr = (bl->rows - 1) % 64, placed = 0;
            for (c = nch - 1; c >= 0 && !placed; c--) {
                ModCell *mc = &pats[(pat * 64 + pr) * nch + c];
                if (!mc->has_fx) { mc->e[2] = (uint8_t)((mc->e[2] & 0xf0) | 0xD); mc->e[3] = 0; mc->has_fx = 1; placed = 1; }
            }
            if (!placed) warn(w, "No free effect slot for a pattern break in block %d", i);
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

    /* ---- order list ---- */
    for (seqi = 0; seqi < s->seq_len; seqi++) {
        int bi = s->seq[seqi], k;
        for (k = 0; k < blk_npat[bi]; k++) {
            if (nord >= 128) { warn(w, "Sequence longer than 128 patterns truncated"); break; }
            orders[nord++] = (uint8_t)(blk_first_pat[bi] + k);
        }
    }
    if (dropped_fx) warn(w, "%d effects not representable in ProTracker dropped", dropped_fx);
    if (dropped_vol) warn(w, "%d volume column entries dropped (effect slot busy)", dropped_vol);
    if (dropped_notes) warn(w, "%d notes moved by octaves into PT range C-1..B-3", dropped_notes);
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
                h[25] = in->volume > 64 ? 64 : in->volume;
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
            for (k = 0; k < elen[in]; k++) {
                int32_t v = edata[in][k];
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

int mod_export(Song *s, const ModExportOpts *o, const char *path, ModWarnings *w)
{
    IlaBuf b;
    int ok;
    if (!mod_export_mem(s, o, &b, w)) return 0;
    ok = ila_save_file(path, b.data, b.size);
    buf_free(&b);
    return ok;
}
