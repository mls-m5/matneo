#include "font_view.h"

#include <neo/applet.h>

static uint8_t band[(FONT_VIEW_MAX_HEIGHT / 8) * FONT_VIEW_WIDTH];

int fontViewLoad(FontView *view, uint16_t appletId) {
    view->font = 0;
    view->appletId = 0;
    const uint32_t index = appletId ? AppletFindById(appletId) : 0;
    if (!index) return 0;
    /* Message 2 writes the font header's address to the cell (only font
     * applets are asked: fontViewNext checks the flags). */
    uint32_t cell = 0;
    uint32_t status = 0;
    if (!AppletSendMessage(index, NEO_FONT_MESSAGE_GET, (uint32_t)&cell, &status) || !cell || (cell & 1)) return 0;
    const struct NeoFontHeader *font = (const struct NeoFontHeader *)cell;
    if (font->height < 4 || font->height > FONT_VIEW_MAX_HEIGHT || font->maxWidth == 0 || !font->bitmap) return 0;
    if (font->offsets && ((uint32_t)font->offsets & 1)) return 0;
    for (int c = 0; c < 256; ++c) view->widths[c] = font->widths ? font->widths[c] : font->maxWidth;
    view->font = font;
    view->appletId = appletId;
    view->height = font->height;
    view->bands = (font->height + 7) / 8;
    return 1;
}

uint16_t fontViewNext(uint16_t appletId) {
    int passed = appletId == 0;
    uint16_t first = 0;
    for (uint32_t index = 1; index < 32; ++index) {
        const struct NeoAppletHeader *header = neo_applet_header(index);
        if (!header) continue;
        if ((header->flags & NEO_APPLET_FLAGS_FONT) != NEO_APPLET_FLAGS_FONT) continue;
        if (passed) return header->id;
        if (!first) first = header->id;
        if (header->id == appletId) passed = 1;
    }
    /* Without headers (an OS where neo_applet_header fails) only the stock
     * Small font can be named. */
    if (!first && !appletId && AppletFindById(0xAF00)) return 0xAF00;
    return 0;
}

int fontViewName(uint16_t appletId, char *name) {
    const uint32_t index = AppletFindById(appletId);
    if (!index || !AppletGetName(index, name)) return 0;
    static const char prefix[] = "Neo Font - ";
    int length = 0;
    while (prefix[length] && name[length] == prefix[length]) ++length;
    if (prefix[length]) return 1;
    int at = 0;
    while ((name[at] = name[at + length]) != 0) ++at;
    return 1;
}

void fontViewClear(const FontView *view) {
    uint8_t *to = band;
    for (int i = view->bands * FONT_VIEW_WIDTH; i > 0; --i) *to++ = 0;
}

int fontViewText(const FontView *view, int x, const char *text, int length) {
    const struct NeoFontHeader *font = view->font;
    for (int i = 0; i < length && x < FONT_VIEW_WIDTH; ++i) {
        const uint8_t c = (uint8_t)text[i];
        const int width = view->widths[c];
        const uint8_t *glyph = font->bitmap + (font->offsets ? font->offsets[c] : (uint32_t)c * font->maxBytes);
        const int visible = x + width <= FONT_VIEW_WIDTH ? width : FONT_VIEW_WIDTH - x;
        for (int b = 0; b < view->bands; ++b) {
            uint8_t *to = band + b * FONT_VIEW_WIDTH + x;
            const uint8_t *from = glyph + b * width;
            for (int column = 0; column < visible; ++column) to[column] |= from[column];
        }
        x += width ? width : 1;
    }
    return x;
}

void fontViewInvert(const FontView *view, int from, int to) {
    if (from < 0) from = 0;
    if (to > FONT_VIEW_WIDTH) to = FONT_VIEW_WIDTH;
    for (int b = 0; b < view->bands; ++b) {
        const int rows = view->height - 8 * b;
        const uint8_t mask = rows >= 8 ? 0xFF : (uint8_t)((1u << rows) - 1);
        uint8_t *row = band + b * FONT_VIEW_WIDTH;
        for (int x = from; x < to; ++x) row[x] ^= mask;
    }
}

void fontViewFlush(const FontView *view, int y, int height) {
    (void)view;
    DrawBitmap(0, (uint32_t)y, FONT_VIEW_WIDTH, (uint32_t)height, band);
}
