/*
 * IlaMED desktop - software framebuffer, OctaMED SS palette, bitmap text
 * and immediate-mode widgets.
 * License: GPL-2.0-or-later
 */
#include "dapp.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

/* 0xRRGGBB, same values as amiga/screen.c (+ title bar pens) */
static const uint32_t pal[NUM_PENS] = {
    0x9C9C9C, 0x000000, 0xFFFFFF, 0x5874A8, 0x585858, 0xF0C850, 0x18202C, 0xB8C4D0,
    0x283448, 0xFFFFFF, 0x88C8FF, 0xFFC080, 0x3C5A88, 0x606870, 0xE04040, 0x50D060,
    0x5874A8, 0x7C7C7C
};

static uint32_t *fb;
static int fbw, fbh;
static Rect clip;
static const IlaBitmapFont *font = &ila_fonts[1];
UiInput ui_in;

void ui_init(int w, int h)
{
    if (w < 64) w = 64;
    if (h < 64) h = 64;
    if (w == fbw && h == fbh && fb) return;
    free(fb);
    fb = (uint32_t *)calloc((size_t)w * h, sizeof(uint32_t));
    fbw = w; fbh = h;
    ui_noclip();
}

uint32_t *ui_pixels(void) { return fb; }
int ui_w(void) { return fbw; }
int ui_h(void) { return fbh; }

void ui_clip(Rect r)
{
    if (r.x < 0) { r.w += r.x; r.x = 0; }
    if (r.y < 0) { r.h += r.y; r.y = 0; }
    if (r.x + r.w > fbw) r.w = fbw - r.x;
    if (r.y + r.h > fbh) r.h = fbh - r.y;
    if (r.w < 0) r.w = 0;
    if (r.h < 0) r.h = 0;
    clip = r;
}

void ui_noclip(void) { clip.x = 0; clip.y = 0; clip.w = fbw; clip.h = fbh; }

void ui_fill(int x, int y, int w, int h, int pen)
{
    int x1 = x + w, y1 = y + h, yy;
    uint32_t c = 0xFF000000u | pal[pen];
    if (x < clip.x) x = clip.x;
    if (y < clip.y) y = clip.y;
    if (x1 > clip.x + clip.w) x1 = clip.x + clip.w;
    if (y1 > clip.y + clip.h) y1 = clip.y + clip.h;
    if (x >= x1 || y >= y1) return;
    for (yy = y; yy < y1; yy++) {
        uint32_t *p = fb + (size_t)yy * fbw + x;
        int n = x1 - x;
        while (n--) *p++ = c;
    }
}

void ui_hline(int x, int y, int w, int pen) { ui_fill(x, y, w, 1, pen); }
void ui_vline(int x, int y, int h, int pen) { ui_fill(x, y, 1, h, pen); }

void ui_bevel(int x, int y, int w, int h, int recessed)
{
    int a = recessed ? PEN_BLACK : PEN_WHITE, b = recessed ? PEN_WHITE : PEN_BLACK;
    ui_hline(x, y, w, a);
    ui_vline(x, y, h, a);
    ui_hline(x, y + h - 1, w, b);
    ui_vline(x + w - 1, y, h, b);
}

void ui_set_font(int idx)
{
    if (idx < 0 || idx >= ila_num_fonts) idx = 1;
    font = &ila_fonts[idx];
}
int ui_fw(void) { return font->w; }
int ui_fh(void) { return font->h; }

void ui_textn(int x, int y, int fg, int bg, const char *s, int n)
{
    uint32_t cf = 0xFF000000u | pal[fg], cb = bg >= 0 ? (0xFF000000u | pal[bg]) : 0;
    int i, gy, gx;
    for (i = 0; i < n && s[i]; i++) {
        unsigned ch = (unsigned char)s[i];
        const unsigned short *rows;
        int cx = x + i * font->w;
        if (ch < 32) ch = '?';
        rows = font->rows + (size_t)(ch - 32) * font->h;
        if (cx >= clip.x + clip.w) break;
        if (cx + font->w <= clip.x) continue;
        for (gy = 0; gy < font->h; gy++) {
            int py = y + gy;
            unsigned short r = rows[gy];
            uint32_t *p;
            if (py < clip.y || py >= clip.y + clip.h) continue;
            p = fb + (size_t)py * fbw;
            for (gx = 0; gx < font->w; gx++) {
                int px = cx + gx;
                if (px < clip.x || px >= clip.x + clip.w) continue;
                if (r & (1u << (font->w - 1 - gx))) p[px] = cf;
                else if (bg >= 0) p[px] = cb;
            }
        }
    }
}

