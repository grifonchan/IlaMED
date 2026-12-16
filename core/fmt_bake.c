/* ILBK converter: a project (several songs, one instrument pool) -> the compact game music file (player/ilb.h). */
#include "fmt_bake.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ila_math.h"
#include "../player/ilb.h"
#include "resample.h"

#define ILB_CELL_MAX 8

#define PAL_CLOCK 3546895.0

typedef struct { uint8_t *d; uint32_t n, cap; int bad; } Out;

static void ob(Out *o, uint32_t v)
{
    if (o->n == o->cap) { o->cap = o->cap ? o->cap * 2 : 65536; o->d = (uint8_t *)realloc(o->d, o->cap); if (!o->d) { o->bad = 1; o->cap = o->n = 0; return; } }
    o->d[o->n++] = (uint8_t)v;
}
static void o16(Out *o, uint32_t v) { ob(o, v >> 8); ob(o, v); }
static void o32(Out *o, uint32_t v) { ob(o, v >> 24); ob(o, v >> 16); ob(o, v >> 8); ob(o, v); }
static void put32(Out *o, uint32_t at, uint32_t v) { if (!o->bad && at + 4 <= o->n) { o->d[at] = (uint8_t)(v >> 24); o->d[at + 1] = (uint8_t)(v >> 16); o->d[at + 2] = (uint8_t)(v >> 8); o->d[at + 3] = (uint8_t)v; } }
/* The editor's level of the whole mix: out = voices x mix gain/100 x master/64, halved for the OctaMED "halve" songs.
 * In 1/256 units (256 = unity); 0 asks the player for its own headroom rule. */
static uint32_t song_gain(const SubSong *u)
{
    double g = 256.0 * (u->mix_gain ? u->mix_gain : 100) / 100.0 * (u->master_vol > 0 ? u->master_vol : 64) / 64.0;
    if (u->flags & SONGF_MED_HALVE) g /= 2;
    return g < 1 ? 1 : g > 65535 ? 65535 : (uint32_t)(g + 0.5);
}

static void align2(Out *o) { if (o->n & 1) ob(o, 0); }

/* the 68000 player's mixing period (song byte 25 = period / 2; 0 = the player's default, 322 = 11015 Hz) */
static uint32_t a500_per;
void bake_set_a500_rate(uint32_t hz)
{
    uint32_t p = hz ? (uint32_t)(PAL_CLOCK / hz + 0.5) & ~1u : 0;
    a500_per = p ? (p < 124 ? 124 : p > 510 ? 510 : p) : 0;
}

/* the effects the player has */
static int fx_ok(int cmd, int arg)
{
    switch (cmd) {
    case 0x00: return arg != 0;
    case 0x08: case 0x15: case 0x19: case 0x2E: return 1;
    case 0x1F: return arg != 0;
    case 0x23: return arg >> 4 == 3 || arg >> 4 == 4 || arg >> 4 == 7 || arg >> 4 == 15;
    case 0x2B: return 1;
    case 0x2C: return arg >= 8;
    case 0x2D: return arg >= 1;
    case 0x01: case 0x02: case 0x03: case 0x04: case 0x05: case 0x06: case 0x07: case 0x09: case 0x0A: case 0x0B: case 0x0C: case 0x0D:
    case 0x11: case 0x12: case 0x14: case 0x18: case 0x1A: case 0x1B: case 0x1D: return 1;
    case 0x0F: return arg <= 0xF0 || arg == 0xF8 || arg == 0xF9 || arg == 0xFD || arg == 0xFE || arg == 0xFF;
    }
    return 0;
}

typedef struct { uint32_t off; uint32_t n; } Piece;

enum { NOTE_HELD = 0x7F };            /* in a written out row: the note was played by the row before, its E9y does not play on tick 0 */

typedef struct {
    Out o;
    uint32_t dropped[64], dropped_cmd;
    uint32_t dropped_cells;
    uint32_t high_notes;
    uint32_t sample_bytes, shared_samples, shared_blocks;
    uint32_t later;                   /* effects that a player older than IlaMED 0.62 does not have */
    uint32_t unsure;                  /* pattern loops whose start is in another pattern, or left by a jump */
    uint32_t unrolled, bad_jumps;     /* rows added by pattern loops and delays; jumps to a row that two patterns disagree on */
    int pt;                           /* the song is a ProTracker one: instruments without a note change the sound (cell mask 0x20) */
    uint32_t inverts;                 /* 23Fy */
    int again;                        /* the song has 23Fy: its repeated rows are marked (cell mask 0x80, Cell.pad here) */
    uint32_t swaps, retrigs;          /* retrigs: E9y without a note, which also plays on tick 0 (cell mask 0x40) */
    int mix;                          /* the song is an OctaMED Mix one: its tremolo is a quarter as deep */
    uint8_t half[MAX_INSTR + 1];      /* Paula songs: the sample is stored at half its rate */
} Bk;

static uint32_t pack_cell_fx(Bk *b, const Cell *c, int *cmd, int *arg, int k)
{
    int cm = k ? c->cmd2 : c->cmd, ar = k ? c->arg2 : c->arg;
    if (!cm && !ar) return 0;
    if (cm == 0x0F && (ar == 0xF2 || ar == 0xF3)) { ar = ar == 0xF2 ? 0x30 : 0x02; cm = 0x1F; }     /* OctaMED's other names */
    if (!fx_ok(cm, ar)) { if (cm == 0 && ar == 0) return 0; b->dropped[cm & 63]++; return 0; }
    if (cm == 0x07 && b->mix && (ar & 15)) {            /* to the player's depth; too shallow for it: no tremolo */
        int d = ((ar & 15) + 2) / 4;
        if (!d) return 0;
        ar = (ar & 0xF0) | d;
    }
    if (cm == 0x23 && ar >= 0xF0) b->inverts++;
    else if (cm == 0x23 || cm == 0x2B || (cm == 0x1F && ar >> 4) || (cm == 0x0F && (ar == 0xF8 || ar == 0xF9))) b->later++;
    *cmd = cm; *arg = ar;
    return 1;
}

