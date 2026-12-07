/* Editor speed on the Neo (ctest applet_editor_bench prints it): a 16 KiB
 * paragraph without new lines, then typical operations at its end, timed with
 * the millisecond tick. Not an example. */
#include "../../applets/editor/editor_core.h"
#include "../../applets/editor/font_view.h"

#include <neo/applet.h>
#include <neo/syscalls.h>

NEO_APPLET(0xFF7E, "Editor bench", "matneo Edit speed test", 0, 1);

enum { capacity = 16 * 1024 };
static char text[capacity];
static Editor editor;

static void show(int row, const char *label, uint32_t ms) {
    char line[42];
    int at = 0;
    while (*label) line[at++] = *label++;
    char digits[11];
    int count = 0;
    do {
        digits[count++] = (char)('0' + ms % 10);
        ms /= 10;
    } while (ms);
    while (count) line[at++] = digits[--count];
    line[at++] = ' ';
    line[at++] = 'm';
    line[at++] = 's';
    line[at] = 0;
    SetCursor((uint32_t)row, 1, NEO_CURSOR_HIDE);
    PutStringRaw(line);
}

static FontView fontView;

/* Ten redraws of a full screen of text: with the Small font applet (lines
 * composed in RAM, one DrawBitmap each) and with the OS's text calls (4 rows
 * of 41 characters). Measured first, the results overwrite the screen. */
static uint32_t fontRedraw = 0;
static uint32_t systemRedraw = 0;
static int fontRows = 0;

static void measureRedraw(void) {
    static const char sample[] = "The quick brown fox jumps over the lazy dog, smorgasbord 0123456789 again";
    if (fontViewLoad(&fontView, 0xAF00)) {
        fontRows = FONT_VIEW_HEIGHT / fontView.height;
        uint32_t start = GetUptimeMilliseconds();
        for (int i = 0; i < 10; ++i) {
            for (int row = 0; row < fontRows; ++row) {
                fontViewClear(&fontView);
                fontViewText(&fontView, 2, sample, (int)sizeof sample - 1);
                if (row == 1) fontViewInvert(&fontView, 40, 41);
                fontViewFlush(&fontView, row * fontView.height, fontView.height);
            }
        }
        fontRedraw = GetUptimeMilliseconds() - start;
    }
    char line[42];
    for (int i = 0; i < 41; ++i) line[i] = sample[i];
    line[41] = 0;
    uint32_t start = GetUptimeMilliseconds();
    for (int i = 0; i < 10; ++i) {
        for (int row = 1; row <= 4; ++row) {
            SetCursor((uint32_t)row, 1, NEO_CURSOR_HIDE);
            PutStringRaw(line);
        }
    }
    systemRedraw = GetUptimeMilliseconds() - start;
}

static void run(void) {
    measureRedraw();
    ClearScreen();
    editorInit(&editor, text, capacity, 41, 3);
    for (uint32_t i = 0; i < capacity - 64; ++i) text[i] = (char)((i % 7 == 6) ? ' ' : 'a' + i % 7);
    editorSetText(&editor, text, capacity - 64);
    uint32_t start = GetUptimeMilliseconds();
    editorTextEnd(&editor);
    show(1, "to the end: ", GetUptimeMilliseconds() - start);
    start = GetUptimeMilliseconds();
    for (int i = 0; i < 10; ++i) editorInsert(&editor, 'x');
    show(2, "10 keys typed at the end: ", GetUptimeMilliseconds() - start);
    start = GetUptimeMilliseconds();
    for (int i = 0; i < 10; ++i) editorUp(&editor);
    show(3, "10 x Up: ", GetUptimeMilliseconds() - start);
    start = GetUptimeMilliseconds();
    int row = 0, column = 0;
    for (int i = 0; i < 10; ++i) editorCursorCell(&editor, &row, &column);
    show(4, "10 x cursor cell: ", GetUptimeMilliseconds() - start);
    /* The same paragraph wrapped by the Small font's widths. */
    uint32_t wrapped = 0;
    if (fontView.font) {
        editorSetWidths(&editor, fontView.widths, FONT_VIEW_WIDTH - 4);
        start = GetUptimeMilliseconds();
        for (int i = 0; i < 10; ++i) editorUp(&editor);
        wrapped = GetUptimeMilliseconds() - start;
    }
    /* Wait for a key, then the redraw times. */
    WaitForKey();
    ClearScreen();
    show(1, "10 x Small screen: ", fontRedraw);
    show(2, "10 x system font screen: ", systemRedraw);
    show(3, "10 x Up, Small widths: ", wrapped);
}

void ProcessMessage(uint32_t message, uint32_t param, uint32_t *status) {
    (void)param;
    *status = 0;
    if (message == MSG_SETFOCUS) run();
}
