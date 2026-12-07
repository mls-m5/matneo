/* matneo Edit: a small text editor applet (docs/editor.md). Eight files in
 * the OS file system like AlphaWord's (File 1-8 keys); the open one is edited
 * in a RAM copy and saved when leaving, switching files and every 64 edits.
 * The portable editing logic is in editor_core.c and the keyboard layouts in
 * keyboard_layout.c (both tested on the host). */
#include "editor_core.h"
#include "font_view.h"
#include "keyboard_layout.h"

#include <neo/applet.h>
#include <neo/syscalls.h>

NEO_APPLET(0xFF71, "matneo Edit", "Text editor with US and Swedish layouts", 0, 1);

enum {
    /* The system font has 42 columns x 4 rows; writing the 42nd column moves
     * the OS cursor on (after the last row to row 1), so 41 are used. */
    screenColumns = 41,
    systemRows = 4,
    statusLength = 63,  /* characters of the status row before it is cut */
    /* With a font applet: text from x = 2, wrapped at 260 pixels. */
    fontMargin = 2,
    fontLineWidth = FONT_VIEW_WIDTH - 2 * fontMargin,
    defaultFont = 0xAF00, /* Small, always installed */
    textCapacity = 16 * 1024,
    fileCount = 8,
    editsPerSave = 64,
};

/* The File 1-8 keys; their codes are also the files' tags (as AlphaWord's). */
static const uint8_t fileKeys[fileCount] = {NEO_KEY_FILE_1, NEO_KEY_FILE_2, NEO_KEY_FILE_3, NEO_KEY_FILE_4,
                                            NEO_KEY_FILE_5, NEO_KEY_FILE_6, NEO_KEY_FILE_7, NEO_KEY_FILE_8};

static char text[textCapacity];
static char undoBuffer[1024]; /* one level of undo (editor_core.c) */
static Editor editor;
static int finding = 0;                   /* the Find key: typing the search text */
static char findText[32];
static int findLength = 0;
static char countText[40];                /* "123 words, 4567 characters" */
static KeyboardLayout layout = LAYOUT_SWEDISH;
static int started = 0;
static int hasRasterOp = 0; /* set at the first focus: the OS has service 19 */
static int savedReleaseEvents = 0;
static int currentFile = 0;               /* 0..7 */
static int fileId = 0;                    /* OS id of the current file, 0 = none */
static uint32_t cursors[fileCount];       /* cursor per file while the applet runs */
static int unsavedEdits = 0;
static int fileTooLarge = 0;              /* the file is longer than the buffer: never saved */
static const char *statusMessage = 0;     /* shown once on the status row */
static KeyboardLayout pcLayout = LAYOUT_SWEDISH; /* the computer's layout for Send */
static uint16_t fontId = defaultFont;     /* the chosen font applet, 0 = the system font (Cmd-F) */
static FontView fontView;                 /* the loaded font; fontView.font 0 = the OS text calls */
static int screenRows = systemRows;       /* rows of the screen, the status row included */
static int statusShown = 1;               /* the status row; hidden by typing */
static int statusPinned = 0;              /* Cmd-S: always show it */
static int usbAttached = 0;
static uint32_t sendPosition = 0;         /* next character Send types */
static int sending = 0;
enum { sendChunk = 32 }; /* key events per reply 3: the OS copies them into a small stack queue */

/* The OS id of file `slot` (0..7), creating "File n" when it is missing. */
static int findOrCreateFile(int slot) {
    int32_t id = FileFindByTag(fileKeys[slot]);
    if (id > 0) return (int)id;
    char name[] = "File 1";
    name[5] = (char)('1' + slot);
    const int32_t previous = FileGetCurrentId();
    FileClose();
    id = FileCreate(0, name, 512, 512);
    if (id <= 0) return 0;
    FileAccessTag((uint32_t)id, fileKeys[slot], 0);
    if (previous > 0) FileOpen((uint32_t)previous, NEO_FILE_OPEN_KEEP_POSITION);
    return (int)id;
}

