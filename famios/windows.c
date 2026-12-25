/* IlaMED for FamiOS - the windows beside the main panel, one for each view, as in the AmigaOS version: the block
 * editor, the sequence, the instruments, the mixer, the VGM editor with its three conversion windows, the sample and
 * synth editors, MIDI and the Chip Sample Lab.
 *
 * A view's code draws and listens through app.window, app.rp and app.left to app.bottom. view_bind points them at the
 * view's own window (NULL while it is closed, so that the view draws nothing) and view_unbind puts back what was
 * there. The shell binds a window's view before it gives it an event; what a view offers to the others binds itself.
 *
 * Each window has a message port of its own, as the SDK's helpers expect, but all the ports share one signal: a task
 * has only sixteen, and the sound, MIDI, the plugins and the program's port want theirs.
 * License: GPL-2.0-or-later */
#include <exec/memory.h>
#include <exec/ports.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include "core/core.h"
#include "core/core_option.h"
#include "core/core_refresh.h"
#include "core/core_text.h"
#include <devices/inputevent.h>
#include "winsnap.h"
#include "ilamed.h"

static int midi_keys(UWORD code, UWORD qualifier) { (void)qualifier; return midi_key(code); }
static void sequence_wheel(int down) { sequence_key(down ? RAW_WHEEL_DOWN : RAW_WHEEL_UP, 0); }
static void instruments_wheel(int down) { instruments_key(down ? RAW_WHEEL_DOWN : RAW_WHEEL_UP, 0); }

/* The titles, the places and the order are the AmigaOS version's; the sizes are for FamiOS's larger letters. */
static const struct ViewKind {
    const char *title, *place, *open;       /* the window's title, its place's name on the disk, "it was open" */
    WORD left, top, wide, tall, least_wide, least_tall;
    void (*layout)(void), (*draw)(void), (*move)(LONG x, LONG y), (*release)(void), (*wheel)(int down);
    int (*press)(LONG x, LONG y, UWORD qualifier), (*key)(UWORD code, UWORD qualifier);
    const char *(*tip)(LONG x, LONG y);
} kinds[VIEWS] = {
    {"IlaMED - Block Editor", "IlaMED-Blocks", "OpenBlocks", 0, 0, 1024, 480, 300, 160,
     block_place, block_draw, block_move, block_release, block_wheel, block_press, block_key, block_tip},
    {"IlaMED - Sequence & Blocks", "IlaMED-Sequence", "OpenSequence", 80, 60, 800, 420, 480, 200,
     sequence_place, sequence_draw, sequence_move, sequence_release, sequence_wheel, sequence_press, sequence_key, sequence_tip},
    {"IlaMED - Instruments", "IlaMED-Instruments", "OpenInstruments", 40, 160, 820, 420, 560, 240,
     instruments_place, instruments_draw, instruments_move, instruments_release, instruments_wheel, instruments_press, instruments_key, instruments_tip},
    {"IlaMED - Mixer", "IlaMED-Mixer", "OpenMixer", 100, 80, 860, 440, 560, 220,
     mixer_place, mixer_draw, mixer_move, mixer_release, mixer_wheel, mixer_press, mixer_key, mixer_tip},
    {"IlaMED - VGM Editor", "IlaMED-VGM", "OpenVGM", 100, 60, 900, 560, 480, 260,
     vged_place, vged_draw, vged_move, vged_release, vged_wheel, vged_press, vged_key, vged_tip},
    {"IlaMED - Sample Editor", "IlaMED-Sample", "OpenSample", 40, 100, 900, 440, 480, 280,
     sample_place, sample_draw, sample_move, sample_release, sample_wheel, sample_press, sample_key, sample_tip},
    {"IlaMED - Synth Editor", "IlaMED-Synth", "OpenSynth", 60, 80, 860, 460, 480, 280,
     synth_place, synth_draw, synth_move, synth_release, synth_wheel, synth_press, synth_key, synth_tip},
    {"IlaMED - MIDI", "IlaMED-MIDI", "OpenMIDI", 80, 120, 760, 400, 420, 220,
     midi_place, midi_draw, midi_move, midi_release, midi_wheel, midi_press, midi_keys, midi_tip},
    {"IlaMED - Chip Sample Lab", "IlaMED-ChipLab", "OpenChipLab", 60, 40, 900, 600, 600, 300,
     chiplab_place, chiplab_draw, chiplab_move, chiplab_release, chiplab_wheel, chiplab_press, chiplab_key, chiplab_tip},
    {"IlaMED - VGM to module", "IlaMED-Module", NULL, 120, 80, 760, 420, 440, 220,
     vged_place, vged_draw, vged_move, vged_release, vged_wheel, vged_press, vged_key, vged_tip},
    {"IlaMED - Compact module", "IlaMED-Compact", NULL, 150, 90, 700, 420, 440, 220,
     vged_place, vged_draw, vged_move, vged_release, vged_wheel, vged_press, vged_key, vged_tip},
    {"IlaMED - Instrument fine tune", "IlaMED-FineTune", NULL, 100, 70, 900, 460, 520, 280,
     finetune_place, finetune_draw, finetune_move, finetune_release, finetune_wheel, finetune_press, finetune_key, finetune_tip}};

