/* IlaMED desktop - built-in bitmap fonts (X11 misc-fixed, public domain).
 * License: GPL-2.0-or-later */
#ifndef ILA_FONT_DATA_H
#define ILA_FONT_DATA_H
typedef struct {
    const char *name;
    int w, h, ascent;
    const unsigned short *rows;   /* glyphs 32..255, h rows each, bit (w-1) = leftmost pixel */
} IlaBitmapFont;
extern const IlaBitmapFont ila_fonts[];
extern const int ila_num_fonts;
#endif
