/*
 * IlaMED desktop - pull-down menus: a bar across the top of the screen with
 * the Amiga version's menus (Project, Windows, Settings, MIDI), plus the
 * desktop-only settings (quality, font, zoom, full screen).
 *
 * A click on a title opens its menu, a click on an item runs it; pressing on
 * a title, dragging to an item and releasing works too. While a menu is open
 * the windows below see no mouse and no keys: Esc closes, the arrows move,
 * Return picks. F10 opens the first menu.
 *
 * Every item calls the same function as the panel button or the Ctrl key.
 * License: GPL-2.0-or-later
 */
#include "dapp.h"
#include <stdio.h>
#include <string.h>

enum {
    M_NONE, M_VGM_BATCH, M_NEW, M_LOAD, M_SAVE, M_SAVEAS, M_EXPORT, M_SAMPLE, M_SONG_NEXT, M_SONG_PREV, M_SONG_ADD, M_SONG_DEL,
    M_ABOUT, M_QUIT,
    M_WMAIN, M_WTRACKER, M_WINSTR, M_WCHIPLAB, M_WVGM, M_WSEQ, M_WMIXER, M_WSAMPLE, M_WSYNTH, M_WMIDI, M_WEXPORT,
    M_WPLUGINS, M_RESET_LAYOUT, M_FIT_ONE, M_FIT_ALL,
    M_EXTCOLS, M_EDIT, M_FOLLOW, M_KEYSYNTH, M_FULLSCREEN, M_SAVEPREFS,
    M_MIDI_IN, M_MIDI_VOL, M_MIDI_KEYUP, M_MIDI_THRU, M_MIDI_KILLCC, M_MIDI_RESET, M_MIDI_FULLRESET,
    M_EX_WAV, M_EX_STREAM4, M_EX_STREAM8, M_EX_SPEECH, M_EX_MOD, M_EX_MED, M_EX_ILB,
    M_QUALITY = 100,    /* + MIX_INTERP_* */
    M_FONT = 120,       /* + font index */
    M_ZOOM = 140,       /* + 1..4 */
    M_MIDI_CH = 160     /* + 0 (all) .. 16 */
};

/* submenus */
enum { SUB_NONE, SUB_QUALITY, SUB_FONT, SUB_ZOOM, SUB_MIDICH, SUB_EXPORT, SUB_FIT };

#define MI_SEP   1
#define MI_CHECK 2      /* draws a tick when on */

typedef struct {
    char label[40];
    const char *key;
    int id, flags, on, sub;
} MItem;

#define MAX_ITEMS 24
static const char *const titles[] = { "Project", "Windows", "Settings", "MIDI" };
#define NTITLES ((int)(sizeof(titles) / sizeof(titles[0])))

static int open_menu = -1, hover = -1, sub_open = -1, sub_hover = -1;
static int mask_frame;          /* the mouse event of this frame belonged to the menus */
static int real_mx, real_my;    /* the pointer, hidden from the windows while they draw */

static int add(MItem *it, int n, const char *label, const char *key, int id, int flags, int on, int sub)
{
    if (n >= MAX_ITEMS) return n;
    snprintf(it[n].label, sizeof(it[n].label), "%s", label);
    it[n].key = key; it[n].id = id; it[n].flags = flags; it[n].on = on; it[n].sub = sub;
    return n + 1;
}
#define ITEM(l, k, id) n = add(it, n, l, k, id, 0, 0, SUB_NONE)
#define CHECK(l, k, id, on) n = add(it, n, l, k, id, MI_CHECK, on, SUB_NONE)
#define SUBM(l, s) n = add(it, n, l, NULL, M_NONE, 0, 0, s)
#define SEP() n = add(it, n, "", NULL, M_NONE, MI_SEP, 0, SUB_NONE)