/* a row of the block, packed; returns the length */
static uint32_t pack_row(Bk *b, const Block *bl, int row, int tracks, const Instrument *ins, const uint8_t *mute, uint8_t *dst, const double *pc2)
{
    uint32_t n = 0, last = 0, len = 1;
    int t;
    uint8_t cellb[ILB_CELL_MAX];
    for (t = 0; t < tracks; t++) {
        const Cell *c = &bl->cells[(size_t)row * bl->tracks + t];
        uint32_t m = 0, l = 1;
        int cm, ar;
        if (mute[t]) { if (c->note || c->instr || c->cmd || c->cmd2 || c->vol) b->dropped_cells++; goto empty; }
        if (c->note && c->note != NOTE_HELD) { cellb[l++] = c->note; m |= 1; }
        if (c->instr) { cellb[l++] = c->instr; m |= 2; }
        if (c->vol) { cellb[l++] = c->vol; m |= 4; }
        if (pack_cell_fx(b, c, &cm, &ar, 0)) { if (cm == 0x19 && b->half[c->instr]) ar >>= 1; cellb[l++] = (uint8_t)cm; cellb[l++] = (uint8_t)ar; m |= 8; }
        if (pack_cell_fx(b, c, &cm, &ar, 1)) { if (cm == 0x19 && b->half[c->instr]) ar >>= 1; cellb[l++] = (uint8_t)cm; cellb[l++] = (uint8_t)ar; m |= 16; }
        if (c->note && c->note < 0x80 && c->instr && pc2[c->instr] > 0) {
            double per = pc2[c->instr] * ila_exp2(-(c->note - 13) / 12.0);
            if (per < 113.0) b->high_notes++;
        }
        if (b->pt && c->instr && cell_pt_swap(c, &ins[c->instr])) m |= 0x20;
        if (b->pt && cell_pt_retrig(c)) { m |= 0x40; b->retrigs++; }
        if (b->again && c->pad) m |= 0x80;
        cellb[0] = (uint8_t)m;
        memcpy(dst + len, cellb, l); len += l; last = (uint32_t)t + 1;
        continue;
    empty:
        cellb[0] = 0;
        memcpy(dst + len, cellb, 1); len += 1;
    }
    /* the cells after the last full one are not stored */
    n = last;
    {   /* rebuild with only n cells: walk again */
        uint32_t pos = 1, i;
        for (i = 0; i < n; i++) {
            uint8_t m = dst[pos++];
            if (m & 1) pos++;
            if (m & 2) pos++;
            if (m & 4) pos++;
            if (m & 8) pos += 2;
            if (m & 16) pos += 2;
        }
        len = pos;
    }
    dst[0] = (uint8_t)n;
    return len;
}

/* Pattern loops (16, E6x) and pattern delays (1E, EEx) written out: the player needs no code for them, and a row that is
 * there again costs two bytes. src[new row] = the old one, map[old row] = the new one. NULL: nothing to write out. */
enum { UNROLL_MAX = 4096 };
typedef struct { Block *b; uint16_t *src, map[MAX_ROWS]; uint8_t placed, left; } Unrolled;     /* left: a loop is still counting at a jump */

static Block *long_block(int rows, int tracks)        /* block_new stops at the editor's MAX_ROWS */
{
    Block *b = block_new(1, tracks);
    Cell *c = b ? (Cell *)calloc((size_t)rows * tracks, sizeof(Cell)) : NULL;
    if (!c) { if (b) block_free(b); return NULL; }
    free(b->cells); b->cells = c; b->rows = (uint16_t)rows;
    return b;
}

static int is_break(int cmd, int arg) { return cmd == 0x0B || cmd == 0x1D || (cmd == 0x0F && !arg); }

static int has_unroll(const Block *bl)
{
    size_t c, cells = (size_t)bl->rows * bl->tracks;
    for (c = 0; c < cells; c++) if (bl->cells[c].cmd == 0x16 || bl->cells[c].cmd2 == 0x16 || bl->cells[c].cmd == 0x1E || bl->cells[c].cmd2 == 0x1E) return 1;
    return 0;
}

/* entering the block at this row, does a loop end come before its start? far[t]: the track has a loop start past row 0 somewhere */
static int stray_loops(const Block *bl, int row, const uint8_t *far)
{
    int t, r, n = 0;
    for (t = 0; t < bl->tracks; t++) {
        if (!far[t]) continue;
        for (r = row; r < bl->rows; r++) {
            const Cell *c = &bl->cells[(size_t)r * bl->tracks + t];
            if (c->cmd != 0x16 && c->cmd2 != 0x16) continue;
            if (c->cmd == 0x16 ? c->arg : c->arg2) n++;
            break;
        }
    }
    return n;
}

/* the row that a jump in slot k of a cell goes to, -1 = none said (0B alone and 0F00 go to row 0). In a ProTracker song, on a row with a
 * delay (EEx), the jump is made at once and the delay goes on over there, on a row whose notes never play: one row further */
static int jump_row(const Block *bl, int row, int t, int k, int pt)
{
    const Cell *r = &bl->cells[(size_t)row * bl->tracks], *c = &r[t];
    int cmd = k ? c->cmd2 : c->cmd, arg = k ? c->arg2 : c->arg, i, held = 0;
    for (i = 0; pt && i < bl->tracks; i++) if ((r[i].cmd == 0x1E && r[i].arg) || (r[i].cmd2 == 0x1E && r[i].arg2)) held = 1;
    if (cmd == 0x1D) return arg + held;
    if (held && cmd == 0x0F && !arg) return 1;
    return held && k && !cmd && c->cmd == 0x0B ? 1 : -1;
}

