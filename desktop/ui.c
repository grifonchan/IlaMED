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