void ui_text(int x, int y, int fg, int bg, const char *s) { ui_textn(x, y, fg, bg, s, (int)strlen(s)); }

void ui_text_center(Rect r, int fg, const char *s)
{
    int n = (int)strlen(s);
    ui_textn(r.x + (r.w - n * font->w) / 2, r.y + (r.h - font->h) / 2, fg, -1, s, n);
}

/* ---------------- widgets ---------------- */
int ui_hit(Rect r)
{
    return ui_in.mx >= r.x && ui_in.mx < r.x + r.w && ui_in.my >= r.y && ui_in.my < r.y + r.h &&
           ui_in.mx >= clip.x && ui_in.mx < clip.x + clip.w && ui_in.my >= clip.y && ui_in.my < clip.y + clip.h;
}

static Rect pressed_rect;     /* button being held */
static int  pressed_valid;

int ui_button(Rect r, const char *label)
{
    int hit = ui_hit(r), held, clicked = 0;
    if (ui_in.pressed && hit && !ui_in.consumed) { pressed_rect = r; pressed_valid = 1; ui_in.consumed = 1; }
    held = pressed_valid && pressed_rect.x == r.x && pressed_rect.y == r.y && pressed_rect.w == r.w && ui_in.down && hit;
    if (ui_in.released && pressed_valid && pressed_rect.x == r.x && pressed_rect.y == r.y && pressed_rect.w == r.w) {
        if (hit) clicked = 1;
        pressed_valid = 0;
    }
    ui_fill(r.x + 1, r.y + 1, r.w - 2, r.h - 2, held ? PEN_ACCENT : PEN_BG);
    ui_bevel(r.x, r.y, r.w, r.h, held);
    ui_text_center(r, held ? PEN_WHITE : PEN_BLACK, label);
    return clicked;
}

int ui_toggle(Rect r, const char *label, int on)
{
    int hit = ui_hit(r);
    if (ui_in.pressed && hit && !ui_in.consumed) { ui_in.consumed = 1; on = !on; }
    ui_fill(r.x + 1, r.y + 1, r.w - 2, r.h - 2, on ? PEN_ACCENT : PEN_BG);
    ui_bevel(r.x, r.y, r.w, r.h, on);
    ui_text_center(r, on ? PEN_WHITE : PEN_BLACK, label);
    return on;
}

int ui_spin(int x, int y, const char *label, int lw, int *v, int vmin, int vmax, const char *fmt)
{
    int fw = ui_fw(), fh = ui_fh(), bh = fh + 4, old = *v;
    char buf[16];
    Rect minus, plus, field;
    ui_text(x, y + 2, PEN_BLACK, -1, label);
    x += lw * fw;
    minus.x = x; minus.y = y; minus.w = fw * 2 + 2; minus.h = bh;
    field.x = x + minus.w + 1; field.y = y; field.w = fw * 4 + 4; field.h = bh;
    plus.x = field.x + field.w + 1; plus.y = y; plus.w = minus.w; plus.h = bh;
    if (ui_button(minus, "-")) (*v)--;
    if (ui_button(plus, "+")) (*v)++;
    if (ui_hit(field) && ui_in.wheel) { *v += ui_in.wheel; ui_in.wheel = 0; }
    if (*v < vmin) *v = vmin;
    if (*v > vmax) *v = vmax;
    ui_fill(field.x, field.y, field.w, field.h, PEN_ED_BG);
    ui_bevel(field.x, field.y, field.w, field.h, 1);
    snprintf(buf, sizeof(buf), fmt ? fmt : "%d", *v);
    ui_text_center(field, PEN_ED_TEXT, buf);
    return *v != old;
}