static int build(int menu, MItem *it)
{
    int n = 0;
    switch (menu) {
    case 0:
        ITEM("New", "Ctrl-N", M_NEW);
        ITEM("Load...", "Ctrl-O", M_LOAD);
        ITEM("Save", "Ctrl-S", M_SAVE);
        ITEM("Save As...", "Ctrl-Shift-S", M_SAVEAS);
        SUBM("Export", SUB_EXPORT);
        ITEM("Export window...", "Ctrl-E", M_EXPORT);
        ITEM("Load sample...", NULL, M_SAMPLE);
        ITEM("Import VGM files as songs...", NULL, M_VGM_BATCH);
        SEP();
        ITEM("Next song", NULL, M_SONG_NEXT);
        ITEM("Previous song", NULL, M_SONG_PREV);
        ITEM("Add a song", NULL, M_SONG_ADD);
        ITEM("Remove this song", NULL, M_SONG_DEL);
        SEP();
        ITEM("About...", NULL, M_ABOUT);
        SEP();
        ITEM("Quit", "Ctrl-Q", M_QUIT);
        break;
    case 1:
        CHECK("Main panel", "Ctrl-1", M_WMAIN, win_main.open);
        CHECK("Block editor", "Ctrl-2", M_WTRACKER, win_tracker.open);
        CHECK("Instruments", "Ctrl-3", M_WINSTR, win_instr.open);
        CHECK("Chip Sample Lab", "Ctrl-4", M_WCHIPLAB, win_chiplab.open);
        CHECK("VGM Editor", "Ctrl-5", M_WVGM, win_vgm.open);
        CHECK("Sequence & Blocks", "Ctrl-6", M_WSEQ, win_seq.open);
        CHECK("Mixer", "Ctrl-7", M_WMIXER, win_mixer.open);
        CHECK("Sample Editor", "Ctrl-8", M_WSAMPLE, win_sample.open);
        CHECK("Synth Editor", "Ctrl-9", M_WSYNTH, win_synth.open);
        CHECK("MIDI", "Ctrl-0", M_WMIDI, win_midi.open);
        CHECK("Export", NULL, M_WEXPORT, win_export.open);
        CHECK("Plugins", NULL, M_WPLUGINS, win_plugins.open);
        SEP();
        SUBM("Fit to screen", SUB_FIT);
        ITEM("Reset layout", NULL, M_RESET_LAYOUT);
        break;
    case 2:
        CHECK("Show 2nd effect + volume columns", NULL, M_EXTCOLS, app.ext_cols);
        CHECK("Edit mode", NULL, M_EDIT, app.edit_mode);
        CHECK("Follow playback", NULL, M_FOLLOW, app.follow);
        CHECK("Keys play like a synth", NULL, M_KEYSYNTH, app.player.keys_synth);
        SUBM("Quality", SUB_QUALITY);
        SEP();
        SUBM("Font", SUB_FONT);
        SUBM("Zoom", SUB_ZOOM);
        CHECK("Full screen", "F11", M_FULLSCREEN, app_fullscreen());
        SEP();
        ITEM("Save settings", NULL, M_SAVEPREFS);
        break;
    case 3:
        CHECK("Input Active", NULL, M_MIDI_IN, app.midi_in_active);
        SUBM("Input Channel", SUB_MIDICH);
        CHECK("Read Volume", NULL, M_MIDI_VOL, app.midi_read_vol);
        CHECK("Read Key-Up's", NULL, M_MIDI_KEYUP, app.midi_read_keyups);
        CHECK("Send Out Input", NULL, M_MIDI_THRU, app.midi_thru);
        CHECK("Note Killing: also $Bx 7B 00", NULL, M_MIDI_KILLCC, app.midi_kill_cc);
        SEP();
        ITEM("Reset Pitch/Presets", NULL, M_MIDI_RESET);
        ITEM("Send MIDI Reset", NULL, M_MIDI_FULLRESET);
        ITEM("Controllers & Messages...", "Ctrl-0", M_WMIDI);
        break;
    }
    return n;
}