static int unroll_block(const Block *bl, Unrolled *u, int pt, int moves)
{
    int t, k, n = 0, cur = 0, r, more = 0, lrow[MAX_TRACKS], lcnt[MAX_TRACKS];
    uint8_t *again;
    if (!has_unroll(bl)) return 0;
    u->src = (uint16_t *)malloc(UNROLL_MAX * sizeof(uint16_t));
    again = (uint8_t *)malloc(UNROLL_MAX);                  /* 1: no new notes, 2: its jump does not happen here */
    if (!u->src || !again) { free(again); return 0; }
    memset(u->map, 0xFF, sizeof u->map); memset(lrow, 0, sizeof lrow); memset(lcnt, 0, sizeof lcnt);
    while (cur >= 0) {
        int rep = 0, loop = -1, brk = 0;
        for (t = 0; t < bl->tracks; t++)
            for (k = 0; k < 2; k++) {
                const Cell *ce = &bl->cells[(size_t)cur * bl->tracks + t];
                int cmd = k ? ce->cmd2 : ce->cmd, arg = k ? ce->arg2 : ce->arg;
                if (cmd == 0x16) {
                    if (!arg) lrow[t] = cur;
                    else {
                        if (!lcnt[t]) lcnt[t] = arg; else lcnt[t]--;
                        if (lcnt[t]) loop = lrow[t];
                    }
                } else if (cmd == 0x1E && !rep) rep = arg + 1;
                else if (is_break(cmd, arg)) brk = 1;
            }
        if (!rep) rep = 1;
        if (n + rep > UNROLL_MAX) { free(again); free(u->src); u->src = NULL; return 0; }            /* left out, and said */
        if (u->map[cur] == 0xFFFF) u->map[cur] = (uint16_t)n;
        for (k = 0; k < rep; k++) { u->src[n] = (uint16_t)cur; again[n++] = (uint8_t)((k > 0) | (k < rep - 1 || loop >= 0 ? 2 : 0)); }
        if (loop >= 0) cur = loop;
        else if (!brk && cur + 1 < bl->rows) cur++;
        else {                               /* the rows after a jump: another pattern may come in there */
            cur = -1;
            if (!more) for (t = 0; t < bl->tracks; t++) if (lcnt[t]) u->left = 1;      /* (what follows may never be played) */
            memset(lcnt, 0, sizeof lcnt); more = 1;
            if (brk) for (r = 0; r < bl->rows; r++) if (u->map[r] == 0xFFFF) { cur = r; break; }
        }
    }
    u->b = long_block(n, bl->tracks);
    if (!u->b) { free(again); return 0; }
    for (r = 0; r < n; r++)
        for (t = 0; t < bl->tracks; t++) {
            Cell *ce = &u->b->cells[(size_t)r * bl->tracks + t];
            *ce = bl->cells[(size_t)u->src[r] * bl->tracks + t];
            if (again[r] & 1) { ce->note = ce->note && (ce->cmd == 0x1F || ce->cmd2 == 0x1F) ? NOTE_HELD : 0; ce->instr = ce->vol = 0; }
            ce->pad = again[r] & 1;
            if (moves && (again[r] & 1)) {                  /* ProTracker's 9xx moves the sample's start: not again */
                if (ce->cmd == 0x19) ce->cmd = ce->arg = 0;
                if (ce->cmd2 == 0x19) ce->cmd2 = ce->arg2 = 0;
            }
            if (ce->cmd == 0x16 || ce->cmd == 0x1E || ((again[r] & 2) && is_break(ce->cmd, ce->arg))) ce->cmd = ce->arg = 0;
            if (again[r] == 1 || again[r] == 0)      /* the jump that happens */
                for (k = 0; k < 2; k++) {
                    int to = jump_row(bl, u->src[r], t, k, pt);
                    if (to >= 0 && k) { ce->cmd2 = 0x1D; ce->arg2 = (uint8_t)to; } else if (to >= 0) { ce->cmd = 0x1D; ce->arg = (uint8_t)to; }
                }
            if (ce->cmd2 == 0x16 || ce->cmd2 == 0x1E || ((again[r] & 2) && is_break(ce->cmd2, ce->arg2))) ce->cmd2 = ce->arg2 = 0;
        }
    free(again);
    return 1;
}

/* the same for a song: u has one entry per block; its blocks are replaced by the written out copies */
static void unroll_song(Bk *b, SubSong *s, Unrolled *u)
{
    int i, k, t, r, any = 0;
    Block *old[MAX_BLOCKS];
    uint8_t far[MAX_TRACKS];
    memcpy(old, s->blocks, sizeof old);
    for (i = 0; i < s->num_blocks; i++) if (old[i] && unroll_block(old[i], &u[i], (s->flags & SONGF_PT_SWAP) != 0, (s->flags & SONGF_PT_START) != 0)) { any = 1; b->unrolled += (uint32_t)(u[i].b->rows - old[i]->rows); }
    if (!any) return;
    memset(far, 0, sizeof far);
    for (i = 0; i < s->num_blocks; i++)
        for (r = 1; old[i] && r < old[i]->rows; r++)
            for (t = 0; t < old[i]->tracks; t++) { const Cell *c = &old[i]->cells[(size_t)r * old[i]->tracks + t]; if ((c->cmd == 0x16 && !c->arg) || (c->cmd2 == 0x16 && !c->arg2)) far[t] = 1; }
    for (i = 0; i < s->num_blocks; i++) if (u[i].b) b->unsure += (uint32_t)(u[i].left + stray_loops(old[i], 0, far));
    for (i = 0; i < s->seq_len; i++) {       /* 1Dxx into a pattern whose rows moved */
        int sb = s->seq[i] < s->num_blocks ? s->seq[i] : 0;
        const Block *o = old[sb];
        int rows;
        if (!o) continue;
        rows = u[sb].b ? u[sb].b->rows : o->rows;
        for (r = 0; r < rows; r++) {
            int from = u[sb].b ? u[sb].src[r] : r, to = i + 1;
            for (t = 0; t < o->tracks; t++) { const Cell *c = &o->cells[(size_t)from * o->tracks + t]; if (c->cmd == 0x0B) to = c->arg; if (c->cmd2 == 0x0B) to = c->arg2; }
            if (to >= s->seq_len) to = 0;
            to = s->seq[to] < s->num_blocks ? s->seq[to] : 0;
            for (t = 0; t < o->tracks; t++)
                for (k = 0; k < 2; k++) {
                    Cell *n;
                    int arg = jump_row(o, from, t, k, (s->flags & SONGF_PT_SWAP) != 0), want = arg, is;
                    if (arg < 0) continue;
                    if (u[to].b && old[to] && arg && arg < old[to]->rows && !u[sb].placed) b->unsure += (uint32_t)stray_loops(old[to], arg, far);
                    if (u[to].b && old[to]) want = arg < old[to]->rows ? u[to].map[arg] : 0;       /* past the end: the first row, as the editor */
                    if (want > 255) { b->bad_jumps++; continue; }
                    if (want != arg && !u[sb].b) {                     /* only its jumps change: a plain copy */
                        size_t cells = (size_t)o->rows * o->tracks;
                        u[sb].src = (uint16_t *)malloc((size_t)o->rows * sizeof(uint16_t));
                        u[sb].b = u[sb].src ? long_block(o->rows, o->tracks) : NULL;
                        if (!u[sb].b) { b->bad_jumps++; continue; }
                        memcpy(u[sb].b->cells, o->cells, cells * sizeof(Cell));
                        for (is = 0; is < o->rows; is++) u[sb].src[is] = u[sb].map[is] = (uint16_t)is;
                    }
                    if (!u[sb].b) continue;
                    n = &u[sb].b->cells[(size_t)r * o->tracks + t];
                    if ((k ? n->cmd2 : n->cmd) != 0x1D) continue;
                    is = k ? n->arg2 : n->arg;
                    if (!u[sb].placed) { if (k) n->arg2 = (uint8_t)want; else n->arg = (uint8_t)want; }
                    else if (is != want) b->bad_jumps++;               /* played before two different patterns */
                }
        }
        if (u[sb].b) u[sb].placed = 1;
    }
    for (i = 0; i < s->num_blocks; i++) if (u[i].b) s->blocks[i] = u[i].b;
}

