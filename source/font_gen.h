// TerraView - the console edition's small fonts (glyph tables in font_gen.c, pictures in ui_console.pak)
#ifndef TERRAVIEW_FONT_GEN_H
#define TERRAVIEW_FONT_GEN_H
typedef struct { short x, y, w, h, cx, cy, ka, kb, kc; } TVGlyph;
typedef struct { int spacing, line; TVGlyph g[95]; } TVFont;   // ASCII 32..126
extern const TVFont font_small, font_small2;
#endif
