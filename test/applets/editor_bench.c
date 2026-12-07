/* Editor speed on the Neo (ctest applet_editor_bench prints it): a 16 KiB
 * paragraph without new lines, then typical operations at its end, timed with
 * the millisecond tick. Not an example. */
#include "../../applets/editor/editor_core.h"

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

static void run(void) {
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
}

void ProcessMessage(uint32_t message, uint32_t param, uint32_t *status) {
    (void)param;
    *status = 0;
    if (message == MSG_SETFOCUS) run();
}