/* ProTracker's 9xx also moves the start of the notes without an instrument number, and of the retriggers, that follow on the track:
 * how many there are in the block (those after a 9xx in another block are not seen). *nine: the block has a 9xx at all */
static int moved_notes(const Block *bl, int *nine)
{
    int t, r, n = 0;
    for (t = 0; t < bl->tracks; t++) {
        int on = 0;
        for (r = 0; r < bl->rows; r++) {
            const Cell *c = &bl->cells[(size_t)r * bl->tracks + t];
            if (c->instr) on = 0;
            if (on && ((c->note && c->note < 0x7F) || (c->cmd == 0x1F && (c->arg & 15)))) n++;
            if (c->cmd == 0x19 || c->cmd2 == 0x19) on = *nine = 1;
        }
    }
    return n;
}

int bake_project(Song *s, uint8_t **outp, uint32_t *sizep, char *report, int rlen)
{
    Bk b;
    int nsongs = song_count(s), i, k, highest = 0, ninst = 0, ok = 0, moving = 0;
    SubSong *scratch = (SubSong *)malloc(sizeof *scratch);
    const SubSong *sv[MAX_SONGS];
    uint8_t used[MAX_INSTR + 1], inv[MAX_INSTR + 1];
    uint8_t invs[MAX_SONGS];
    int moves = 0;                    /* notes and retriggers that start where a 9xx before them left the sample */
    double pc2[MAX_INSTR + 1];
    uint32_t song_rec[MAX_SONGS], inst_tab, song_tab, inst_rec_off[MAX_INSTR + 1], data_off[MAX_INSTR + 1], data_len[MAX_INSTR + 1];
    uint32_t sample_start[MAX_INSTR + 1], loop_at[MAX_INSTR + 1], loop_n[MAX_INSTR + 1], ninv = 0;
    int paula = 1, over_period = 0, synth_dropped = 0, empty_used = 0, echo_songs = 0, pt = 0;
    /* identical blocks are written once, over all the songs */
    uint32_t *blk_off = NULL; uint32_t nblk = 0; uint32_t *blk_len = NULL;
    char tmp[256];
    Unrolled *un = NULL;
    memset(&b, 0, sizeof b);
    memset(sv, 0, sizeof sv);
    if (report && rlen > 0) report[0] = 0;
    if (!scratch) return 0;
    if (nsongs > 255) nsongs = 255;
    memset(used, 0, sizeof used);
    memset(pc2, 0, sizeof pc2);
    memset(inv, 0, sizeof inv);
    /* the songs and the instruments they use */
    for (i = 0; i < nsongs; i++) {
        const SubSong *u = song_view(s, i, i == s->cur_song ? scratch : scratch);
        /* song_view of the current song fills the scratch from the live fields; keep a copy per song */
        SubSong *keep = (SubSong *)malloc(sizeof *keep);
        if (!keep) goto done;
        memcpy(keep, u, sizeof *keep);
        sv[i] = keep;
    }
    for (i = 0; i < nsongs && !un; i++)
        for (k = 0; k < sv[i]->num_blocks; k++)
            if (sv[i]->blocks[k] && has_unroll(sv[i]->blocks[k])) { un = (Unrolled *)calloc((size_t)nsongs * MAX_BLOCKS, sizeof *un); if (!un) goto done; break; }
    if (un) for (i = 0; i < nsongs; i++) unroll_song(&b, (SubSong *)sv[i], un + (size_t)i * MAX_BLOCKS);
    for (i = 0; i < nsongs; i++) {
        uint8_t last[MAX_TRACKS];
        memset(last, 0, sizeof last);
        if (sv[i]->flags & SONGF_PT_SWAP) pt = 1;
        invs[i] = (uint8_t)(blocks_invert(sv[i]->blocks, sv[i]->num_blocks, inv) > 0 && un != NULL);
        for (k = 0; k < sv[i]->seq_len; k++) {
            const Block *bl = sv[i]->blocks[sv[i]->seq[k] < sv[i]->num_blocks ? sv[i]->seq[k] : 0];
            int r, t;
            if (!bl) continue;
            for (r = 0; r < bl->rows; r++)
                for (t = 0; t < sv[i]->tracks; t++) {
                    const Cell *c = &bl->cells[(size_t)r * bl->tracks + t];
                    if (!c->instr) continue;
                    used[c->instr] = 1;
                    if ((sv[i]->flags & SONGF_PT_SWAP) && last[t] && last[t] != c->instr && cell_pt_swap(c, &s->instr[c->instr])) b.swaps++;
                    last[t] = c->instr;
                }
        }
    }
    for (i = 1; i <= MAX_INSTR; i++) {
        Instrument *in = &s->instr[i];
        if (!used[i]) continue;
        if (in->type == INST_CHIP) instr_render_chip(in, in->smp.base_rate ? in->smp.base_rate : 44100, 0);
        if (in->type == INST_EMPTY || !in->smp.length || !in->smp.data) { empty_used++; if (!pt) { used[i] = 0; continue; } ninst--; }       /* ProTracker: silence, at the note's pitch */
        if (in->synth) synth_dropped++;
        {
            double rate = (double)in->smp.base_rate * ila_exp2((in->transpose + in->finetune / 8.0) / 12.0);
            pc2[i] = rate > 0 ? PAL_CLOCK / rate : 0;
            if (pc2[i] > 30000.0) { pc2[i] = 30000.0; over_period++; }
            if (pc2[i] < 1.0) pc2[i] = 1.0;
        }
        highest = i; ninst++;
    }
    for (i = 0; i < nsongs; i++) if (sv[i]->tracks > 4) paula = 0;
    if (paula) {   /* a chip instrument at 44100 Hz (a bright sound) is too fast for Paula: half the rate */
        for (i = 0; i < nsongs; i++)
            for (k = 0; k < sv[i]->num_blocks; k++) {
                const Block *bl = sv[i]->blocks[k];
                size_t c, n = (size_t)bl->rows * bl->tracks;
                for (c = 0; c < n; c++) {
                    const Cell *e = &bl->cells[c];
                    if (!e->instr || !used[e->instr] || !e->note || e->note >= 0x80) continue;
                    if (s->instr[e->instr].type == INST_CHIP && s->instr[e->instr].chip_rate > 30000 && !s->instr[e->instr].smp.loop_len &&
                        pc2[e->instr] * ila_exp2(-(e->note - 13) / 12.0) < 113.0) b.half[e->instr] = 1;
                }
            }
        for (i = 1; i <= MAX_INSTR; i++) if (b.half[i]) pc2[i] *= 2;
    }
    /* header */
    ob(&b.o, 'I'); ob(&b.o, 'L'); ob(&b.o, 'B'); ob(&b.o, 'K');
    for (i = 1; i <= highest; i++) if (used[i] && !b.half[i] && instr_wave(&s->instr[i])) moving++;
    ob(&b.o, 2); ob(&b.o, (paula ? ILB_F_PAULA : 0) | (moving ? ILB_F_WAVE : 0));       /* version 2: 28-byte instrument records, 48-byte song records */ ob(&b.o, (uint32_t)nsongs); ob(&b.o, (uint32_t)highest);
    o32(&b.o, 0); o32(&b.o, 0);
    song_tab = b.o.n; for (i = 0; i < nsongs; i++) o32(&b.o, 0);
    inst_tab = b.o.n; for (i = 0; i <= highest; i++) o32(&b.o, 0);
    put32(&b.o, 8, song_tab); put32(&b.o, 12, inst_tab);
    blk_off = (uint32_t *)calloc(4096 + 16, sizeof(uint32_t));
    blk_len = (uint32_t *)calloc(4096 + 16, sizeof(uint32_t));
    if (!blk_off || !blk_len) goto done;
    for (i = 0; i < nsongs; i++) {
        const SubSong *u = sv[i];
        uint32_t rec, seq_at, blktab_at, trk_at;
        uint16_t map[MAX_BLOCKS];
        uint32_t map_off[MAX_BLOCKS];
        int nb = 0, bi, nine = 0;
        memset(map, 0xFF, sizeof map);
        b.mix = (u->flags & SONGF_MED_MIX) != 0;
        b.pt = (u->flags & SONGF_PT_SWAP) != 0;
        b.again = invs[i];
        align2(&b.o);
        rec = b.o.n; song_rec[i] = rec;
        o16(&b.o, 0); o16(&b.o, (uint32_t)u->seq_len); ob(&b.o, (uint32_t)u->tracks); ob(&b.o, (uint32_t)u->tpl);
        o16(&b.o, (uint32_t)(u->bpm < 32 ? 125 : u->bpm)); ob(&b.o, (uint32_t)u->master_vol); ob(&b.o, (uint32_t)(u->bpm >= 32 && u->bpm_frac < 100 ? u->bpm_frac : 0)); o16(&b.o, song_gain(u));
        o32(&b.o, 0); o32(&b.o, 0); o32(&b.o, 0); o32(&b.o, ((uint32_t)(uint8_t)(int8_t)u->med_sep << 24) | ((uint32_t)a500_per / 2 << 16)); o32(&b.o, 0);
        ob(&b.o, u->echo_type); ob(&b.o, u->echo_depth); o16(&b.o, u->echo_ms); ob(&b.o, u->echo_level); ob(&b.o, (uint32_t)(uint8_t)u->echo_fb);
        for (k = 0; k < 8; k++) ob(&b.o, (uint32_t)(uint8_t)u->echo_fir[k]);
        o16(&b.o, 0);
        if (u->echo_type) echo_songs++;
        put32(&b.o, song_tab + 4 * (uint32_t)i, rec);
        trk_at = b.o.n;
        for (k = 0; k < u->tracks; k++) { ob(&b.o, (uint32_t)u->track[k].volume | (u->track[k].no_echo ? 0x80u : 0)); ob(&b.o, (uint32_t)(int8_t)u->track[k].pan); }
        align2(&b.o);
        seq_at = b.o.n;
        /* number the blocks in the order the sequence uses them */
        for (k = 0; k < u->seq_len; k++) {
            int sb = u->seq[k] < u->num_blocks ? u->seq[k] : 0;
            if (map[sb] == 0xFFFF) map[sb] = (uint16_t)nb++;
            o16(&b.o, map[sb]);
        }
        blktab_at = b.o.n;
        for (bi = 0; bi < nb; bi++) o32(&b.o, 0);
        for (bi = 0; bi < u->num_blocks; bi++) {
            const Block *bl;
            uint8_t *tmpb;
            uint32_t pos, r, len;
            uint8_t mute[MAX_TRACKS];
            if (map[bi] == 0xFFFF) continue;
            bl = u->blocks[bi];
            if (u->flags & SONGF_PT_START) moves += moved_notes(bl, &nine);
            for (k = 0; k < MAX_TRACKS; k++) mute[k] = (uint8_t)(u->track[k].mute != 0);
            tmpb = (uint8_t *)malloc(2 + (size_t)bl->rows * 2 + (size_t)bl->rows * (1 + (size_t)u->tracks * 8) + 8);
            if (!tmpb) goto done;
            pos = 2 + 2 * (uint32_t)bl->rows;
            tmpb[0] = (uint8_t)(bl->rows >> 8); tmpb[1] = (uint8_t)bl->rows;
            for (r = 0; r < bl->rows; r++) {
                len = pack_row(&b, bl, (int)r, u->tracks, s->instr, mute, tmpb + pos, pc2);
                {       /* a row the block already has is stored once: its offset points there */
                    uint32_t q, at = pos;
                    for (q = 0; q < r; q++) {
                        uint32_t a0 = ((uint32_t)tmpb[2 + 2 * q] << 8) | tmpb[3 + 2 * q];
                        if (a0 + len <= pos && !memcmp(tmpb + a0, tmpb + pos, len)) { at = a0; break; }
                    }
                    tmpb[2 + 2 * r] = (uint8_t)(at >> 8); tmpb[3 + 2 * r] = (uint8_t)at;
                    if (at == pos) pos += len;
                }
                if (pos > 65535) { snprintf(report, (size_t)rlen, "block %d of song %d is too big (64 KB)", bi, i); free(tmpb); goto done; }
            }
            /* the same block twice (in this file) is stored once */
            {
                uint32_t j, found = 0;
                for (j = 0; j < nblk; j++) if (blk_len[j] == pos && !memcmp(b.o.d + blk_off[j], tmpb, pos)) { found = blk_off[j]; break; }
                if (found) { map_off[map[bi]] = found; b.shared_blocks++; }
                else {
                    align2(&b.o);
                    map_off[map[bi]] = b.o.n;
                    if (nblk < 4096) { blk_off[nblk] = b.o.n; blk_len[nblk] = pos; nblk++; }
                    for (r = 0; r < pos; r++) ob(&b.o, tmpb[r]);
                }
            }
            free(tmpb);
        }
        if (nine && !b.o.bad) b.o.d[rec + 26] = 1;
        for (bi = 0; bi < nb; bi++) put32(&b.o, blktab_at + 4 * (uint32_t)bi, map_off[bi]);
        b.o.d[rec] = (uint8_t)(nb >> 8); b.o.d[rec + 1] = (uint8_t)nb;
        put32(&b.o, rec + 12, seq_at); put32(&b.o, rec + 16, blktab_at); put32(&b.o, rec + 20, trk_at);
    }
    /* instruments */
    align2(&b.o);
    for (i = 1; i <= highest; i++) if (used[i]) { inst_rec_off[i] = b.o.n; for (k = 0; k < (moving ? 36 : 28); k++) ob(&b.o, 0); put32(&b.o, inst_tab + 4 * (uint32_t)i, inst_rec_off[i]); }
    for (i = 1; i <= highest; i++) {
        const Instrument *in;
        uint32_t len, ls, ll, j, found = 0xFFFFFFFFu;
        int8_t *buf;
        if (!used[i]) continue;
        in = &s->instr[i];
        len = in->smp.length; ls = in->smp.loop_start; ll = in->smp.loop_len;
        if (ll && ls + ll > len) { ll = ls < len ? len - ls : 0; }
        if (len > 0x1000000u) len = 0x1000000u;
        buf = (int8_t *)malloc(len + 2);
        if (!buf) goto done;
        if (b.half[i]) {
            int16_t *h = (int16_t *)malloc((len / 2 + 1) * sizeof(int16_t));
            if (!h || !ila_downsample(in->smp.data, len, 0, 0, 0x20000, h, len / 2)) { free(h); free(buf); goto done; }
            len /= 2;
            for (j = 0; j < len; j++) buf[j] = (int8_t)(h[j] >> 8);
            free(h);
        } else
        for (j = 0; j < len; j++) { int32_t v = (in->smp.data[j] + 128) >> 8; buf[j] = (int8_t)(v > 127 ? 127 : v); }   /* rounded, not truncated (no -0.5 LSB bias) */
        if (len & 1) buf[len++] = 0;
        ls &= ~1u; ll &= ~1u; if (ll < 4) ll = 0;
        if (ls + ll > len) ll = 0;
        if (!ll) inv[i] = 0;
        for (j = 1; j < (uint32_t)i; j++)
            if (used[j] && !inv[i] && !inv[j] && data_len[j] == len && !memcmp(b.o.d + data_off[j], buf, len)) { found = data_off[j]; break; }
        data_len[i] = len;
        if (found != 0xFFFFFFFFu) { data_off[i] = found; b.shared_samples++; }
        else {
            align2(&b.o);
            data_off[i] = b.o.n;
            for (j = 0; j < len; j++) ob(&b.o, (uint8_t)buf[j]);
            b.sample_bytes += len;
        }
        free(buf);
        if (inv[i]) { loop_at[i] = ls; loop_n[i] = ll; inv[i] = (uint8_t)(1 + (!b.half[i] && sample_loop_twin(&in->smp) && ls == in->smp.loop_start && ll == in->smp.loop_len)); ninv++; }
        sample_start[i] = data_off[i];
        put32(&b.o, inst_rec_off[i], data_off[i]); put32(&b.o, inst_rec_off[i] + 4, len);
        put32(&b.o, inst_rec_off[i] + 8, ls); put32(&b.o, inst_rec_off[i] + 12, ll);
        {   /* the period of C-2 with 8 fraction bits: the whole part at 16, the fraction at 22 */
            uint32_t q = (uint32_t)(pc2[i] * 256.0 + 0.5);
            b.o.d[inst_rec_off[i] + 16] = (uint8_t)(q >> 16); b.o.d[inst_rec_off[i] + 17] = (uint8_t)(q >> 8); b.o.d[inst_rec_off[i] + 22] = (uint8_t)q;
        }
        b.o.d[inst_rec_off[i] + 18] = in->volume > 64 ? 64 : in->volume;
        b.o.d[inst_rec_off[i] + 19] = (uint8_t)(int8_t)in->finetune;
        b.o.d[inst_rec_off[i] + 24] = (uint8_t)(int8_t)in->transpose;
        b.o.d[inst_rec_off[i] + 23] = in->type == INST_CHIP ? 1 : 57;     /* the lowest period: the editor's limit (PT's 113, an octave higher) */
        b.o.d[inst_rec_off[i] + 20] = in->synth ? 0 : in->hold; b.o.d[inst_rec_off[i] + 21] = in->decay;
        if (moving && !b.half[i] && instr_wave(in) && ll && (in->wave_first & ~1u) < ls && (in->wave_step & ~1u)) {
            put32(&b.o, inst_rec_off[i] + 28, in->wave_first & ~1u);
            b.o.d[inst_rec_off[i] + 32] = (uint8_t)(in->wave_step >> 8); b.o.d[inst_rec_off[i] + 33] = (uint8_t)(in->wave_step & ~1u);
            b.o.d[inst_rec_off[i] + 34] = in->wave_wait;
        }
    }
    if (pt) {       /* ProTracker's own periods, one table for each fine tune in use (twice as long for a sample at half its rate) */
        uint32_t at[2][16];
        memset(at, 0, sizeof at);
        for (i = 1; i <= highest; i++) {
            const Instrument *in = &s->instr[i];
            int f = in->finetune & 15, h = b.half[i] != 0;
            if (!used[i] || in->type != INST_SAMPLE || in->synth || in->smp.base_rate != 8287 || in->finetune < -8 || in->finetune > 7) continue;
            if (!at[h][f]) { align2(&b.o); at[h][f] = b.o.n; for (k = 0; k < 36; k++) o16(&b.o, (uint32_t)pt_periods[f][k] << h); }
            if (at[h][f] > 0xFFFFFF || b.o.bad) continue;
            b.o.d[inst_rec_off[i] + 25] = (uint8_t)(at[h][f] >> 16); b.o.d[inst_rec_off[i] + 26] = (uint8_t)(at[h][f] >> 8); b.o.d[inst_rec_off[i] + 27] = (uint8_t)at[h][f];
        }
    }
    if (b.inverts && ninv && !b.o.bad) {     /* 23Fy changes these loops: how they were, for the next start (a word-aligned list, then the copies) */
        uint32_t at, e, j;
        align2(&b.o);
        at = e = b.o.n;
        for (j = 0; j < ninv * 16 + 16; j++) ob(&b.o, 0);
        for (i = 1; i <= highest; i++) {
            if (!used[i] || !inv[i]) continue;
            put32(&b.o, e, data_off[i] + loop_at[i]); put32(&b.o, e + 4, b.o.n); put32(&b.o, e + 8, loop_n[i]);
            if (inv[i] == 2) put32(&b.o, e + 12, data_off[i]);
            e += 16;
            for (j = 0; j < loop_n[i] && !b.o.bad; j++) ob(&b.o, b.o.d[data_off[i] + loop_at[i] + j]);
        }
        for (i = 0; i < nsongs; i++) put32(&b.o, song_rec[i] + 28, at);
    }
    align2(&b.o); ob(&b.o, 0); ob(&b.o, 0);                 /* the last word: silence for Paula's loops (always zero) */
    if (b.o.bad) goto done;
    ok = 1;
    *outp = b.o.d; *sizep = b.o.n;
    if (report && rlen > 0) {
        char *w = report; int left = rlen, nw;
        uint32_t tot = 0;
        nw = snprintf(w, (size_t)left, "ILBK: %d songs, %d instruments, %u bytes (samples %u, %u shared, %u blocks shared)\n", nsongs, ninst, b.o.n, b.sample_bytes, b.shared_samples, b.shared_blocks);
        if (nw > 0 && nw < left) { w += nw; left -= nw; }
        for (i = 0; i < 64; i++) tot += b.dropped[i];
        if (tot) {
            nw = snprintf(w, (size_t)left, "- effects the player does not have, left out (%u):", tot);
            if (nw > 0 && nw < left) { w += nw; left -= nw; }
            for (i = 0; i < 64; i++) if (b.dropped[i]) { nw = snprintf(w, (size_t)left, " %02X x%u", i, b.dropped[i]); if (nw > 0 && nw < left) { w += nw; left -= nw; } }
            nw = snprintf(w, (size_t)left, "\n"); if (nw > 0 && nw < left) { w += nw; left -= nw; }
        }
        (void)tmp;
        if (b.unrolled) { nw = snprintf(w, (size_t)left, "- pattern loops and delays written out: %u more rows\n", b.unrolled); if (nw > 0 && nw < left) { w += nw; left -= nw; } }
        if (b.unsure) { nw = snprintf(w, (size_t)left, "- %u pattern loops start in another pattern or are left by a jump: listen to them, they may repeat other rows\n", b.unsure); if (nw > 0 && nw < left) { w += nw; left -= nw; } }
        if (b.later) { nw = snprintf(w, (size_t)left, "- %u commands (note delay, tempo from 240 BPM, filter, glissando, waveforms) need the game player of IlaMED 0.62 or later\n", b.later); if (nw > 0 && nw < left) { w += nw; left -= nw; } }
        if (moving) { nw = snprintf(w, (size_t)left, "- %d instruments have a moving loop: a player without them plays the windows once and rests on the last\n", moving); if (nw > 0 && nw < left) { w += nw; left -= nw; } }
        if (b.swaps) { nw = snprintf(w, (size_t)left, "- %u instruments without a note change the sound that plays (ProTracker): they need the game player of IlaMED 0.63 or later\n", b.swaps); if (nw > 0 && nw < left) { w += nw; left -= nw; } }
        if (b.retrigs) { nw = snprintf(w, (size_t)left, "- %u retriggers on a row without a note start at once (ProTracker's E9x): they need the game player of IlaMED 0.64 or later\n", b.retrigs); if (nw > 0 && nw < left) { w += nw; left -= nw; } }
        if (b.inverts) { nw = snprintf(w, (size_t)left, "- %u invert loop commands (ProTracker's EFx) need the game player of IlaMED 0.66 or later, and the file in RAM that can be written\n", b.inverts); if (nw > 0 && nw < left) { w += nw; left -= nw; } }
        if (moves) { nw = snprintf(w, (size_t)left, "- %d notes or retriggers start where a 9xx before them left the sample (ProTracker): they need the game player of IlaMED 0.66 or later\n", moves); if (nw > 0 && nw < left) { w += nw; left -= nw; } }
        if (b.bad_jumps) { nw = snprintf(w, (size_t)left, "- %u jumps to a row land on another one (pattern loops and delays there)\n", b.bad_jumps); if (nw > 0 && nw < left) { w += nw; left -= nw; } }
        if (b.dropped_cells) { nw = snprintf(w, (size_t)left, "- %u cells of muted tracks left out\n", b.dropped_cells); if (nw > 0 && nw < left) { w += nw; left -= nw; } }
        if (synth_dropped) { nw = snprintf(w, (size_t)left, "- %d synth instruments play only their first waveform\n", synth_dropped); if (nw > 0 && nw < left) { w += nw; left -= nw; } }
        if (echo_songs) { nw = snprintf(w, (size_t)left, "- %d songs use the editor's echo: give the player a delay line (ilb_set_echo_buffer), or they play dry\n", echo_songs); if (nw > 0 && nw < left) { w += nw; left -= nw; } }
        if (over_period) { nw = snprintf(w, (size_t)left, "- %d instruments are too slow for a 16-bit period (clamped)\n", over_period); if (nw > 0 && nw < left) { w += nw; left -= nw; } }
        if (empty_used) { nw = snprintf(w, (size_t)left, "- %d instruments used in the songs have no sample\n", empty_used); if (nw > 0 && nw < left) { w += nw; left -= nw; } }
        if (paula && b.high_notes) { nw = snprintf(w, (size_t)left, "- %u notes are above what Paula can play (period < 113): they are clamped on the hardware\n", b.high_notes); if (nw > 0 && nw < left) { w += nw; left -= nw; } }
        nw = snprintf(w, (size_t)left, "- %s\n", paula ? "4 tracks or fewer: Paula can play it (flag set)" : "more than 4 tracks: software mixer only");
        if (nw > 0 && nw < left) { w += nw; left -= nw; }
        {   /* the Amiga 500 player (player/ilb_play000.s): 8 tracks at most, a channel with two tracks is mixed */
            int over8 = 0, mixmax = 0, echo68 = 0;
            for (i = 0; i < nsongs; i++) {
                int tr = sv[i]->tracks, mx = tr > 4 ? tr - 4 : 0, k, dry[2] = { 0, 0 };
                if (tr > 8) { over8++; continue; }
                if (sv[i]->echo_type) {           /* the echoed tracks mix into channels 0 and 1; two dry ones on a side mix too */
                    echo68++;
                    for (k = 0; k < tr; k++) if (sv[i]->track[k].no_echo) dry[(k & 3) == 0 || (k & 3) == 3 ? 0 : 1]++;
                    mx = 2 + (dry[0] > 1) + (dry[1] > 1);
                }
                if (mx > mixmax) mixmax = mx;
            }
            if (over8 == nsongs) nw = snprintf(w, (size_t)left, "- Amiga 500 (68000 player): more than 8 tracks, it cannot play %s\n", nsongs > 1 ? "these songs" : "this song");
            else if (!mixmax) nw = snprintf(w, (size_t)left, "- Amiga 500 (68000 player): %d of %d songs play, nothing to mix: about 4%% of a 68000%s\n", nsongs - over8, nsongs, over8 ? "; the others have more than 8 tracks" : "");
            else nw = snprintf(w, (size_t)left, "- Amiga 500 (68000 player, mixing at %u Hz): %d of %d songs play (%d channels mixed at most: about %d%% of a 68000 each)%s%s\n",
                          a500_per ? (unsigned)(PAL_CLOCK / a500_per + 0.5) : 11015u, nsongs - over8, nsongs, mixmax,
                          (int)(14.0 * 322 / (a500_per ? a500_per : 322) + 0.5),
                          over8 ? "; the others have more than 8 tracks" : "", echo68 ? "; the echo mixes the echoed tracks into two channels and costs more" : "");
            (void)nw;
        }
    }
done:
    if (un) for (i = 0; i < nsongs * MAX_BLOCKS; i++) { if (un[i].b) block_free(un[i].b); free(un[i].src); }
    free(un);
    for (i = 0; i < nsongs; i++) { free((void *)sv[i]); sv[i] = NULL; }
    free(scratch); free(blk_off); free(blk_len);
    if (!ok) free(b.o.d);
    if (!ok && report && rlen > 0 && !report[0]) snprintf(report, (size_t)rlen, "cannot bake: out of memory");
    return ok;
}

int bake_save(Song *s, const char *path, char *report, int rlen)
{
    uint8_t *d = NULL;
    uint32_t n = 0;
    FILE *f;
    int ok;
    if (!bake_project(s, &d, &n, report, rlen)) return 0;
    f = fopen(path, "wb");
    ok = f && fwrite(d, 1, n, f) == n;
    if (f) { if (fclose(f)) ok = 0; }
    free(d);
    if (!ok && report && rlen > 0) snprintf(report, (size_t)rlen, "cannot write %s", path);
    return ok;
}
