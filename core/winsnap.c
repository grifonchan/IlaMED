/*
 * IlaMED - window placement shared by the front ends: snapping and filling the free space (see winsnap.h).
 * License: GPL-2.0-or-later
 */
#include "winsnap.h"

static int iabs(int v) { return v < 0 ? -v : v; }
/* the spans a..a+al and b..b+bl overlap, or come within d of each other */
static int near_span(int a, int al, int b, int bl, int d) { return a < b + bl + d && b < a + al + d; }

/* the candidate nearest to v, if within dist: the new value, else v */
static void take(int v, int c, int dist, int *best, int *bd)
{
    int d = iabs(c - v);
    if (d <= dist && d < *bd) { *best = c; *bd = d; }
}

void winsnap_move(SnapBox *r, const SnapBox *o, int n, SnapBox area, int dist)
{
    int i, best, bd;
    /* horizontally: the area's sides, beside a window at the same height, lined up with one above or below */
    best = r->x; bd = dist + 1;
    take(r->x, area.x, dist, &best, &bd);
    take(r->x, area.x + area.w - r->w, dist, &best, &bd);
    for (i = 0; i < n; i++) {
        if (near_span(r->y, r->h, o[i].y, o[i].h, 0)) {
            take(r->x, o[i].x + o[i].w, dist, &best, &bd);      /* our left side on its right side */
            take(r->x, o[i].x - r->w, dist, &best, &bd);        /* our right side on its left side */
        }
        if (near_span(r->y, r->h, o[i].y, o[i].h, dist) && near_span(r->x, r->w, o[i].x, o[i].w, 0)) {
            take(r->x, o[i].x, dist, &best, &bd);               /* left sides lined up */
            take(r->x, o[i].x + o[i].w - r->w, dist, &best, &bd);
        }
    }
    r->x = best;
    /* vertically, the same with the place just found */
    best = r->y; bd = dist + 1;
    take(r->y, area.y, dist, &best, &bd);
    take(r->y, area.y + area.h - r->h, dist, &best, &bd);
    for (i = 0; i < n; i++) {
        if (near_span(r->x, r->w, o[i].x, o[i].w, 0)) {
            take(r->y, o[i].y + o[i].h, dist, &best, &bd);
            take(r->y, o[i].y - r->h, dist, &best, &bd);
        }
        if (near_span(r->x, r->w, o[i].x, o[i].w, dist) && near_span(r->y, r->h, o[i].y, o[i].h, 0)) {
            take(r->y, o[i].y, dist, &best, &bd);
            take(r->y, o[i].y + o[i].h - r->h, dist, &best, &bd);
        }
    }
    r->y = best;
}

void winsnap_size(SnapBox *r, const SnapBox *o, int n, SnapBox area, int dist, int min_w, int min_h)
{
    int i, best, bd, e;
    e = r->x + r->w; best = e; bd = dist + 1;
    take(e, area.x + area.w, dist, &best, &bd);
    for (i = 0; i < n; i++) {
        if (near_span(r->y, r->h, o[i].y, o[i].h, 0) && o[i].x >= r->x) take(e, o[i].x, dist, &best, &bd);
        if (near_span(r->y, r->h, o[i].y, o[i].h, dist)) take(e, o[i].x + o[i].w, dist, &best, &bd);
    }
    if (best - r->x >= min_w) r->w = best - r->x;
    e = r->y + r->h; best = e; bd = dist + 1;
    take(e, area.y + area.h, dist, &best, &bd);
    for (i = 0; i < n; i++) {
        if (near_span(r->x, r->w, o[i].x, o[i].w, 0) && o[i].y >= r->y) take(e, o[i].y, dist, &best, &bd);
        if (near_span(r->x, r->w, o[i].x, o[i].w, dist)) take(e, o[i].y + o[i].h, dist, &best, &bd);
    }
    if (best - r->y >= min_h) r->h = best - r->y;
}

static int covers(SnapBox a, SnapBox b) { return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h; }