static int build_sub(int sub, MItem *it)
{
    static const char *const qn[] = { "Nearest", "Linear", "Cubic", "Sinc" };
    static const char *const zk[] = { NULL, NULL, NULL, NULL };
    char buf[40];
    int n = 0, i;
    switch (sub) {
    case SUB_QUALITY:
        for (i = MIX_INTERP_NEAREST; i <= MIX_INTERP_SINC && i < 4; i++) CHECK(qn[i], NULL, M_QUALITY + i, app.interp == i);
        break;
    case SUB_FONT:
        for (i = 0; i < ila_num_fonts && i < 16; i++) {
            snprintf(buf, sizeof(buf), "%dx%d", ila_fonts[i].w, ila_fonts[i].h);
            CHECK(buf, NULL, M_FONT + i, app.font == i);
        }
        break;
    case SUB_ZOOM:
        for (i = 1; i <= 4; i++) {
            snprintf(buf, sizeof(buf), "%dx", i);
            CHECK(buf, zk[i - 1], M_ZOOM + i, app.zoom == i);
        }
        break;
    case SUB_FIT:                       /* as large as the free room around them lets them be */
        ITEM("This window", NULL, M_FIT_ONE);
        ITEM("All windows", NULL, M_FIT_ALL);
        break;
    case SUB_EXPORT:                    /* the current song; MOD with the Export window's options */
        ITEM("WAV...", NULL, M_EX_WAV);
        ITEM("Stream, 4 bits...", NULL, M_EX_STREAM4);
        ITEM("Stream, 8 bits...", NULL, M_EX_STREAM8);
        ITEM("Speech from a WAV...", NULL, M_EX_SPEECH);
        ITEM("MOD...", NULL, M_EX_MOD);
        ITEM("OctaMED (MMD3)...", NULL, M_EX_MED);
        ITEM("ILBK for games...", NULL, M_EX_ILB);
        break;
    case SUB_MIDICH:
        CHECK("All", NULL, M_MIDI_CH, app.midi_in_ch == 0);
        for (i = 1; i <= 16; i++) {
            snprintf(buf, sizeof(buf), "%d", i);
            CHECK(buf, NULL, M_MIDI_CH + i, app.midi_in_ch == i);
        }
        break;
    }
    return n;
}

