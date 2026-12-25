/*
 * IlaMED - a sample's wave drawn in a window (Sample Editor, Instrument fine tune)
 * License: GPL-2.0-or-later
 */
#ifndef ILA_AMIGA_WAVE_H
#define ILA_AMIGA_WAVE_H

#include "../ila_amiga.h"

typedef struct {
    WORD     x, y, w, h;   /* the rect in the window */
    uint32_t vs, vlen;     /* the frames shown */
    BYTE     drag;         /* a loop marker held: 1 the start, 2 the end */
    WORD     cur_x;        /* the play cursor drawn (complemented), -1 = none */
} AWave;

void     wave_all(AWave *v, const Sample *s);
/* the wave, the range a-b shaded, the loop shaded with its markers; the play cursor is drawn again after */
void     wave_draw(struct RastPort *rp, AWave *v, const Sample *s, uint32_t a, uint32_t b);
uint32_t wave_frame(const AWave *v, const Sample *s, WORD x);
BOOL     wave_inside(const AWave *v, WORD mx, WORD my);
/* a click near a loop marker in sight: it is held (TRUE) */
BOOL     wave_grab(AWave *v, const Sample *s, WORD mx, WORD my);
/* A loop point (0 the start, 1 the end) moved, the sound playing over and over following it if it is this sample's
 * (they take the audio lock). TRUE = the loop changed.
 * wave_set: to a frame; wave_drag: the held marker to the pointer; wave_click: the point to the pointer, then held.
 * wave_key: Cursor Left/Right the start by one frame, with Shift the end, with Ctrl to the next rising zero crossing;
 * -1 = not one of these keys. */
BOOL     wave_set(Instrument *in, int which, uint32_t to, int continuous);
BOOL     wave_drag(AWave *v, Instrument *in, WORD mx, int continuous);
BOOL     wave_click(AWave *v, Instrument *in, int which, WORD mx, int continuous);
int      wave_key(Instrument *in, UWORD code, UWORD qual, int continuous);
/* zoom: dir > 0 in, < 0 out, about the frame under x (-1 = the middle); the wheel (NewMouse 0x7A / 0x7B), TRUE = it was */
void     wave_zoom(AWave *v, const Sample *s, int dir, LONG x);
BOOL     wave_wheel(AWave *v, const Sample *s, UWORD code, WORD mx);
/* the scroller under the wave, set from the view, and the view from its position */
void     wave_scroller(struct Window *win, struct Gadget *g, const AWave *v, const Sample *s);
void     wave_scrolled(AWave *v, const Sample *s, UWORD top);
/* the right button: the window's own on the wave (loop end), the menus elsewhere */
void     wave_rmb(struct Window *win, const AWave *v, WORD mx, WORD my);
/* the frame the audition voice plays in s, -1 = it plays something else or nothing */
long     wave_play_pos(const Sample *s);
void     wave_cursor(struct RastPort *rp, AWave *v, long play);   /* -1 = taken away */

#endif
