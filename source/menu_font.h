// TerraView - the PC game's fonts for the menus (glyph tables in menu_font_gen.c, pictures in menu.pak)
#ifndef TERRAVIEW_MENU_FONT_H
#define TERRAVIEW_MENU_FONT_H
// one character: code, box in the font picture, cropping (where it sits), kerning (left, width, right)
typedef struct { int code; short bx, by, bw, bh, cx, cy, cw, ch, kl, kw, kr; } MFGlyph;
typedef struct { int line, spacing, count; const MFGlyph *g; } MFont;   // glyphs sorted by code
extern const MFont mfont_Death_Text, mfont_Mouse_Text;
#endif
