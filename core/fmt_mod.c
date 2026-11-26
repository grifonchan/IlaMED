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
    if (tag[0] >= '1' && tag[0] <= '8' && !memcmp(tag + 1, "CHN", 3)) return tag[0] - '0';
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
        if (par == 0) break;
        if (par < 0x20) { *cmd = 0x09; *arg = (uint8_t)par; }
        else { *cmd = 0x0F; *arg = (uint8_t)par; }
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
        if (ll > 2 && ls + ll <= len) { in->smp.loop_start = ls; in->smp.loop_len = ll; }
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
void modexp_default_opts(ModExportOpts *o, const Song *s)
{
    int i;
    memset(o, 0, sizeof(*o));
    o->format = s->tracks > 4 ? MODEXP_8CHN : MODEXP_MK4;
    for (i = 0; i < 8; i++) o->track_map[i] = i < s->tracks ? i : -1;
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
    case 0x14: *fx = 4; *par = arg; return 1;
    case 0x09: *fx = 0xF; *par = arg ? (arg > 31 ? 31 : arg) : 1; return 1;
    case 0x0A: case 0x0D: *fx = 0xA; *par = arg; return 1;
    case 0x0B: *fx = 0xB; *par = arg; return 1;
    case 0x0C: *fx = 0xC; *par = arg > 64 ? 64 : arg; return 1;
    case 0x0F:
        if (arg == 0) { *fx = 0xD; *par = 0; return 1; }
        if (arg >= 0x20 && arg <= 0xF0) { *fx = 0xF; *par = arg; return 1; }
        if (arg == 0xFF) { *fx = 0xC; *par = 0; return 1; }
        return 0;
    case 0x11: *fx = 0xE; *par = 0x10 | (arg > 15 ? 15 : arg); return 1;
    case 0x12: *fx = 0xE; *par = 0x20 | (arg > 15 ? 15 : arg); return 1;
    case 0x16: *fx = 0xE; *par = 0x60 | (arg & 15); return 1;
    case 0x18: *fx = 0xE; *par = 0xC0 | (arg & 15); return 1;
    case 0x19: *fx = 0x9; *par = arg; return 1;
    case 0x1A: *fx = 0xE; *par = 0xA0 | (arg & 15); return 1;
    case 0x1B: *fx = 0xE; *par = 0xB0 | (arg & 15); return 1;
    case 0x1D: *fx = 0xD; *par = ((arg / 10) << 4) | (arg % 10); return 1;
    case 0x1E: *fx = 0xE; *par = 0xE0 | (arg & 15); return 1;
    case 0x1F:
        if (arg >> 4) { *fx = 0xE; *par = 0xD0 | (arg >> 4); return 1; }
        *fx = 0xE; *par = 0x90 | (arg & 15); return 1;
    }
    return 0;
}

typedef struct { uint8_t e[4]; int has_fx; } ModCell;

