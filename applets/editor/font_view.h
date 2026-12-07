/* Text drawn with an installed font applet (docs/editor.md#fonts): a screen
 * line is composed in a RAM band buffer (264 columns, a byte per column and
 * band of 8 rows, bit 0 on top, like the LCD) and copied to the LCD with one
 * DrawBitmap. Cursor and selection are inverted in the buffer, so no
 * RasterOp is needed (Neo OS 3.01 has none). Applet code (m68k only). */
#ifndef MATNEO_FONT_VIEW_H
#define MATNEO_FONT_VIEW_H

#include <neo/syscalls.h>

#include <stdint.h>

enum { FONT_VIEW_WIDTH = 264, FONT_VIEW_HEIGHT = 64, FONT_VIEW_MAX_HEIGHT = 32 };

typedef struct FontView {
    const struct NeoFontHeader *font; /* 0: none loaded */
    uint16_t appletId;
    int height;
    int bands;
    uint8_t widths[256]; /* the font's widths (maxWidth for every code if it has no table) */
} FontView;

/* Loads the font of the font applet `appletId`; 0 if it is not installed or
 * gives no usable font (view->font is 0 then). */
int fontViewLoad(FontView *view, uint16_t appletId);

/* The installed font applet after `appletId` in the OS's applet order, or 0
 * after the last one (0 also stands for "no font applet": then the first). */
uint16_t fontViewNext(uint16_t appletId);

/* The applet's name without "Neo Font - " (name: 40 bytes); 0 if missing. */
int fontViewName(uint16_t appletId, char *name);

/* The line buffer: clear it, draw text at x (returns the x after it; the
 * advance of a 0-wide glyph is 1, as in editor_core), invert columns
 * [from, to) over the font's height, copy it to the LCD at row y. */
void fontViewClear(const FontView *view);
int fontViewText(const FontView *view, int x, const char *text, int length);
void fontViewInvert(const FontView *view, int from, int to);
void fontViewFlush(const FontView *view, int y, int height);

#endif
