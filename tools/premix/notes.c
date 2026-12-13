/* What IlaMED's VGM conversion sees, for the comparison with the prototype (cmpnotes.py): N t0 t1 voice midi vol patch hz | G grids.
 * It includes the converter to reach its static functions. */
#include "../../core/vgm/vgm2song.c"
int main(int c, char **a)
{
    uint32_t n, s, e, ph = 0, g, b; uint8_t *d = ila_load_file(a[1], &n); VgmFile v, opl; const VgmFile *w; char err[96]; V2SOptions o; static V2SReport r; Ctx *x = (Ctx *)calloc(1, sizeof *x); int i;
    if (c < 2 || !d || !vgm_parse(&v, d, n, err, sizeof err)) return 1;
    v2s_defaults(&o); w = as_opl2(&v, &opl); x->v = w; x->info = r.chan; x->opt = &o; range_of(w, &o, &s, &e); collect(x, w, s, e);
    for (i = 0; i < x->nchan; i++) printf("C %d %s %d\n", i, r.chan[i].name, r.chan[i].notes);
    for (i = 0; i < x->nnotes; i++) { Note *q = &x->notes[i]; printf("N %u %u %d %d %d %d %.3f\n", q->t0, q->t1, q->chan, q->midi, q->vol, q->ins, q->fp); }
    g = detect_grid(x); b = beat_row(x, s, &ph); printf("G %u %u %u %u %u\n", g, fine_row(g, e - s, NULL), b, ph, e - s);
    return 0;
}