static void run(int id)
{
    Song *s = app.song;
    switch (id) {
    case M_NEW: if (app_ask_discard(DISCARD_NEW, NULL)) app_new_song(); break;
    case M_LOAD: app_request_load(); break;
    case M_SAVE: app_request_save(0); break;
    case M_SAVEAS: app_request_save(1); break;
    case M_EXPORT: case M_WEXPORT:
        if (id == M_EXPORT) win_open(&win_export); else win_toggle(&win_export);
        break;
    case M_EX_WAV: app_request_export_wav(); break;
    case M_EX_STREAM4: app_request_export_stream(1); break;
    case M_EX_STREAM8: app_request_export_stream(0); break;
    case M_EX_SPEECH: app_request_speech(); break;
    case M_EX_MOD: app_request_export(); break;
    case M_EX_MED: app_request_export_med(3); break;
    case M_EX_ILB: app_request_export_ilb(); break;
    case M_SAMPLE: app_request_sample(); break;
    case M_VGM_BATCH: app_request_vgm_batch(); break;
    case M_SONG_NEXT: app_select_song((s->cur_song + 1) % song_count(s)); break;
    case M_SONG_PREV: app_select_song((s->cur_song + song_count(s) - 1) % song_count(s)); break;
    case M_SONG_ADD: app_add_song(); break;
    case M_SONG_DEL: app_remove_song(); break;
    case M_ABOUT: app_about(); break;
    case M_QUIT: if (app_ask_discard(DISCARD_QUIT, NULL)) app.quit = 1; break;
    case M_WMAIN: win_toggle(&win_main); break;
    case M_WTRACKER: win_toggle(&win_tracker); break;
    case M_WINSTR: win_toggle(&win_instr); break;
    case M_WCHIPLAB: win_toggle(&win_chiplab); break;
    case M_WVGM: win_toggle(&win_vgm); break;
    case M_WSEQ: win_toggle(&win_seq); break;
    case M_WMIXER: win_toggle(&win_mixer); break;
    case M_WSAMPLE: win_toggle(&win_sample); break;
    case M_WSYNTH: win_toggle(&win_synth); break;
    case M_WMIDI: win_toggle(&win_midi); break;
    case M_WPLUGINS: win_toggle(&win_plugins); break;
    case M_RESET_LAYOUT: win_reset_layout(); break;
    case M_FIT_ONE: win_fit(win_active()); break;
    case M_FIT_ALL: win_fit_all(); break;
    case M_EXTCOLS:
        app.ext_cols = !app.ext_cols;
        if (app.cur_col >= tracker_ncols()) app.cur_col = 0;
        break;
    case M_EDIT: app.edit_mode = !app.edit_mode; break;
    case M_FOLLOW: app.follow = !app.follow; break;
    case M_KEYSYNTH:
        app.player.keys_synth = !app.player.keys_synth;
        app_status(app.player.keys_synth ? "Note keys: the note stops when the key is let go"
                                         : "Note keys: the note plays to its end (or loops) until Stop or the right button");
        break;
    case M_FULLSCREEN: app_toggle_fullscreen(); break;
    case M_SAVEPREFS: app_save_prefs(); app_status("Settings saved"); break;
    case M_MIDI_IN: app.midi_in_active = !app.midi_in_active; break;
    case M_MIDI_VOL: app.midi_read_vol = !app.midi_read_vol; break;
    case M_MIDI_KEYUP: app.midi_read_keyups = !app.midi_read_keyups; break;
    case M_MIDI_THRU: app.midi_thru = !app.midi_thru; break;
    case M_MIDI_KILLCC: app.midi_kill_cc = !app.midi_kill_cc; break;
    case M_MIDI_RESET: midi_reset(0); app_status("MIDI: pitchbenders centred, presets sent again"); break;
    case M_MIDI_FULLRESET: midi_reset(1); app_status("MIDI: reset ($FF) sent"); break;
    default:
        if (id >= M_QUALITY && id < M_QUALITY + 4) {
            app.interp = id - M_QUALITY;
            app_lock(); app.mix.interp = app.interp; app_unlock();
            app_save_prefs();
        } else if (id >= M_FONT && id < M_FONT + ila_num_fonts) app_set_font(id - M_FONT);
        else if (id >= M_ZOOM + 1 && id <= M_ZOOM + 4) app_set_zoom(id - M_ZOOM);
        else if (id >= M_MIDI_CH && id <= M_MIDI_CH + 16) app.midi_in_ch = id - M_MIDI_CH;
        break;
    }
}

/* ---------------- geometry ---------------- */
int menu_bar_h(void) { return ui_fh() + 4; }
static int item_h(const MItem *m) { return (m->flags & MI_SEP) ? 6 : ui_fh() + 3; }

static int title_x(int t)
{
    int x = ui_fw(), i;
    for (i = 0; i < t; i++) x += ((int)strlen(titles[i]) + 2) * ui_fw();
    return x;
}
static Rect title_rect(int t) { Rect r = { title_x(t) - ui_fw() / 2, 0, ((int)strlen(titles[t]) + 1) * ui_fw(), menu_bar_h() }; return r; }

/* box of a list of items placed at (x, y); kept on the screen */
static Rect box(const MItem *it, int n, int x, int y)
{
    int i, lw = 0, kw = 0, h = 4, sub = 0;
    Rect r;
    for (i = 0; i < n; i++) {
        int l = (int)strlen(it[i].label), k = it[i].key ? (int)strlen(it[i].key) : 0;
        if (l > lw) lw = l;
        if (k > kw) kw = k;
        if (it[i].sub) sub = 1;
        h += item_h(&it[i]);
    }
    r.w = (3 + lw + (kw ? kw + 3 : 0) + (sub ? 3 : 1)) * ui_fw();
    r.h = h;
    r.x = x; r.y = y;
    if (r.x + r.w > ui_w()) r.x = ui_w() - r.w;
    if (r.x < 0) r.x = 0;
    if (r.y + r.h > ui_h()) r.y = ui_h() - r.h;
    if (r.y < menu_bar_h()) r.y = menu_bar_h();
    return r;
}