/* grow sideways (horiz 1) or up and down, against the windows that do not cover it now */
static void grow(SnapBox *r, const SnapBox *o, int n, SnapBox area, const SnapBox *now, int horiz)
{
    int i, lo = horiz ? area.x : area.y, hi = horiz ? area.x + area.w : area.y + area.h;
    for (i = 0; i < n; i++) {
        if (covers(*now, o[i])) continue;
        if (horiz) {
            if (!(r->y < o[i].y + o[i].h && o[i].y < r->y + r->h)) continue;
            if (o[i].x + o[i].w <= r->x && o[i].x + o[i].w > lo) lo = o[i].x + o[i].w;
            if (o[i].x >= r->x + r->w && o[i].x < hi) hi = o[i].x;
        } else {
            if (!(r->x < o[i].x + o[i].w && o[i].x < r->x + r->w)) continue;
            if (o[i].y + o[i].h <= r->y && o[i].y + o[i].h > lo) lo = o[i].y + o[i].h;
            if (o[i].y >= r->y + r->h && o[i].y < hi) hi = o[i].y;
        }
    }
    if (horiz) { if (lo < r->x) { r->w += r->x - lo; r->x = lo; } if (hi > r->x + r->w) r->w = hi - r->x; }
    else { if (lo < r->y) { r->h += r->y - lo; r->y = lo; } if (hi > r->y + r->h) r->h = hi - r->y; }
}

void winsnap_fit(SnapBox *r, const SnapBox *o, int n, SnapBox area)
{
    /* both orders, sideways first or up and down first: the larger */
    SnapBox a = *r, b = *r, now = *r;
    grow(&a, o, n, area, &now, 1); grow(&a, o, n, area, &now, 0);
    grow(&b, o, n, area, &now, 0); grow(&b, o, n, area, &now, 1);
    *r = (long)a.w * a.h >= (long)b.w * b.h ? a : b;
}

int winsnap_size_box_out(SnapBox r, SnapBox area, int box)
{
    return r.x + r.w > area.x + area.w || r.y + r.h > area.y + area.h || r.x + r.w - box < area.x || r.y + r.h - box < area.y;
}

static int ov(int a, int al, int b, int bl) { return a < b + bl && b < a + al; }

int winsnap_glue(SnapBox old, SnapBox *now, SnapBox *o, const int *min_w, const int *min_h, int n)
{
    int i, moved = 0, oR = old.x + old.w, oB = old.y + old.h;
    /* first hold the new edges back where a glued window would get too small */
    for (i = 0; i < n; i++) {
        if (ov(old.y, old.h, o[i].y, o[i].h)) {
            if (o[i].x == oR && now->x + now->w > o[i].x + o[i].w - min_w[i]) now->w = o[i].x + o[i].w - min_w[i] - now->x;
            if (o[i].x + o[i].w == old.x && now->x < o[i].x + min_w[i]) { now->w -= o[i].x + min_w[i] - now->x; now->x = o[i].x + min_w[i]; }
        }
        if (ov(old.x, old.w, o[i].x, o[i].w)) {
            if (o[i].y == oB && now->y + now->h > o[i].y + o[i].h - min_h[i]) now->h = o[i].y + o[i].h - min_h[i] - now->y;
            if (o[i].y + o[i].h == old.y && now->y < o[i].y + min_h[i]) { now->h -= o[i].y + min_h[i] - now->y; now->y = o[i].y + min_h[i]; }
        }
    }
    for (i = 0; i < n; i++) {
        SnapBox b = o[i];
        if (ov(old.y, old.h, b.y, b.h)) {
            if (b.x == oR && now->x + now->w != oR) { int e = b.x + b.w; b.x = now->x + now->w; b.w = e - b.x; }
            else if (b.x + b.w == old.x && now->x != old.x) b.w = now->x - b.x;
        }
        if (ov(old.x, old.w, b.x, b.w)) {
            if (b.y == oB && now->y + now->h != oB) { int e = b.y + b.h; b.y = now->y + now->h; b.h = e - b.y; }
            else if (b.y + b.h == old.y && now->y != old.y) b.h = now->y - b.y;
        }
        if (b.x != o[i].x || b.y != o[i].y || b.w != o[i].w || b.h != o[i].h) { o[i] = b; moved++; }
    }
    return moved;
}