static struct Window *windows[VIEWS];
static struct MsgPort ports[VIEWS];
static BYTE signal_bit = -1;
static ULONG stale, close_asked;            /* a bit for each view: to draw again, to close, at the end of the loop's pass */

/* ---------------------------------------------------------------- the view whose window app.window is */
static void point(void)
{
    struct Window *const w = app.view >= 0 ? windows[app.view] : NULL;
    app.window = w;
    app.rp = w ? w->RPort : NULL;
    if (!w) return;
    app.left = w->BorderLeft + ui_gap(4);
    app.top = w->BorderTop + ui_gap(4);
    app.right = w->Width - w->BorderRight - 1 - ui_gap(4);
    app.bottom = w->Height - w->BorderBottom - 1 - ui_gap(3);
}
int view_bind(int view)
{
    const int was = app.view;
    app.view = view;
    point();
    return was;
}
void view_unbind(int was)
{
    app.view = was;
    point();
}

struct Window *asking(void) { return app.window ? app.window : app.main; }
struct Window *view_window(int view) { return view >= 0 && view < VIEWS ? windows[view] : NULL; }
int view_is_open(int view) { return view_window(view) != NULL; }
ULONG views_signal(void) { return signal_bit >= 0 ? 1UL << signal_bit : 0; }

/* ---------------------------------------------------------------- drawing */
/* The bound view, whole. A button that changes the window's content is forgotten: when the mouse lets it go it would be
 * drawn again over what took its place. */
static void draw_bound(void)
{
    struct Window *const w = app.window;
    if (!w) return;
    button_forget(app.rp);
    draw_fill(app.rp, w->BorderLeft, w->BorderTop, w->Width - w->BorderRight - 1, w->Height - w->BorderBottom - 1, pen_back);
    stale &= ~(1UL << app.view);
    kinds[app.view].draw();
}
void views_draw(void)
{
    int v;
    for (v = 0; v < VIEWS; ++v)
        if (windows[v]) {
            const int was = view_bind(v);
            draw_bound();
            view_unbind(was);
        }
}
void draw_view(void)
{
    if (app.view >= 0) draw_bound();
    else views_draw();
}
void views_place(void)
{
    int v;
    for (v = 0; v < VIEWS; ++v)
        if (windows[v]) {
            const int was = view_bind(v);
            kinds[v].layout();
            view_unbind(was);
        }
}

/* Something changed that other windows show too: they are drawn again at the end of the loop's pass. The view at work
 * draws itself. */