/* ---------------- list view ---------------- */
int ui_list(Rect r, int count, int *sel, int *scroll, void (*label)(int i, char *buf, int n))
{
    int fh = ui_fh(), rows = (r.h - 4) / fh, i, changed = 0;
    char buf[128];
    if (rows < 1) rows = 1;
    /* keep the selection visible when it changed elsewhere */
    if (*sel >= 0 && (*sel < *scroll || *sel >= *scroll + rows)) {
        static int last_sel = -1;
        if (*sel != last_sel) *scroll = *sel - rows / 2;
        last_sel = *sel;
    }
    if (ui_hit(r) && ui_in.wheel) { *scroll -= ui_in.wheel * 3; ui_in.wheel = 0; }
    if (*scroll > count - rows) *scroll = count - rows;
    if (*scroll < 0) *scroll = 0;
    ui_fill(r.x, r.y, r.w, r.h, PEN_ED_BG);
    ui_bevel(r.x, r.y, r.w, r.h, 1);
    for (i = 0; i < rows && *scroll + i < count; i++) {
        int idx = *scroll + i, y = r.y + 2 + i * fh;
        Rect row = { r.x + 2, y, r.w - 4, fh };
        int on = idx == *sel;
        if (ui_in.pressed && ui_hit(row) && !ui_in.consumed) { ui_in.consumed = 1; if (*sel != idx) { *sel = idx; changed = 1; } on = 1; }
        if (on) ui_fill(row.x, row.y, row.w, row.h, PEN_ACCENT);
        label(idx, buf, sizeof(buf));
        ui_textn(row.x + 2, y, on ? PEN_WHITE : PEN_ED_TEXT, -1, buf, (row.w - 4) / ui_fw());
    }
    /* scroll bar */
    if (count > rows) {
        int bh = r.h - 4, kh = bh * rows / count, ky = r.y + 2 + bh * *scroll / count;
        Rect bar = { r.x + r.w - 8, r.y + 2, 6, bh };
        if (kh < 6) kh = 6;
        ui_fill(bar.x, bar.y, bar.w, bar.h, PEN_DARK);
        ui_fill(bar.x, ky, bar.w, kh, PEN_BG);
        if (ui_in.down && ui_hit(bar)) { *scroll = (ui_in.my - bar.y) * count / bh - rows / 2; ui_in.consumed = 1; }
    }
    return changed;
}

/* ---------------- horizontal slider ---------------- */
int ui_slider(Rect r, int *v, int vmin, int vmax)
{
    int old = *v, range = vmax - vmin, kx;
    if (range <= 0) range = 1;
    if (ui_in.down && ui_hit(r) && (ui_in.pressed || !ui_in.consumed)) {
        *v = vmin + (ui_in.mx - r.x) * (range + 1) / r.w;
        ui_in.consumed = 1;
    }
    if (ui_hit(r) && ui_in.wheel) { *v += ui_in.wheel; ui_in.wheel = 0; }
    if (*v < vmin) *v = vmin;
    if (*v > vmax) *v = vmax;
    ui_fill(r.x, r.y, r.w, r.h, PEN_ED_BG);
    ui_bevel(r.x, r.y, r.w, r.h, 1);
    kx = r.x + 2 + (*v - vmin) * (r.w - 10) / range;
    ui_fill(kx, r.y + 2, 6, r.h - 4, PEN_BG);
    ui_bevel(kx, r.y + 2, 6, r.h - 4, 0);
    return *v != old;
}

/* ---------------- text fields ---------------- */
static const void *focus_id;
static char edit_buf[256];
static int  edit_pos, edit_max, edit_commit, edit_cancel;

int ui_text_focused(void) { return focus_id != NULL; }

void ui_text_input(const char *s)
{
    if (!focus_id) return;
    while (*s) {
        int n = (int)strlen(edit_buf);
        unsigned char c = (unsigned char)*s++;
        if (c < 32 || c > 126) continue;          /* plain ASCII: Amiga-compatible names */
        if (n >= edit_max) break;
        memmove(edit_buf + edit_pos + 1, edit_buf + edit_pos, (size_t)(n - edit_pos + 1));
        edit_buf[edit_pos++] = (char)c;
    }
}