/* Reads file `slot` into the editor. */
static void loadFile(int slot) {
    currentFile = slot;
    fileId = findOrCreateFile(slot);
    fileTooLarge = 0;
    uint32_t length = 0;
    if (fileId > 0 && FileOpen((uint32_t)fileId, NEO_FILE_OPEN_REWIND) > 0) {
        const int32_t size = FileQuerySize((uint32_t)fileId);
        if (size > 0) {
            /* A longer file (from NEO Manager or neotools) is shown in part and
             * never written back, which would cut it. */
            if ((uint32_t)size > textCapacity) {
                fileTooLarge = 1;
                statusMessage = "File over 16 KB: read only";
            }
            const uint32_t wanted = (uint32_t)size < textCapacity ? (uint32_t)size : textCapacity;
            const int32_t read = FileReadBuffer((uint32_t)fileId, text, wanted);
            if (read > 0) length = (uint32_t)read;
        }
        FileClose();
    }
    else {
        statusMessage = "No file space";
    }
    editorSetText(&editor, text, length);
    editor.cursor = cursors[slot] <= length ? cursors[slot] : length;
    unsavedEdits = 0;
}

/* Writes the editor's text back to its file (if it changed). Returns 0 when
 * there are edits that could not be written: they stay in the editor (the
 * caller must not load another file over them). */
static int saveFile(void) {
    cursors[currentFile] = editor.cursor;
    if (!editor.modified || fileId <= 0) return 1;
    if (fileTooLarge) {
        statusMessage = "File over 16 KB: not saved";
        return 1; /* read only: the edits are dropped */
    }
    int ok = 0;
    if (FileOpen((uint32_t)fileId, NEO_FILE_OPEN_REWIND) > 0) {
        const int32_t written =
            editor.length ? FileWriteBuffer((uint32_t)fileId, text, editor.length, NEO_FILE_WRITE_OVERWRITE) : 0;
        if (written == (int32_t)editor.length) {
            FileSetCurrentLength((int32_t)editor.length);
            FileSetCurrentLength(NEO_FILE_LENGTH_SAVE_CURRENT);
            ok = 1;
        }
        FileClose();
    }
    if (ok) {
        editor.modified = 0;
        unsavedEdits = 0;
        return 1;
    }
    statusMessage = "Could not save! Edits kept";
    return 0;
}

static int append(char *to, int at, const char *from) {
    while (*from && at < statusLength) to[at++] = *from++;
    return at;
}

/* "Send for a <layout> PC" for the status row (Cmd-K). */
static const char *sendLayoutMessage(void) {
    static char message[32];
    int at = append(message, 0, "Send for PC layout ");
    at = append(message, at, layoutName(pcLayout));
    message[at] = 0;
    return message;
}

static int appendNumber(char *to, int at, uint32_t value) {
    char digits[11];
    int count = 0;
    do {
        digits[count++] = (char)('0' + value % 10);
        value /= 10;
    } while (value);
    while (count && at < statusLength) to[at++] = digits[--count];
    return at;
}

/* The status row's text (without padding); *cursor receives the column of
 * the Find cursor (-1 without). */
static int statusText(char *line, int *cursor) {
    int at = 0;
    *cursor = -1;
    if (finding) {
        at = append(line, at, "Find: ");
        for (int i = 0; i < findLength && at < statusLength; ++i) line[at++] = findText[i];
        *cursor = at;
        if (statusMessage) {
            at = append(line, at, "  ");
            at = append(line, at, statusMessage);
        }
        statusMessage = 0;
        return at;
    }
    at = append(line, at, "File ");
    at = appendNumber(line, at, (uint32_t)currentFile + 1);
    at = append(line, at, editor.modified ? "* " : "  ");
    at = append(line, at, layoutName(layout));
    if (usbAttached) {
        at = append(line, at, " USB PC:");
        at = append(line, at, layoutName(pcLayout));
    }
    at = append(line, at, "  ");
    if (statusMessage) {
        at = append(line, at, statusMessage);
        statusMessage = 0;
    }
    else {
        at = appendNumber(line, at, editor.length);
        at = append(line, at, " chars  Cmd-L layout");
    }
    return at;
}

/* ---------------------------------------------- the system font (OS text) */

/* One screen row: the text padded with spaces, so old characters vanish. */
static void drawSystemRow(void *context, int row, const char *rowText, int length) {
    (void)context;
    char line[screenColumns + 1];
    int i = 0;
    for (; i < length && i < screenColumns; ++i) line[i] = rowText[i];
    for (; i < screenColumns; ++i) line[i] = ' ';
    line[screenColumns] = 0;
    SetCursor((uint32_t)row + 1, 1, NEO_CURSOR_HIDE);
    PutStringRaw(line);
}

/* A one-pixel line (DrawBitmap: one 8-pixel band, a byte per column, bit 0
 * on top), for the underline when RasterOp is missing. */