void views_stale(ULONG views) { stale |= app.view >= 0 ? views & ~(1UL << app.view) : views; }
void views_changed(int what)
{
    switch (what) {
    case CHANGED_CELLS: views_stale(1UL << VIEW_BLOCK | 1UL << VIEW_SEQUENCE); break;
    case CHANGED_BLOCKS: case CHANGED_SONG:
        views_stale(1UL << VIEW_BLOCK | 1UL << VIEW_SEQUENCE | 1UL << VIEW_MIXER | 1UL << VIEW_MIDI); break;
    default: views_stale(1UL << VIEW_INSTRUMENTS | 1UL << VIEW_SAMPLE | 1UL << VIEW_SYNTH); break;
    }
}
/* The current block, position and instrument, which several windows follow: looked at whenever the panel is drawn. */
void views_follow(void)
{
    static LONG block = -1, seq = -1, instr = -1;
    if (block != app.cur_block || seq != app.cur_seq) views_stale(1UL << VIEW_BLOCK | 1UL << VIEW_SEQUENCE);
    if (instr != app.cur_instr) {
        views_stale(1UL << VIEW_INSTRUMENTS | 1UL << VIEW_SYNTH);
        stale |= 1UL << VIEW_SAMPLE;        /* its own < and > change the instrument and leave the drawing to this */
    }
    block = app.cur_block, seq = app.cur_seq, instr = app.cur_instr;
}

/* ---------------------------------------------------------------- refresh, also while a requester waits */
static void refresh_draw(int view)
{
    const int was = view_bind(view);
    app.refreshing = 1;
    draw_bound();
    app.refreshing = 0;
    view_unbind(was);
}
#define REFRESH(v) static void refresh_##v(void) { refresh_draw(v); }
REFRESH(0) REFRESH(1) REFRESH(2) REFRESH(3) REFRESH(4) REFRESH(5) REFRESH(6) REFRESH(7) REFRESH(8) REFRESH(9) REFRESH(10) REFRESH(11)
static void (*const refreshes[VIEWS])(void) = {refresh_0, refresh_1, refresh_2, refresh_3, refresh_4, refresh_5,
                                               refresh_6, refresh_7, refresh_8, refresh_9, refresh_10, refresh_11};
void view_refresh(int view) { if (windows[view]) window_refresh(windows[view], PROGRAM_NAME, refreshes[view]); }

void view_resized(int view)
{
    const int was = view_bind(view);
    if (app.window) {
        kinds[view].layout();
        RefreshWindowFrame(app.window);     /* what was drawn with the old size lies over the new borders */
        draw_bound();
    }
    view_unbind(was);
}

/* ---------------------------------------------------------------- the menus, the same in every window */
/* The strip is the main window's (core_menubar). Intuition lets windows share one, but it is taken off all of them
 * while an item is changed. */
void views_menus(int on)
{
    int v;
    for (v = 0; v < VIEWS; ++v) {
        struct Window *const w = windows[v];
        if (!w) continue;
        if (!on) { if (w->MenuStrip) ClearMenuStrip(w); }
        else if (app.main && app.main->MenuStrip && !w->MenuStrip) ResetMenuStrip(w, app.main->MenuStrip);
    }
}

/* ---------------------------------------------------------------- opening and closing */
/* The first places: the editor under the panel, as wide as the screen (on the Workbench not more than 1024); the
 * instruments beside the panel when there is room; the others a little lower and further right each, over the editor. */
