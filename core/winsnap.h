/*
 * IlaMED - window placement shared by the front ends (desktop, AmigaOS, FamiOS): windows that come near each other
 * or the screen's edges snap to them, a window grows to fill the free space around it, and whether a window's size
 * box lies outside the screen. Plain rectangles, no system calls.
 * License: GPL-2.0-or-later
 */
#ifndef WINSNAP_H
#define WINSNAP_H

typedef struct { int x, y, w, h; } SnapBox;

/* a window being moved: its edges within dist of the area's edges or of another window's edges go to them
 * (side by side, or lined up with a window above or below it). o: the other open windows */
void winsnap_move(SnapBox *r, const SnapBox *o, int n, SnapBox area, int dist);
/* a window being resized by its bottom right corner: the right and bottom edges snap the same way */
void winsnap_size(SnapBox *r, const SnapBox *o, int n, SnapBox area, int dist, int min_w, int min_h);
/* as large as it can be, horizontally and vertically, without covering the others (those it already covers do
 * not count) and inside the area */
void winsnap_fit(SnapBox *r, const SnapBox *o, int n, SnapBox area);
/* a window resized from now on (old: before; *now: after) pushes the windows glued to the edges it moved: one
 * that touched its right side keeps its own right side and starts where *now ends (larger or smaller), and so on
 * for the other three sides. min_w, min_h: each other window's least size; *now is held back so that none goes
 * under it. o is changed; returns how many of them moved */
int winsnap_glue(SnapBox old, SnapBox *now, SnapBox *o, const int *min_w, const int *min_h, int n);
/* 1 = the window's size box (its bottom right corner, box pixels square) is not all inside the area */
int winsnap_size_box_out(SnapBox r, SnapBox area, int box);

#endif