static const uint8_t underline[6 * screenColumns] = {[0 ... 6 * screenColumns - 1] = 0x01};

/* The selection, inverted on the drawn rows (text cells are 6 x 16 pixels,
 * column 1 at x = 12). Without RasterOp (Neo OS 3.01, slot 19 empty) it is
 * underlined instead, with DrawBitmap on the cells' bottom pixel row. */
static void drawSystemSelection(void) {
    uint32_t start = 0;
    uint32_t end = 0;
    if (!editorSelection(&editor, &start, &end)) return;
    uint32_t line = editor.top;
    for (int row = 0; row < editor.rows && line <= editor.length; ++row) {
        const uint32_t length = editorLineLength(&editor, line);
        const uint32_t from = start > line ? start : line;
        const uint32_t to = end < line + length ? end : line + length;
        if (from < to) {
            const uint32_t x = 12 + 6 * (from - line);
            if (hasRasterOp) RasterOp(x, 16 * (uint32_t)row, 6 * (to - from), 16, 0, NEO_ROP_INVERT);
            else DrawBitmap(x, 16 * (uint32_t)row + 15, 6 * (to - from), 1, underline);
        }
        line = editorNextLine(&editor, line);
    }
}

static void drawSystem(void) {
    editorDraw(&editor, drawSystemRow, 0);
    drawSystemSelection();
    if (statusShown) {
        char line[statusLength + 1];
        int cursor = 0;
        int at = statusText(line, &cursor);
        if (at > screenColumns) at = screenColumns;
        while (at < screenColumns) line[at++] = ' ';
        line[screenColumns] = 0;
        SetCursor((uint32_t)screenRows, 1, NEO_CURSOR_HIDE);
        PutStringRaw(line);
        if (cursor >= 0) {
            SetCursor((uint32_t)screenRows, (uint32_t)(cursor < screenColumns ? cursor + 1 : screenColumns),
                      NEO_CURSOR_SHOW);
            return;
        }
    }
    if (finding) return;
    uint32_t start = 0;
    uint32_t end = 0;
    if (editorSelection(&editor, &start, &end)) return; /* the inverted text shows where */
    int row = 0;
    int column = 0;
    editorCursorCell(&editor, &row, &column);
    SetCursor((uint32_t)row + 1, (uint32_t)column + 1, NEO_CURSOR_SHOW);
}

/* ------------------------------------------------------- a font applet */

/* What drawFontRow marks: the cursor row and x (-1: none) and the selection. */
static int cursorRow = -1;
static int cursorX = 0;
static uint32_t selectionStart = 0;
static uint32_t selectionEnd = 0;

/* A 1-pixel bar left of x (in the gap column glyphs keep on their right). */
static void invertCursor(int x) { fontViewInvert(&fontView, x - 1, x); }

static void drawFontRow(void *context, int row, const char *rowText, int length) {
    (void)context;
    const uint32_t line = (uint32_t)(rowText - text);
    fontViewClear(&fontView);
    fontViewText(&fontView, fontMargin, rowText, length);
    const uint32_t from = selectionStart > line ? selectionStart : line;
    const uint32_t to = selectionEnd < line + (uint32_t)length ? selectionEnd : line + (uint32_t)length;
    if (length && from < to) {
        fontViewInvert(&fontView, fontMargin + editorTextWidth(&editor, line, from - line),
                       fontMargin + editorTextWidth(&editor, line, to - line));
    }
    if (row == cursorRow) invertCursor(cursorX);
    fontViewFlush(&fontView, row * fontView.height, fontView.height);
}

static void drawFont(void) {
    const int height = fontView.height;
    selectionStart = selectionEnd = 0;
    cursorRow = -1;
    if (!editorSelection(&editor, &selectionStart, &selectionEnd) && !finding) {
        int column = 0;
        editorCursorCell(&editor, &cursorRow, &column);
        const uint32_t line = editorLineStartOf(&editor, editor.cursor);
        cursorX = fontMargin + editorTextWidth(&editor, line, editor.cursor - line);
    }
    editorDraw(&editor, drawFontRow, 0);
    /* The rows between the text and the status row (or the screen's end). */
    const int textEnd = editor.rows * height;
    const int statusTop = statusShown ? FONT_VIEW_HEIGHT - height : FONT_VIEW_HEIGHT;
    fontViewClear(&fontView);
    for (int y = textEnd; y < statusTop; y += height) {
        fontViewFlush(&fontView, y, statusTop - y < height ? statusTop - y : height);
    }
    if (!statusShown) return;
    /* The status row: white on black at the bottom. */
    char line[statusLength + 1];
    int cursor = 0;
    const int length = statusText(line, &cursor);
    const int x = fontViewText(&fontView, fontMargin, line, cursor >= 0 ? cursor : length);
    if (cursor >= 0) fontViewText(&fontView, x, line + cursor, length - cursor);
    fontViewInvert(&fontView, 0, FONT_VIEW_WIDTH);
    if (cursor >= 0) invertCursor(x);
    fontViewFlush(&fontView, statusTop, height);
}