static void first_place(int view, LONG *left, LONG *top, LONG *wide, LONG *tall)
{
    const struct ViewKind *const k = &kinds[view];
    struct Screen *const s = app.screen;
    const struct Window *const m = app.main;
    const int own = (s->Flags & SCREENTYPE) != WBENCHSCREEN;
    const LONG room_top = screen_room_top(s), room_bottom = screen_room_bottom(s), under = m->TopEdge + m->Height;
    *left = k->left, *top = room_top + k->top, *wide = k->wide, *tall = k->tall;
    if (view == VIEW_BLOCK) {
        *left = own ? 0 : m->LeftEdge, *top = under;
        if (own || s->Width - *left < *wide) *wide = s->Width - *left;
        if (own || room_bottom - under < *tall) *tall = room_bottom - under;
    } else if (view == VIEW_INSTRUMENTS && s->Width - (m->LeftEdge + m->Width) >= k->least_wide) {
        *left = m->LeftEdge + m->Width, *top = m->TopEdge;
        if (*wide > s->Width - *left) *wide = s->Width - *left;
        if (*tall < m->Height) *tall = m->Height;
    } else if (view != VIEW_INSTRUMENTS) *left += m->LeftEdge, *top += m->Height / 2;
    if (*wide < k->least_wide) *wide = k->least_wide;
    if (*tall < k->least_tall) *tall = k->least_tall;
    if (*wide > s->Width) *wide = s->Width;
    if (*tall > room_bottom - room_top) *tall = room_bottom - room_top;
    if (*left + *wide > s->Width) *left = s->Width - *wide;
    if (*top + *tall > room_bottom) *top = room_bottom - *tall;
    if (*top < room_top) *top = room_top;
}

static struct Window *open_window(int view)
{
    const struct ViewKind *const k = &kinds[view];
    struct MsgPort *const port = &ports[view];
    struct Window *w;
    LONG left, top, wide, tall;
    if (signal_bit < 0 && (signal_bit = AllocSignal(-1)) < 0) return NULL;
    first_place(view, &left, &top, &wide, &tall);
    w = OpenWindowTags(NULL, WA_Left, left, WA_Top, top, WA_Width, wide, WA_Height, tall, WA_Title, (ULONG)k->title,
                       WA_DragBar, TRUE, WA_DepthGadget, TRUE, WA_CloseGadget, TRUE, WA_SizeGadget, TRUE, WA_SizeBBottom, TRUE,
                       WA_MinWidth, k->least_wide < wide ? k->least_wide : wide, WA_MinHeight, k->least_tall < tall ? k->least_tall : tall,
                       WA_MaxWidth, -1, WA_MaxHeight, -1, WA_Activate, TRUE, WA_NewLookMenus, TRUE, WA_ReportMouse, TRUE,
                       window_refresh_tag(), TRUE, WA_PubScreen, (ULONG)app.screen, WA_IDCMP, 0, TAG_DONE);
    if (!w) return NULL;
    bytes_fill(port, 0, sizeof *port);
    port->mp_Node.ln_Type = NT_MSGPORT;
    port->mp_Flags = PA_SIGNAL;
    port->mp_SigBit = (UBYTE)signal_bit;
    port->mp_SigTask = FindTask(NULL);
    port->mp_MsgList.lh_Head = (struct Node *)&port->mp_MsgList.lh_Tail;       /* an empty list */
    port->mp_MsgList.lh_TailPred = (struct Node *)&port->mp_MsgList.lh_Head;
    w->UserPort = port;
    if (!ModifyIDCMP(w, IDCMP_CLOSEWINDOW | IDCMP_NEWSIZE | IDCMP_CHANGEWINDOW | IDCMP_REFRESHWINDOW | IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE | IDCMP_RAWKEY |
                            IDCMP_INTUITICKS | IDCMP_ACTIVEWINDOW | IDCMP_INACTIVEWINDOW | IDCMP_MENUPICK)) {
        w->UserPort = NULL;
        CloseWindow(w);
        return NULL;
    }
    return w;
}