static int item_at(const MItem *it, int n, Rect b, int mx, int my)
{
    int i, y = b.y + 2;
    if (mx < b.x || mx >= b.x + b.w || my < b.y || my >= b.y + b.h) return -1;
    for (i = 0; i < n; i++) {
        int h = item_h(&it[i]);
        if (my >= y && my < y + h) return (it[i].flags & MI_SEP) ? -1 : i;
        y += h;
    }
    return -1;
}

static int item_y(const MItem *it, int idx, Rect b)
{
    int i, y = b.y + 2;
    for (i = 0; i < idx; i++) y += item_h(&it[i]);
    return y;
}

typedef struct { MItem it[MAX_ITEMS]; int n; Rect b; MItem sit[MAX_ITEMS]; int sn; Rect sb; } Layout;

static void layout(Layout *L)
{
    L->n = L->sn = 0;
    if (open_menu < 0) return;
    L->n = build(open_menu, L->it);
    L->b = box(L->it, L->n, title_x(open_menu) - ui_fw() / 2, menu_bar_h());
    if (sub_open >= 0 && sub_open < L->n && L->it[sub_open].sub) {
        int x = L->b.x + L->b.w - 4;
        L->sn = build_sub(L->it[sub_open].sub, L->sit);
        L->sb = box(L->sit, L->sn, x, item_y(L->it, sub_open, L->b) - 2);
        if (L->sb.x < x) L->sb = box(L->sit, L->sn, L->b.x - L->sb.w + 4, L->sb.y);   /* no room on the right */
    }
}

static int title_at(int mx, int my)
{
    int t;
    if (my < 0 || my >= menu_bar_h()) return -1;
    for (t = 0; t < NTITLES; t++) {
        Rect r = title_rect(t);
        if (mx >= r.x && mx < r.x + r.w) return t;
    }
    return -1;
}

static void close_menu(void) { open_menu = hover = sub_open = sub_hover = -1; }

static void pick(const Layout *L, int i, int in_sub)
{
    const MItem *m = in_sub ? &L->sit[i] : &L->it[i];
    if (m->sub) { sub_open = i; sub_hover = -1; return; }
    close_menu();
    if (m->id != M_NONE) run(m->id);
}