int mod_export_mem(Song *s, const ModExportOpts *o, IlaBuf *b, ModWarnings *w)
{
    int nch = o->format == MODEXP_8CHN ? 8 : 4;
    int smap[MAX_INSTR + 1];          /* song instr -> mod sample 1..31 */
    int shift[MAX_INSTR + 1];         /* semitone shift per instrument */
    int oct[MAX_INSTR + 1];           /* octave shift applied by resampling */
    int sidx[32];
    int nsmp = 0, i, c, r, npat = 0, nord = 0, seqi;
    int blk_first_pat[MAX_BLOCKS], blk_npat[MAX_BLOCKS];
    ModCell *pats = NULL;
    int16_t *exp_data[32];
    uint32_t exp_len[32], exp_ls[32], exp_ll[32];
    uint8_t orders[128];
    int dropped_fx = 0, dropped_notes = 0, dropped_vol = 0, tempo_placed = 0;

    buf_init(b);
    if (w) w->count = 0;
    memset(smap, 0, sizeof(smap));
    memset(orders, 0, sizeof(orders));

    if (o->format == MODEXP_MK4 && s->tracks > 4) {
        int kept = 0;
        for (c = 0; c < 4; c++) if (o->track_map[c] >= 0) kept++;
        warn(w, "M.K.: %d of %d tracks exported", kept, s->tracks);
    }
    if (o->format == MODEXP_8CHN) warn(w, "8CHN: original ProTracker cannot load it");

    /* ---- instruments actually used, in order ---- */
    for (seqi = 0; seqi < s->seq_len; seqi++) {
        Block *bl = s->blocks[s->seq[seqi]];
        for (r = 0; r < bl->rows; r++)
            for (c = 0; c < s->tracks; c++) {
                int in = block_cell(bl, r, c)->instr;
                if (in && !smap[in] && s->instr[in].type != INST_EMPTY) {
                    if (nsmp >= 31) { smap[in] = -1; warn(w, "More than 31 instruments: extra ones dropped"); continue; }
                    sidx[++nsmp] = in;
                    smap[in] = nsmp;
                }
            }
    }

    /* ---- per-instrument pitch shift (base rate + transpose + finetune) ---- */
    for (i = 1; i <= nsmp; i++) {
        Instrument *in = &s->instr[sidx[i]];
        double semis;
        int t8, sh;
        if (in->type == INST_CHIP) {
            if (in->chip_dirty || !in->smp.data) instr_render_chip(in, o->chip_render_rate, 1);
            warn(w, "Chip instruments rendered to 8-bit samples");
        }
        semis = 12.0 * ila_log2((double)(in->smp.base_rate ? in->smp.base_rate : 8287) / 8287.0) + in->transpose + in->finetune / 8.0;
        t8 = (int)(semis * 8.0 + (semis >= 0 ? 0.5 : -0.5));
        sh = (t8 >= 0 ? (t8 + 4) : (t8 - 3)) / 8;
        shift[sidx[i]] = sh;
        in->finetune = in->finetune;  /* original untouched */
        if (in->smp.bits == 16 || in->type == INST_CHIP) warn(w, "16-bit samples converted to 8-bit");
    }

    /* ---- per-instrument octave shift so the used notes fit C-1..B-3 ---- */
    {
        int lo[MAX_INSTR + 1], hi[MAX_INSTR + 1], last[MAX_TRACKS];
        for (i = 0; i <= MAX_INSTR; i++) { lo[i] = 1000; hi[i] = -1000; oct[i] = 0; }
        for (c = 0; c < MAX_TRACKS; c++) last[c] = 0;
        for (seqi = 0; seqi < s->seq_len; seqi++) {
            Block *bl = s->blocks[s->seq[seqi]];
            for (r = 0; r < bl->rows; r++)
                for (c = 0; c < s->tracks; c++) {
                    Cell *ce = block_cell(bl, r, c);
                    if (ce->instr) last[c] = ce->instr;
                    if (ce->note && ce->note != NOTE_OFF && last[c] && smap[last[c]] > 0) {
                        int n = ce->note + shift[last[c]];
                        if (n < lo[last[c]]) lo[last[c]] = n;
                        if (n > hi[last[c]]) hi[last[c]] = n;
                    }
                }
        }
        for (i = 1; i <= nsmp; i++) {
            int in = sidx[i], k = 0;
            if (hi[in] < lo[in]) continue;
            while (hi[in] + 12 * k > 36 && lo[in] + 12 * (k - 1) >= 1) k--;
            while (lo[in] + 12 * k < 1 && hi[in] + 12 * (k + 1) <= 36) k++;
            if (k > 2) k = 2;          /* limit upsampling (memory) */
            if (k < -4) k = -4;
            oct[in] = k;
            if (hi[in] - lo[in] > 35) warn(w, "Instrument %d spans more than 3 octaves", in);
            if (k) warn(w, "Samples resampled by octaves to fit the ProTracker note range");
        }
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
    if (npat > 100) { warn(w, "Too many patterns (%d > 100)", npat); return 0; }
    pats = (ModCell *)calloc((size_t)npat * 64 * nch, sizeof(ModCell));
    if (!pats) return 0;

    for (i = 0; i < s->num_blocks; i++) {
        Block *bl = s->blocks[i];
        for (r = 0; r < bl->rows; r++) {
            int pat = blk_first_pat[i] + r / 64, pr = r % 64;
            for (c = 0; c < nch; c++) {
                int tr = o->format == MODEXP_MK4 ? o->track_map[c] : c;
                Cell *ce;
                ModCell *mc = &pats[(pat * 64 + pr) * nch + c];
                int smp = 0, per = 0, fx = 0, par = 0, have = 0, k;
                if (tr < 0 || tr >= s->tracks) continue;
                ce = block_cell(bl, r, tr);
                if (ce->instr && smap[ce->instr] > 0) smp = smap[ce->instr];
                if (ce->note && ce->note != NOTE_OFF) {
                    int in = ce->instr;
                    /* find the instrument in effect for pitch shift: use cell instr or scan back */
                    if (!in) { int rr; for (rr = r - 1; rr >= 0 && !in; rr--) in = block_cell(bl, rr, tr)->instr; }
                    {
                        int n = ce->note + (in > 0 ? shift[in] + 12 * oct[in] : 0);
                        while (n > 36) { n -= 12; dropped_notes++; }
                        while (n < 1) { n += 12; dropped_notes++; }
                        per = pt_periods[n - 1];
                    }
                } else if (ce->note == NOTE_OFF) {
                    fx = 0xC; par = 0; have = 1;
                }
                for (k = 0; k < 2; k++) {
                    int cmd = k ? ce->cmd2 : ce->cmd, arg = k ? ce->arg2 : ce->arg, f, p;
                    if (!cmd && !arg) continue;
                    if (!med_to_pt(cmd, arg, &f, &p)) { dropped_fx++; continue; }
                    if (have) { dropped_fx++; continue; }
                    fx = f; par = p; have = 1;
                }
                if (ce->vol) {
                    if (!have) { fx = 0xC; par = ce->vol - 1; have = 1; }
                    else dropped_vol++;
                }
                mc->e[0] = (uint8_t)((smp & 0xf0) | ((per >> 8) & 15));
                mc->e[1] = (uint8_t)(per & 255);
                mc->e[2] = (uint8_t)(((smp & 15) << 4) | (fx & 15));
                mc->e[3] = (uint8_t)par;
                mc->has_fx = have && (fx || par);
            }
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

    /* ---- tempo on first row of the first pattern in the sequence ---- */
    if (s->seq_len) {
        int pat = blk_first_pat[s->seq[0]];
        int need_speed = s->tpl != 6, need_bpm = s->bpm != 125;
        for (c = 0; c < nch && (need_speed || need_bpm); c++) {
            ModCell *mc = &pats[(pat * 64) * nch + c];
            if (mc->has_fx) continue;
            if (need_speed) { mc->e[2] = (uint8_t)((mc->e[2] & 0xf0) | 0xF); mc->e[3] = (uint8_t)(s->tpl > 31 ? 31 : s->tpl); need_speed = 0; }
            else { mc->e[2] = (uint8_t)((mc->e[2] & 0xf0) | 0xF); mc->e[3] = (uint8_t)(s->bpm < 32 ? 32 : s->bpm); need_bpm = 0; }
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

    /* ---- write ---- */
    {
        char name[20];
        memset(name, 0, 20);
        memcpy(name, s->name, strlen(s->name) < 20 ? strlen(s->name) : 20);
        buf_put(b, name, 20);
    }
    /* ---- resample (by octaves) and clamp sample data ---- */
    for (i = 1; i <= nsmp; i++) {
        Instrument *in = &s->instr[sidx[i]];
        int k = oct[sidx[i]];
        uint32_t len = in->smp.length, ls = in->smp.loop_start, ll = in->smp.loop_len, j;
        uint32_t nlen = k >= 0 ? len << k : len >> -k;
        exp_data[i] = NULL;
        if (nlen > 131070) { nlen = 131070; warn(w, "Samples longer than 128 KB truncated"); }
        exp_data[i] = (int16_t *)malloc((nlen ? nlen : 1) * sizeof(int16_t));
        if (!exp_data[i]) { nlen = 0; }
        for (j = 0; j < nlen && exp_data[i]; j++) {
            /* source position j * 2^-k (16.16) */
            uint64_t sp = k >= 0 ? ((uint64_t)j << 16) >> k : ((uint64_t)j << 16) << -k;
            uint32_t ip = (uint32_t)(sp >> 16), fr = (uint32_t)(sp & 0xffff);
            int32_t a = ip < len ? in->smp.data[ip] : 0, bb = ip + 1 < len ? in->smp.data[ip + 1] : a;
            if (k < 0) {   /* decimation: box filter over 2^-k source frames */
                int32_t acc = 0; uint32_t m, nn = 1u << -k;
                for (m = 0; m < nn; m++) acc += ip + m < len ? in->smp.data[ip + m] : 0;
                exp_data[i][j] = (int16_t)(acc / (int32_t)nn);
            } else exp_data[i][j] = (int16_t)(a + (((bb - a) * (int32_t)(fr >> 1)) >> 15));
        }
        ls = k >= 0 ? ls << k : ls >> -k;
        ll = k >= 0 ? ll << k : ll >> -k;
        if (ll && ls + ll > nlen) ll = nlen > ls ? nlen - ls : 0;
        exp_len[i] = nlen; exp_ls[i] = ls; exp_ll[i] = ll;
    }

    for (i = 1; i <= 31; i++) {
        uint8_t h[30];
        memset(h, 0, 30);
        if (i <= nsmp) {
            Instrument *in = &s->instr[sidx[i]];
            uint32_t len = exp_len[i], ls = exp_ls[i], ll = exp_ll[i];
            double semis = 12.0 * ila_log2((double)(in->smp.base_rate ? in->smp.base_rate : 8287) / 8287.0) + in->transpose + in->finetune / 8.0;
            int ft = (int)(semis * 8.0 + (semis >= 0 ? 0.5 : -0.5)) - shift[sidx[i]] * 8;
            if (ft < -8) ft = -8;
            if (ft > 7) ft = 7;
            strncpy((char *)h, in->name, 22);
            wr_be16(h + 22, (uint16_t)((len + 1) / 2));
            h[24] = (uint8_t)(ft & 15);
            h[25] = in->volume > 64 ? 64 : in->volume;
            if (ll >= 2) { wr_be16(h + 26, (uint16_t)(ls / 2)); wr_be16(h + 28, (uint16_t)(ll / 2)); }
            else { wr_be16(h + 26, 0); wr_be16(h + 28, 1); }
        } else wr_be16(h + 28, 1);
        buf_put(b, h, 30);
    }
    buf_u8(b, (uint8_t)(nord ? nord : 1));
    buf_u8(b, 127);
    buf_put(b, orders, 128);
    buf_put(b, nch == 8 ? "8CHN" : (npat > 64 ? "M!K!" : "M.K."), 4);
    for (i = 0; i < npat * 64 * nch; i++) buf_put(b, pats[i].e, 4);
    free(pats);

    for (i = 1; i <= nsmp; i++) {
        uint32_t len = exp_len[i], k;
        uint32_t padded = (len + 1) & ~1u;
        uint32_t seed = 0x1234567;
        if (!buf_reserve(b, padded)) break;
        for (k = 0; k < len; k++) {
            int32_t v = exp_data[i][k];
            if (o->dither && s->instr[sidx[i]].smp.bits != 8) {
                int32_t r1, r2;
                seed = seed * 1103515245u + 12345u; r1 = (int32_t)((seed >> 16) & 255);
                seed = seed * 1103515245u + 12345u; r2 = (int32_t)((seed >> 16) & 255);
                v += r1 - r2;   /* TPDF, +-1 LSB of 8-bit */
            }
            v = (v + 128) >> 8;
            if (v > 127) v = 127;
            if (v < -128) v = -128;
            b->data[b->size++] = (uint8_t)(int8_t)v;
        }
        if (padded > len) b->data[b->size++] = 0;
        /* PT convention: first 2 bytes of a non-looping sample are zero */
        if (!exp_ll[i] && len >= 2) { b->data[b->size - padded] = 0; b->data[b->size - padded + 1] = 0; }
    }
    for (i = 1; i <= nsmp; i++) free(exp_data[i]);
    if (b->error) { buf_free(b); return 0; }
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
