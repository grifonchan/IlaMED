/*
 * IlaMED desktop - a sample's wave on screen (Sample Editor, Instrument fine tune)
 * License: GPL-2.0-or-later
 */
#ifndef ILA_DESKTOP_WAVE_H
#define ILA_DESKTOP_WAVE_H

#include "dapp.h"

typedef struct {
    uint32_t vs, vlen;     /* the frames shown */
    int      drag;         /* a loop marker held: 1 the start, 2 the end */
} WaveView;

void     wave_all(WaveView *v, const Sample *s);
/* the wave in wr, the range a-b shaded, the loop with its markers, play = the frame playing (-1 = none) */
void     wave_draw(Rect wr, const Sample *s, WaveView *v, uint32_t a, uint32_t b, long play);
int      wave_zoom(Rect wr, const Sample *s, WaveView *v);         /* the wheel: 1 = zoomed */
/* the loop's markers dragged: 1 = the mouse is theirs (the caller leaves the click), *changed = the loop moved.
 * Call it under the audio lock when the sample is the song's. */
int      wave_loop_mouse(Rect wr, Sample *s, WaveView *v, int *changed);
void     wave_zoom_by(WaveView *v, const Sample *s, int in);     /* Zoom + / Zoom -, about the middle of the view */
void     wave_scroll(Rect sc, const Sample *s, WaveView *v);      /* the bar under the wave: drag to move the view */
/* the mouse buttons on the wave: right = the loop's end there; left (left_too) = its start. 1 = the loop moved */
int      wave_loop_click(Rect wr, Sample *s, WaveView *v, int left_too);
/* the keys: Left / Right move the loop's start a frame, with Shift its end; with Ctrl to the next rising zero crossing.
 * 0 = not such a key, 1 = taken, 2 = taken and the loop may have moved. Under the audio lock for the song's samples */
int      wave_loop_key(Sample *s, const SDL_KeyboardEvent *e);
uint32_t wave_frame_at(Rect wr, const Sample *s, const WaveView *v, int x);
int      wave_x_of(Rect wr, const WaveView *v, uint32_t f);

#endif
