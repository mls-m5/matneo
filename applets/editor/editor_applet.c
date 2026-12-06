/* matneo Edit: a small text editor applet (docs/editor.md). The text lives in
 * the applet's RAM; the portable editing logic is in editor_core.c and the
 * keyboard layouts in keyboard_layout.c (both tested on the host). */
#include "editor_core.h"
#include "keyboard_layout.h"

#include <neo/applet.h>
#include <neo/syscalls.h>

NEO_APPLET(0xFF71, "matneo Edit", "Text editor with US and Swedish layouts", 0, 1);

enum {
    /* The system font has 42 columns x 4 rows; writing the 42nd column moves
     * the OS cursor on (after the last row to row 1), so 41 are used. */
    screenColumns = 41,
    textRows = 3,       /* the fourth row is the status row */
    statusRow = 4,
    textCapacity = 16 * 1024,
};

static char text[textCapacity];
static Editor editor;
static KeyboardLayout layout = LAYOUT_SWEDISH;
static int started = 0;
static int savedReleaseEvents = 0;

/* One screen row: the text padded with spaces, so old characters vanish. */
static void drawRow(void *context, int row, const char *rowText, int length) {
    (void)context;
    char line[screenColumns + 1];
    int i = 0;
    for (; i < length && i < screenColumns; ++i) line[i] = rowText[i];
    for (; i < screenColumns; ++i) line[i] = ' ';
    line[screenColumns] = 0;
    SetCursor((uint32_t)row + 1, 1, NEO_CURSOR_HIDE);
    PutStringRaw(line);
}

static int append(char *to, int at, const char *from) {
    while (*from && at < screenColumns) to[at++] = *from++;
    return at;
}

static int appendNumber(char *to, int at, uint32_t value) {
    char digits[11];
    int count = 0;
    do {
        digits[count++] = (char)('0' + value % 10);
        value /= 10;
    } while (value);
    while (count && at < screenColumns) to[at++] = digits[--count];
    return at;
}

static void drawStatus(void) {
    char line[screenColumns + 1];
    int at = 0;
    at = append(line, at, layoutName(layout));
    at = append(line, at, "  ");
    at = appendNumber(line, at, editor.length);
    at = append(line, at, " chars  Cmd-L layout  Esc quit");
    while (at < screenColumns) line[at++] = ' ';
    line[screenColumns] = 0;
    SetCursor(statusRow, 1, NEO_CURSOR_HIDE);
    PutStringRaw(line);
}

static void draw(void) {
    /* Hide the cursor first: hiding it later would restore the old cell. */
    SetCursorMode(NEO_CURSOR_HIDE);
    editorScrollToCursor(&editor);
    editorDraw(&editor, drawRow, 0);
    drawStatus();
    int row = 0;
    int column = 0;
    editorCursorCell(&editor, &row, &column);
    SetCursor((uint32_t)row + 1, (uint32_t)column + 1, NEO_CURSOR_SHOW);
}

/* Handles a key event; returns NEO_REPLY_LEAVE to leave the applet. */
static uint32_t handleKey(uint16_t event) {
    if (event & NEO_MOD_KEY_UP) return NEO_REPLY_NONE;
    const uint8_t key = (uint8_t)event;
    if ((event & NEO_MOD_CMD) && key == 0x13) { /* Cmd-L */
        layout = (KeyboardLayout)((layout + 1) % LAYOUT_COUNT);
        draw();
        return NEO_REPLY_NONE;
    }
    switch (key) {
    case NEO_KEY_ESC:
        return NEO_REPLY_LEAVE;
    case NEO_KEY_LEFT:
        editorLeft(&editor);
        break;
    case NEO_KEY_RIGHT:
        editorRight(&editor);
        break;
    case NEO_KEY_UP:
        editorUp(&editor);
        break;
    case NEO_KEY_DOWN:
        editorDown(&editor);
        break;
    case NEO_KEY_HOME:
        if (event & NEO_MOD_CMD) editorTextStart(&editor);
        else editorLineStart(&editor);
        break;
    case NEO_KEY_END:
        if (event & NEO_MOD_CMD) editorTextEnd(&editor);
        else editorLineEnd(&editor);
        break;
    case NEO_KEY_BACKSPACE:
        editorBackspace(&editor);
        break;
    case NEO_KEY_DELETE:
        editorDelete(&editor);
        break;
    case NEO_KEY_TAB:
        editorInsert(&editor, ' ');
        break;
    default: {
        const uint8_t c = layoutCharacter(layout, event);
        if (!c) return NEO_REPLY_NONE;
        editorInsert(&editor, (char)c);
        break;
    }
    }
    draw();
    return NEO_REPLY_NONE;
}

void ProcessMessage(uint32_t message, uint32_t param, uint32_t *status) {
    *status = NEO_REPLY_NONE;
    switch (message) {
    case MSG_SETFOCUS:
        if (!started) {
            editorInit(&editor, text, textCapacity, screenColumns, textRows);
            started = 1;
        }
        /* Raw key events (with modifiers) instead of the OS's characters. */
        savedReleaseEvents = GetKeyReleaseEvents();
        SetKeyReleaseEvents(1);
        ClearScreen();
        draw();
        break;
    case MSG_KILLFOCUS:
        SetKeyReleaseEvents((uint32_t)savedReleaseEvents);
        break;
    case MSG_REFRESH:
        ClearScreen();
        draw();
        break;
    case MSG_KEY:
        *status = handleKey((uint16_t)param);
        break;
    case MSG_CHAR: /* only without release events */
        if (editorInsert(&editor, (char)param)) draw();
        break;
    default:
        break;
    }
}