/* returns 1 when the key was used by the focused field */
int ui_text_key(const SDL_KeyboardEvent *e)
{
    int n;
    if (!focus_id) return 0;
    n = (int)strlen(edit_buf);
    switch (e->scancode) {
    case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: case SDL_SCANCODE_TAB: edit_commit = 1; break;
    case SDL_SCANCODE_ESCAPE: edit_cancel = 1; break;
    case SDL_SCANCODE_LEFT: if (edit_pos > 0) edit_pos--; break;
    case SDL_SCANCODE_RIGHT: if (edit_pos < n) edit_pos++; break;
    case SDL_SCANCODE_HOME: edit_pos = 0; break;
    case SDL_SCANCODE_END: edit_pos = n; break;
    case SDL_SCANCODE_BACKSPACE: if (edit_pos > 0) { memmove(edit_buf + edit_pos - 1, edit_buf + edit_pos, (size_t)(n - edit_pos + 1)); edit_pos--; } break;
    case SDL_SCANCODE_DELETE: if (edit_pos < n) memmove(edit_buf + edit_pos, edit_buf + edit_pos + 1, (size_t)(n - edit_pos)); break;
    default: break;
    }
    return 1;      /* every key goes to the field while it has the focus */
}

/* a field in edit commits at its next draw (a menu opens: its action must see the text) */
void ui_text_commit(void) { if (focus_id) edit_commit = 1; }

extern void app_text_focus(int on);   /* main.c: SDL text input on/off */

int ui_text_field(Rect r, const void *id, char *buf, int maxlen)
{
    int fw = ui_fw(), committed = 0, focused = focus_id == id;
    if (maxlen > (int)sizeof(edit_buf) - 1) maxlen = (int)sizeof(edit_buf) - 1;
    if (ui_in.pressed) {
        if (ui_hit(r) && !ui_in.consumed) {
            ui_in.consumed = 1;
            if (!focused) {
                focus_id = id; focused = 1;
                snprintf(edit_buf, sizeof(edit_buf), "%s", buf);
                edit_max = maxlen; edit_commit = edit_cancel = 0;
                app_text_focus(1);
            }
            edit_pos = (ui_in.mx - r.x - 3) / fw;
            if (edit_pos > (int)strlen(edit_buf)) edit_pos = (int)strlen(edit_buf);
            if (edit_pos < 0) edit_pos = 0;
        } else if (focused) edit_commit = 1;          /* click elsewhere commits */
    }
    if (focused && (edit_commit || edit_cancel)) {
        if (edit_commit) { snprintf(buf, (size_t)maxlen + 1, "%s", edit_buf); committed = 1; }
        focus_id = NULL; focused = 0; edit_commit = edit_cancel = 0;
        app_text_focus(0);
    }
    ui_fill(r.x, r.y, r.w, r.h, focused ? PEN_WHITE : PEN_ED_BG);
    ui_bevel(r.x, r.y, r.w, r.h, 1);
    {
        const char *s = focused ? edit_buf : buf;
        int vis = (r.w - 6) / fw, first = 0;
        if (focused && edit_pos >= vis) first = edit_pos - vis + 1;
        ui_textn(r.x + 3, r.y + (r.h - ui_fh()) / 2, focused ? PEN_BLACK : PEN_ED_TEXT, -1, s + (first < (int)strlen(s) ? first : 0), vis);
        if (focused) ui_fill(r.x + 3 + (edit_pos - first) * fw, r.y + 2, 1, r.h - 4, PEN_RED);
    }
    return committed;
}

int ui_int_field(Rect r, const void *id, long *v, long vmin, long vmax)
{
    char b[24];
    snprintf(b, sizeof(b), "%ld", *v);
    if (ui_text_field(r, id, b, 12)) {
        char *end;
        long n = strtol(b, &end, 10);
        if (end != b) {
            if (n < vmin) n = vmin;
            if (n > vmax) n = vmax;
            if (n != *v) { *v = n; return 1; }
        }
    }
    return 0;
}