/* ----------------------------------------------------------------- both */

/* Applies the chosen font: the line width and rows of the editor. */
static void applyFont(void) {
    if (fontId && fontViewLoad(&fontView, fontId)) {
        editorSetWidths(&editor, fontView.widths, fontLineWidth);
        screenRows = FONT_VIEW_HEIGHT / fontView.height;
    }
    else {
        if (fontId) statusMessage = "Font missing: system font";
        fontId = 0;
        fontView.font = 0;
        editorSetWidths(&editor, 0, screenColumns);
        screenRows = systemRows;
    }
}

static void draw(void) {
    /* Hide the cursor first: hiding it later would restore the old cell. */
    SetCursorMode(NEO_CURSOR_HIDE);
    if (statusMessage || finding || statusPinned) statusShown = 1;
    const int rows = screenRows - statusShown;
    editor.rows = rows < 1 ? 1 : rows;
    editorScrollToCursor(&editor);
    if (fontView.font) drawFont();
    else drawSystem();
}

/* Cmd-F: the next font applet, after the last one the system font. */
static void nextFont(void) {
    fontId = fontViewNext(fontId);
    applyFont();
    ClearScreen(); /* the system font does not cover the whole screen */
    if (!fontId) {
        statusMessage = "Font: System";
        return;
    }
    static char message[48];
    char name[40];
    int at = append(message, 0, "Font: ");
    if (fontViewName(fontId, name)) at = append(message, at, name);
    message[at < (int)sizeof message ? at : (int)sizeof message - 1] = 0;
    statusMessage = message;
}

/* Cut, copy and paste go through the OS clipboard, shared with AlphaWord. */
static void copySelection(int cut) {
    uint32_t start = 0;
    uint32_t end = 0;
    if (!editorSelection(&editor, &start, &end)) return;
    if (ClipboardSet(text + start, end - start, 1) < 0) {
        statusMessage = "Clipboard full";
        return;
    }
    if (cut) editorDeleteSelection(&editor);
}

static void paste(void) {
    /* Plain text: AlphaWord's clipboard holds formatting codes. Older OS
     * versions may write up to the raw length in plain mode (betawise
     * os3k_file.h), so there must be room for that too. The selection is
     * replaced only when something is pasted. */
    const uint32_t raw = ClipboardGetLength(NEO_CLIPBOARD_RAW);
    const uint32_t length = ClipboardGetLength(NEO_CLIPBOARD_PLAIN);
    if (length == 0) return;
    uint32_t start = 0;
    uint32_t end = 0;
    const uint32_t selected = editorSelection(&editor, &start, &end) ? end - start : 0;
    if ((raw > length ? raw : length) > textCapacity - editor.length + selected) {
        statusMessage = "No room to paste";
        return;
    }
    editorDeleteSelection(&editor);
    /* Read into the free space after the text, then move it to the cursor. */
    const int32_t read = ClipboardGet(text + editor.length, length, NEO_CLIPBOARD_PLAIN);
    if (read > 0) editorInsertFromTail(&editor, (uint32_t)read);
}

/* The Find key: the status row takes the search text, Enter finds the next
 * place (and again), Esc ends. */
static void handleFindKey(uint16_t event) {
    const uint8_t key = (uint8_t)event;
    if (key == NEO_KEY_ESC || key == NEO_KEY_FIND) {
        finding = 0;
    }
    else if (key == NEO_KEY_ENTER) {
        if (!editorFind(&editor, findText, (uint32_t)findLength)) statusMessage = "not found";
    }
    else if (key == NEO_KEY_BACKSPACE) {
        if (findLength) --findLength;
    }
    else {
        const uint8_t c = layoutCharacter(layout, event);
        if (c && c != '\r' && findLength < (int)sizeof findText) findText[findLength++] = (char)c;
    }
    draw();
}