/* The view's window opened, or brought to the front. */
void set_view(int view)
{
    struct Window *w;
    int was;
    if (view < 0 || view >= VIEWS || !app.main) return;
    close_asked &= ~(1UL << view);
    app.focus = view;
    if (windows[view]) {
        WindowToFront(windows[view]);
        ActivateWindow(windows[view]);
        return;
    }
    if (!(w = open_window(view))) { say("The window could not be opened: memory may be short."); return; }
    windows[view] = w;
    was = view_bind(view);
    SetFont(app.rp, app.info->dri_Font);
    SetDrMd(app.rp, JAM1);
    window_keep_drawn(w, PROGRAM_NAME, refreshes[view]);      /* as many as the SDK has room for */
    kinds[view].layout();
    draw_bound();
    view_unbind(was);
    screen_place_restore(w, kinds[view].place);               /* comes as a new size, a moment later */
    views_menus(1);
    menus_now();
}

/* Closed at the end of the loop's pass: the view may be at work now. */
void view_close_ask(int view) { if (view >= 0) close_asked |= 1UL << view; }
void view_toggle(int view)
{
    if (view_is_open(view)) view_close_ask(view);
    else set_view(view);
}

/* the place each window had after its last move (VIEWS: the panel), and those not to be saved */
static SnapBox last_box[VIEWS + 1];
static UBYTE last_known[VIEWS + 1], forget[VIEWS];

static void close_window(int view)
{
    struct Window *const w = windows[view];
    struct IntuiMessage *m;
    int was;
    if (!w) return;
    was = view_bind(view);
    kinds[view].release();
    if (view == VIEW_CHIPLAB) chiplab_leave();
    if (view == VIEW_FINETUNE) finetune_leave();
    if (view == VIEW_SAMPLE) { audio_lock(); player_audition_off(&app.player); audio_unlock(); }   /* no Stop left in sight */
    view_unbind(was);
    tooltip_hide();
    if (!forget[view]) screen_place_keep(w, kinds[view].place);     /* not saved: the place saved before stays */
    forget[view] = 0;
    window_keep_drawn(w, PROGRAM_NAME, NULL);
    button_forget(w->RPort);
    if (w->MenuStrip) ClearMenuStrip(w);
    /* The port is ours: its messages are answered and the window forgets it before it closes (intuition.doc). */
    Forbid();
    while ((m = (struct IntuiMessage *)GetMsg(w->UserPort))) ReplyMsg(&m->ExecMessage);
    w->UserPort = NULL;
    ModifyIDCMP(w, 0);
    Permit();
    CloseWindow(w);
    windows[view] = NULL;
    if (app.view == view) point();
    if (app.focus == view) app.focus = VIEW_BLOCK;
}

/* The end of a pass of the loop: windows closed, then those drawn again that show something changed. */
void views_settle(void)
{
    int v;
    if (close_asked) {
        for (v = 0; v < VIEWS; ++v) if (close_asked & 1UL << v) close_window(v);
        close_asked = 0;
        menus_now();
    }
    for (v = 0; stale && v < VIEWS; ++v)
        if (stale & 1UL << v) {
            const int was = view_bind(v);
            if (app.window) kinds[v].draw();
            view_unbind(was);
            stale &= ~(1UL << v);
        }
    stale = 0;
}

/* At the start the windows open the last time; the block editor the first time. */
void views_open(void)
{
    int v;
    for (v = 0; v < VIEWS; ++v)             /* the block editor first: the others lie over it */
        if (kinds[v].open && option_on(PROGRAM_NAME, kinds[v].open, v == VIEW_BLOCK)) set_view(v);
    if (windows[VIEW_BLOCK]) {
        app.focus = VIEW_BLOCK;
        ActivateWindow(windows[VIEW_BLOCK]);
    }
}
void views_close(void)
{
    int v;
    for (v = 0; v < VIEWS; ++v) {
        if (kinds[v].open && option_on(PROGRAM_NAME, kinds[v].open, v == VIEW_BLOCK) != (windows[v] != NULL))
            option_set(PROGRAM_NAME, kinds[v].open, windows[v] != NULL);
        close_window(v);
    }
    if (signal_bit >= 0) FreeSignal(signal_bit);
    signal_bit = -1;
}