/* runs before the windows: takes the mouse when it is on the menus */
void menu_mouse(void)
{
    Layout L;
    int mx = ui_in.mx, my = ui_in.my, t, i;
    mask_frame = 0;
    real_mx = mx; real_my = my;
    t = title_at(mx, my);
    if (open_menu < 0) {
        if (my >= 0 && my < menu_bar_h() && (ui_in.pressed || ui_in.released || ui_in.rpressed || ui_in.wheel)) {
            mask_frame = 1;
            if (ui_in.pressed && t >= 0) { open_menu = t; hover = sub_open = sub_hover = -1; ui_text_commit(); }
        }
        if (!mask_frame) return;
    } else {
        mask_frame = 1;
        if (t >= 0 && t != open_menu) { open_menu = t; hover = sub_open = sub_hover = -1; }
        layout(&L);
        i = L.sn ? item_at(L.sit, L.sn, L.sb, mx, my) : -1;
        if (i >= 0) sub_hover = i;
        else {
            int j = item_at(L.it, L.n, L.b, mx, my);
            if (j >= 0) {
                hover = j;
                if (L.it[j].sub && sub_open != j) { sub_open = j; sub_hover = -1; }
                else if (!L.it[j].sub && j != sub_open && sub_open >= 0) { sub_open = sub_hover = -1; }
            }
        }
        if (ui_in.released || ui_in.pressed) {
            layout(&L);
            if (L.sn && (i = item_at(L.sit, L.sn, L.sb, mx, my)) >= 0) { if (ui_in.released) pick(&L, i, 1); }
            else if ((i = item_at(L.it, L.n, L.b, mx, my)) >= 0) { if (ui_in.released && !L.it[i].sub) pick(&L, i, 0); }
            else if (ui_in.pressed && (t < 0 || t == open_menu)) close_menu();   /* outside, or the open title again */
            else if (ui_in.released && t < 0 && !(L.sn && mx >= L.sb.x && mx < L.sb.x + L.sb.w && my >= L.sb.y && my < L.sb.y + L.sb.h) &&
                     !(mx >= L.b.x && mx < L.b.x + L.b.w && my >= L.b.y && my < L.b.y + L.b.h))
                close_menu();                                           /* dragged from the title and let go outside */
        }
    }
    /* the windows below see nothing of this event */
    ui_in.pressed = ui_in.released = ui_in.rpressed = 0;
    ui_in.wheel = 0;
    ui_in.mx = ui_in.my = -10000;
    ui_in.consumed = 1;
}

static void draw_tick(int x, int y)
{
    int fh = ui_fh(), s = fh / 2, i;
    int bx = x, by = y + fh / 2;
    for (i = 0; i < s / 2; i++) { ui_fill(bx + i, by + i, 2, 1, PEN_BLACK); }
    for (i = 0; i < s; i++) { ui_fill(bx + s / 2 + i, by + s / 2 - i - 1, 2, 1, PEN_BLACK); }
}

static void draw_list(const MItem *it, int n, Rect b, int hl)
{
    int i, y = b.y + 2, fw = ui_fw();
    ui_fill(b.x, b.y, b.w, b.h, PEN_WHITE);
    ui_hline(b.x, b.y, b.w, PEN_BLACK); ui_hline(b.x, b.y + b.h - 1, b.w, PEN_BLACK);
    ui_vline(b.x, b.y, b.h, PEN_BLACK); ui_vline(b.x + b.w - 1, b.y, b.h, PEN_BLACK);
    for (i = 0; i < n; i++) {
        const MItem *m = &it[i];
        int h = item_h(m), fg = PEN_BLACK;
        if (m->flags & MI_SEP) {
            ui_hline(b.x + 3, y + h / 2, b.w - 6, PEN_DARK);
            y += h;
            continue;
        }
        if (i == hl) { ui_fill(b.x + 2, y, b.w - 4, h, PEN_ACCENT); fg = PEN_WHITE; }
        if ((m->flags & MI_CHECK) && m->on) {
            if (i == hl) ui_fill(b.x + fw / 2 + 2, y + 2, fw + 2, h - 4, PEN_WHITE);
            draw_tick(b.x + fw / 2 + 2, y);
        }
        ui_text(b.x + 3 * fw, y + 1, fg, -1, m->label);
        if (m->key) ui_text(b.x + b.w - ((int)strlen(m->key) + 1) * fw - (fw / 2), y + 1, fg, -1, m->key);
        if (m->sub) ui_text(b.x + b.w - 2 * fw, y + 1, fg, -1, ">");
        y += h;
    }
}