static void showCounts(void) {
    int at = appendNumber(countText, 0, editorCountWords(&editor));
    at = append(countText, at, " words, ");
    at = appendNumber(countText, at, editor.length);
    at = append(countText, at, " characters");
    countText[at < (int)sizeof countText ? at : (int)sizeof countText - 1] = 0;
    statusMessage = countText;
}

/* Logical key codes of letters used with Cmd. */
enum {
    keyA = 0x18,
    keyC = 0x41,
    keyF = 0x19,
    keyI = 0x1C,
    keyK = 0x12,
    keyL = 0x13,
    keyS = 0x17,
    keyV = 0x44,
    keyX = 0x42,
    keyZ = 0x43
};

/* Handles a key event; returns NEO_REPLY_LEAVE to leave the applet. */
static uint32_t handleKey(uint16_t event) {
    if (event & NEO_MOD_KEY_UP) return NEO_REPLY_NONE;
    if (finding) {
        handleFindKey(event);
        return NEO_REPLY_NONE;
    }
    const uint8_t key = (uint8_t)event;
    const int shift = (event & NEO_MOD_SHIFT) != 0;
    const int word = (event & (NEO_MOD_OPTION | NEO_MOD_CTRL)) != 0; /* Option or Ctrl: by words */
    if (event & NEO_MOD_CMD) {
        switch (key) {
        case keyL:
            layout = layoutNext(layout);
            break;
        case keyK: /* the computer's layout for Send */
            pcLayout = layoutNext(pcLayout);
            statusMessage = sendLayoutMessage();
            break;
        case keyX:
        case keyC:
            copySelection(key == keyX);
            break;
        case keyV:
            paste();
            break;
        case keyZ:
            if (!editorUndo(&editor)) statusMessage = "Nothing to undo";
            break;
        case keyA:
            editorSelectAll(&editor);
            break;
        case keyI:
            showCounts();
            break;
        case keyF:
            nextFont();
            break;
        case keyS:
            statusPinned = !statusPinned;
            statusMessage = statusPinned ? "Status row: always" : "Status row: hides when typing";
            break;
        case NEO_KEY_HOME:
            if (shift) editorSelectStart(&editor);
            else editorSelectNone(&editor);
            editorTextStart(&editor);
            break;
        case NEO_KEY_END:
            if (shift) editorSelectStart(&editor);
            else editorSelectNone(&editor);
            editorTextEnd(&editor);
            break;
        default:
            return NEO_REPLY_NONE;
        }
        draw();
        return NEO_REPLY_NONE;
    }
    for (int slot = 0; slot < fileCount; ++slot) {
        if (key == fileKeys[slot]) {
            if (saveFile()) loadFile(slot); /* else keep the edits, warned */
            statusShown = 1;
            draw();
            return NEO_REPLY_NONE;
        }
    }
    switch (key) {
    case NEO_KEY_ESC:
        saveFile();
        return NEO_REPLY_LEAVE;
    case NEO_KEY_FIND:
        finding = 1;
        break;
    case NEO_KEY_LEFT:
    case NEO_KEY_RIGHT:
    case NEO_KEY_UP:
    case NEO_KEY_DOWN:
    case NEO_KEY_HOME:
    case NEO_KEY_END:
        /* Shift extends the selection, other movement drops it. */
        if (shift) editorSelectStart(&editor);
        else editorSelectNone(&editor);
        if (key == NEO_KEY_LEFT) word ? editorWordLeft(&editor) : editorLeft(&editor);
        else if (key == NEO_KEY_RIGHT) word ? editorWordRight(&editor) : editorRight(&editor);
        else if (key == NEO_KEY_UP) editorUp(&editor);
        else if (key == NEO_KEY_DOWN) editorDown(&editor);
        else if (key == NEO_KEY_HOME) (event & NEO_MOD_CTRL) ? editorTextStart(&editor) : editorLineStart(&editor);
        else (event & NEO_MOD_CTRL) ? editorTextEnd(&editor) : editorLineEnd(&editor);
        break;
    case NEO_KEY_BACKSPACE:
        statusShown = statusPinned;
        word ? editorDeleteWordLeft(&editor) : editorBackspace(&editor);
        break;
    case NEO_KEY_DELETE:
        statusShown = statusPinned;
        word ? editorDeleteWordRight(&editor) : editorDelete(&editor);
        break;
    case NEO_KEY_TAB:
        statusShown = statusPinned;
        editorInsert(&editor, ' ');
        break;
    default: {
        const uint8_t c = layoutCharacter(layout, event);
        if (!c) return NEO_REPLY_NONE;
        statusShown = statusPinned; /* typing gives the status row to the text */
        if (!editorInsert(&editor, (char)c)) statusMessage = "The file is full";
        break;
    }
    }
    if (editor.modified && ++unsavedEdits >= editsPerSave) saveFile();
    draw();
    return NEO_REPLY_NONE;
}