/* ---------------------------------------------------------------- events, given to the bound view */
int view_press(LONG x, LONG y, UWORD qualifier) { return kinds[app.view].press(x, y, qualifier); }
void view_move(LONG x, LONG y) { kinds[app.view].move(x, y); }
void view_release(void) { kinds[app.view].release(); }
void view_wheel(int down) { kinds[app.view].wheel(down); }
int view_key(UWORD code, UWORD qualifier) { return kinds[app.view].key(code, qualifier); }
const char *view_tip(LONG x, LONG y) { return app.view >= 0 ? kinds[app.view].tip(x, y) : NULL; }
/* The right button, the menus' elsewhere: over the wave of the Sample Editor and of the fine tune view it sets the loop's
 * end; anywhere else it stops a note of the keys (or the audition) while one is heard, and opens the menus when none is */
static int on_wave(LONG x, LONG y)
{
    return (app.view == VIEW_SAMPLE && sample_right_wanted(x, y)) || (app.view == VIEW_FINETUNE && finetune_right_wanted(x, y));
}
int view_right_wanted(LONG x, LONG y) { return on_wave(x, y) || preview_sounding(); }
void view_right_press(LONG x, LONG y)
{
    if (!on_wave(x, y)) { if (preview_sounding()) preview_stop(); }
    else if (app.view == VIEW_SAMPLE) sample_right_press(x, y);
    else finetune_right_press(x, y);
}

/* ---------------------------------------------------------------- snapping, fitting, size gadgets off the screen */
static struct Window *win_of(int k) { return k == VIEWS ? app.main : windows[k]; }
static SnapBox box_of(const struct Window *w) { SnapBox b; b.x = w->LeftEdge; b.y = w->TopEdge; b.w = w->Width; b.h = w->Height; return b; }
static SnapBox room(void)
{
    SnapBox a;
    a.x = 0; a.y = screen_room_top(app.screen); a.w = app.screen->Width; a.h = screen_room_bottom(app.screen) - a.y;
    return a;
}

void views_box_changed(int view, UWORD qualifier)
{
    const int me = view == VIEW_NONE ? VIEWS : view;
    struct Window *const w = win_of(me);
    SnapBox o[VIEWS + 1], before[VIEWS + 1], r, old;
    int ok[VIEWS + 1], n = 0, k, resized;
    if (!w) return;
    if (me < VIEWS) forget[me] = 0;
    r = box_of(w);
    old = last_box[me];
    if (!last_known[me] || (qualifier & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT))) { last_box[me] = r; last_known[me] = 1; return; }
    resized = (old.w != r.w || old.h != r.h) && old.x == r.x && old.y == r.y;
    for (k = 0; k <= VIEWS; ++k) if (k != me && win_of(k)) { ok[n] = k; o[n] = box_of(win_of(k)); n++; }
    if (resized) {
        SnapBox f[VIEWS + 1];
        int mw[VIEWS + 1], mh[VIEWS + 1], m = 0;
        for (k = 0; k < n; ++k) {
            const int glued = (o[k].x == old.x + old.w && o[k].y < old.y + old.h && old.y < o[k].y + o[k].h) ||
                              (o[k].y == old.y + old.h && o[k].x < old.x + old.w && old.x < o[k].x + o[k].w);
            if (!glued) f[m++] = o[k];
            mw[k] = win_of(ok[k])->MinWidth, mh[k] = win_of(ok[k])->MinHeight;
            if (ok[k] == VIEWS) mw[k] = o[k].w, mh[k] = o[k].h;        /* the panel keeps its size */
        }
        winsnap_size(&r, f, m, room(), 12, w->MinWidth, w->MinHeight);
        bytes_copy(before, o, sizeof(SnapBox) * n);
        if (winsnap_glue(old, &r, o, mw, mh, n))
            for (k = 0; k < n; ++k)
                if (before[k].x != o[k].x || before[k].y != o[k].y || before[k].w != o[k].w || before[k].h != o[k].h) {
                    ChangeWindowBox(win_of(ok[k]), o[k].x, o[k].y, o[k].w, o[k].h);
                    last_box[ok[k]] = o[k]; last_known[ok[k]] = 1;
                }
    } else {
        winsnap_move(&r, o, n, room(), 12);
        if (r.x + r.w > app.screen->Width) r.x = app.screen->Width - r.w;
        if (r.y + r.h > app.screen->Height) r.y = app.screen->Height - r.h;
        if (r.x < 0) r.x = 0;
        if (r.y < 0) r.y = 0;
    }
    if (r.x != w->LeftEdge || r.y != w->TopEdge || r.w != w->Width || r.h != w->Height)
        ChangeWindowBox(w, r.x, r.y, r.w, r.h);         /* comes back as another IDCMP_CHANGEWINDOW, already in place */
    last_box[me] = r;
}