void menu_draw(void)
{
    int t, bh = menu_bar_h(), fw = ui_fw();
    char title[64];
    Layout L;
    if (mask_frame) { ui_in.mx = real_mx; ui_in.my = real_my; }   /* button-up events carry no position */
    ui_noclip();
    ui_fill(0, 0, ui_w(), bh, PEN_WHITE);
    ui_hline(0, bh - 1, ui_w(), PEN_BLACK);
    for (t = 0; t < NTITLES; t++) {
        Rect r = title_rect(t);
        int on = t == open_menu;
        if (on) ui_fill(r.x, r.y, r.w, r.h - 1, PEN_ACCENT);
        ui_text(title_x(t), 2, on ? PEN_WHITE : PEN_BLACK, -1, titles[t]);
    }
    snprintf(title, sizeof(title), "IlaMED %s", ILA_DESKTOP_VERSION);
    {
        int x = ui_w() - ((int)strlen(title) + 1) * fw;
        if (x > title_x(NTITLES)) ui_text(x, 2, PEN_DARK, -1, title);
    }
    if (open_menu < 0) return;
    layout(&L);
    draw_list(L.it, L.n, L.b, hover >= 0 && hover < L.n ? hover : -1);
    if (L.sn) draw_list(L.sit, L.sn, L.sb, sub_hover);
}

int menu_is_open(void) { return open_menu >= 0; }

static int step_item(const MItem *it, int n, int cur, int dir)
{
    int k;
    if (n <= 0) return -1;
    for (k = 0; k < n; k++) {
        cur = cur < 0 ? (dir > 0 ? 0 : n - 1) : (cur + dir + n) % n;
        if (!(it[cur].flags & MI_SEP)) return cur;
    }
    return -1;
}

/* keys: F10 opens the first menu; while a menu is open every key stays here */
int menu_key(const SDL_KeyboardEvent *e)
{
    Layout L;
    if (open_menu < 0) {
        if (e->scancode == SDL_SCANCODE_F10) { ui_text_commit(); open_menu = 0; hover = sub_open = sub_hover = -1; layout(&L); hover = step_item(L.it, L.n, -1, 1); return 1; }
        return 0;
    }
    layout(&L);
    switch (e->scancode) {
    case SDL_SCANCODE_ESCAPE:
        if (sub_open >= 0) sub_open = sub_hover = -1; else close_menu();
        break;
    case SDL_SCANCODE_F10: close_menu(); break;
    case SDL_SCANCODE_UP: case SDL_SCANCODE_DOWN: {
        int dir = e->scancode == SDL_SCANCODE_DOWN ? 1 : -1;
        if (L.sn && sub_hover >= 0) sub_hover = step_item(L.sit, L.sn, sub_hover, dir);
        else { hover = step_item(L.it, L.n, hover, dir); sub_open = sub_hover = -1; }
        break;
    }
    case SDL_SCANCODE_RIGHT:
        if (hover >= 0 && hover < L.n && L.it[hover].sub && sub_hover < 0) {
            sub_open = hover; layout(&L); sub_hover = step_item(L.sit, L.sn, -1, 1);
        } else { open_menu = (open_menu + 1) % NTITLES; hover = sub_open = sub_hover = -1; layout(&L); hover = step_item(L.it, L.n, -1, 1); }
        break;
    case SDL_SCANCODE_LEFT:
        if (sub_hover >= 0) sub_open = sub_hover = -1;
        else { open_menu = (open_menu + NTITLES - 1) % NTITLES; hover = sub_open = sub_hover = -1; layout(&L); hover = step_item(L.it, L.n, -1, 1); }
        break;
    case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: case SDL_SCANCODE_SPACE:
        if (L.sn && sub_hover >= 0) pick(&L, sub_hover, 1);
        else if (hover >= 0 && hover < L.n) {
            if (L.it[hover].sub) { sub_open = hover; layout(&L); sub_hover = step_item(L.sit, L.sn, -1, 1); }
            else pick(&L, hover, 0);
        }
        break;
    default: break;
    }
    return 1;
}

/* automated tests: ILA_MENU="menu[,item[,subitem]]" opens a menu at start */
void menu_test_open(const char *spec)
{
    int a = -1, b = -1, c = -1;
    if (!spec || sscanf(spec, "%d,%d,%d", &a, &b, &c) < 1 || a < 0 || a >= NTITLES) return;
    open_menu = a; hover = b; sub_open = -1; sub_hover = -1;
    if (c >= 0 && b >= 0) { sub_open = b; sub_hover = c; }
}