/* Fills the request's output with the key events of the next characters. */
static uint32_t sendMore(struct NeoUsbRequest *request) {
    uint32_t capacity = request->outputCapacity;
    if (capacity > 2 * sendChunk) capacity = 2 * sendChunk;
    const uint32_t written =
        layoutTypeKeys(pcLayout, text, editor.length, &sendPosition, (uint8_t *)request->output, capacity);
    if (written == 0) {
        if (sendPosition >= editor.length) {
            sending = 0;
            statusMessage = "Sent";
            draw();
        }
        return 0; /* nothing fits now (no room): the next poll continues */
    }
    request->outputLength = written;
    return NEO_USB_REPLY_KEYS;
}

/* USB keyboard mode: the Neo is the computer's keyboard. Keys pass through
 * by position (right when the Neo and the computer use the same layout);
 * Send types the open file with key events for the computer's layout. */
static uint32_t handleUsb(uint32_t code, struct NeoUsbRequest *request) {
    switch (code) {
    case MSG_USB_PLUG:
        usbAttached = 1;
        sending = 0;
        statusMessage = "USB: Send types, Cmd-K PC layout";
        draw();
        return NEO_USB_REPLY_NO_SCREEN;
    case MSG_USB_UNPLUG:
        usbAttached = 0;
        sending = 0;
        draw();
        return 0;
    case MSG_USB_KEY_DOWN: {
        /* Read bytes: the OS's buffer need not be word aligned. */
        const uint8_t *input = (const uint8_t *)request->input;
        const uint16_t event = request->inputLength >= 2 ? (uint16_t)(input[0] << 8 | input[1]) : 0;
        const uint8_t key = (uint8_t)event;
        if ((event & NEO_MOD_CMD) && key == 0x12) { /* Cmd-K: the computer's layout */
            pcLayout = layoutNext(pcLayout);
            statusMessage = sendLayoutMessage();
            draw();
            return 1; /* not passed on */
        }
        if (key == NEO_KEY_SEND && !(event & (NEO_MOD_CMD | NEO_MOD_CTRL))) {
            sendPosition = 0;
            sending = 1;
            statusMessage = "Sending...";
            draw();
            return sendMore(request);
        }
        return 0;
    }
    case MSG_USB_SEND_POLL:
    case MSG_USB_SEND_DRAINED:
        return sending ? sendMore(request) : 0;
    default:
        return 0;
    }
}

void ProcessMessage(uint32_t message, uint32_t param, uint32_t *status) {
    *status = NEO_REPLY_NONE;
    switch (message) {
    case MSG_SETFOCUS:
        if (!started) {
            editorInit(&editor, text, textCapacity, screenColumns, systemRows - 1);
            editorSetUndoBuffer(&editor, undoBuffer, sizeof undoBuffer);
            /* Create the eight files at once, as AlphaWord does, so file
             * transfer tools see them all. */
            for (int slot = 0; slot < fileCount; ++slot) findOrCreateFile(slot);
            hasRasterOp = neo_syscall_available(NEO_SYSCALL_RASTER_OP);
            started = 1;
        }
        /* The font applet again: its place in the applet table can change. */
        applyFont();
        statusShown = 1;
        /* Read the file again: it may have changed (NEO Manager, neotools).
         * Edits that could not be saved are kept instead (and saved now if
         * there is room again). */
        if (!editor.modified || saveFile()) loadFile(currentFile);
        /* Raw key events (with modifiers) instead of the OS's characters. */
        savedReleaseEvents = GetKeyReleaseEvents();
        SetKeyReleaseEvents(1);
        ClearScreen();
        draw();
        break;
    case MSG_KILLFOCUS:
        saveFile();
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
        statusShown = statusPinned;
        if (editorInsert(&editor, (char)param)) draw();
        break;
    case MSG_USB_PLUG:
    case MSG_USB_KEY_DOWN:
    case MSG_USB_KEY_UP:
    case MSG_USB_SEND_POLL:
    case MSG_USB_SEND_DRAINED:
    case MSG_USB_UNPLUG:
        *status = handleUsb(message, (struct NeoUsbRequest *)param);

        break;
    default:
        break;
    }
}