static void fit_one(int me, SnapBox *r, const SnapBox *o, int n)
{
    struct Window *const w = win_of(me);
    winsnap_fit(r, o, n, room());
    if (r->w < w->MinWidth) r->w = w->MinWidth;
    if (r->h < w->MinHeight) r->h = w->MinHeight;
}

void views_fit(int view)
{
    SnapBox o[VIEWS + 1], r;
    int k, n = 0;
    if (view < 0 || view >= VIEWS || !windows[view]) return;      /* the panel keeps its size */
    for (k = 0; k <= VIEWS; ++k) if (k != view && win_of(k)) o[n++] = box_of(win_of(k));
    r = box_of(windows[view]);
    fit_one(view, &r, o, n);
    ChangeWindowBox(windows[view], r.x, r.y, r.w, r.h);
}

void views_fit_all(void)
{
    SnapBox b[VIEWS + 1], o[VIEWS + 1];
    int l[VIEWS + 1], i, j, k, n = 0;
    for (k = 0; k <= VIEWS; ++k) if (win_of(k)) { l[n] = k; b[n] = box_of(win_of(k)); n++; }
    for (i = 1; i < n; ++i) {                           /* from the top left one on */
        const int v = l[i]; const SnapBox vb = b[i];
        for (j = i - 1; j >= 0 && (b[j].y > vb.y || (b[j].y == vb.y && b[j].x > vb.x)); --j) l[j + 1] = l[j], b[j + 1] = b[j];
        l[j + 1] = v, b[j + 1] = vb;
    }
    for (i = 0; i < n; ++i) {
        int m = 0;
        if (l[i] == VIEWS) continue;
        for (k = 0; k < n; ++k) if (k != i) o[m++] = b[k];
        fit_one(l[i], &b[i], o, m);
    }
    for (i = 0; i < n; ++i) if (l[i] != VIEWS) ChangeWindowBox(win_of(l[i]), b[i].x, b[i].y, b[i].w, b[i].h);
}

void views_check_out(void)
{
    SnapBox scr;
    int v;
    char text[200];
    scr.x = 0, scr.y = 0, scr.w = app.screen->Width, scr.h = app.screen->Height;
    for (v = 0; v < VIEWS; ++v) {
        struct Window *const w = windows[v];
        if (!w || !winsnap_size_box_out(box_of(w), scr, w->BorderBottom > 4 ? w->BorderBottom : 10)) continue;
        {
            char *t = text, *const end = text + sizeof text;
            text[0] = 0;
            t = add_text_room(t, end, "The size gadget of the window\n\"");
            t = add_text_room(t, end, kinds[v].title);
            add_text_room(t, end, "\"\nis outside the screen.\n\nSave its place and size anyway?");
        }
        if (ask_yes(app.main, PROGRAM_NAME, text, "Save it|Don't save it") != 1) forget[v] = 1;
    }
}
