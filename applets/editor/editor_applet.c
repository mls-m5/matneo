/* matneo Edit: a small text editor applet (docs/editor.md). Eight files in
 * the OS file system like AlphaWord's (File 1-8 keys); the open one is edited
 * in a RAM copy and saved when leaving, switching files and every 64 edits.
 * The portable editing logic is in editor_core.c and the keyboard layouts in
 * keyboard_layout.c (both tested on the host). */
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
    fileCount = 8,
    editsPerSave = 64,
};

/* The File 1-8 keys; their codes are also the files' tags (as AlphaWord's). */
static const uint8_t fileKeys[fileCount] = {NEO_KEY_FILE_1, NEO_KEY_FILE_2, NEO_KEY_FILE_3, NEO_KEY_FILE_4,
                                            NEO_KEY_FILE_5, NEO_KEY_FILE_6, NEO_KEY_FILE_7, NEO_KEY_FILE_8};

static char text[textCapacity];
static Editor editor;
static KeyboardLayout layout = LAYOUT_SWEDISH;
static int started = 0;
static int savedReleaseEvents = 0;
static int currentFile = 0;               /* 0..7 */
static int fileId = 0;                    /* OS id of the current file, 0 = none */
static uint32_t cursors[fileCount];       /* cursor per file while the applet runs */
static int unsavedEdits = 0;
static const char *message = 0;           /* shown once on the status row */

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
    uint32_t length = 0;
    if (fileId > 0 && FileOpen((uint32_t)fileId, NEO_FILE_OPEN_REWIND) > 0) {
        const int32_t size = FileQuerySize((uint32_t)fileId);
        if (size > 0) {
            const uint32_t wanted = (uint32_t)size < textCapacity ? (uint32_t)size : textCapacity;
            const int32_t read = FileReadBuffer((uint32_t)fileId, text, wanted);
            if (read > 0) length = (uint32_t)read;
        }
        FileClose();
    }
    else {
        message = "No file space";
    }
    editorSetText(&editor, text, length);
    editor.cursor = cursors[slot] <= length ? cursors[slot] : length;
    unsavedEdits = 0;
}

/* Writes the editor's text back to its file (if it changed). */
static void saveFile(void) {
    cursors[currentFile] = editor.cursor;
    if (!editor.modified || fileId <= 0) return;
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
    }
    else {
        message = "Could not save!";
    }
}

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
    at = append(line, at, "File ");
    at = appendNumber(line, at, (uint32_t)currentFile + 1);
    at = append(line, at, editor.modified ? "* " : "  ");
    at = append(line, at, layoutName(layout));
    at = append(line, at, "  ");
    if (message) {
        at = append(line, at, message);
        message = 0;
    }
    else {
        at = appendNumber(line, at, editor.length);
        at = append(line, at, " chars  Cmd-L layout");
    }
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
    for (int slot = 0; slot < fileCount; ++slot) {
        if (key == fileKeys[slot]) {
            saveFile();
            loadFile(slot);
            draw();
            return NEO_REPLY_NONE;
        }
    }
    switch (key) {
    case NEO_KEY_ESC:
        saveFile();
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
        if (!editorInsert(&editor, (char)c)) message = "The file is full";
        break;
    }
    }
    if (editor.modified && ++unsavedEdits >= editsPerSave) saveFile();
    draw();
    return NEO_REPLY_NONE;
}

void ProcessMessage(uint32_t message, uint32_t param, uint32_t *status) {
    *status = NEO_REPLY_NONE;
    switch (message) {
    case MSG_SETFOCUS:
        if (!started) {
            editorInit(&editor, text, textCapacity, screenColumns, textRows);
            /* Create the eight files at once, as AlphaWord does, so file
             * transfer tools see them all. */
            for (int slot = 0; slot < fileCount; ++slot) findOrCreateFile(slot);
            started = 1;
        }
        /* Read the file again: it may have changed (NEO Manager, neotools). */
        loadFile(currentFile);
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
        if (editorInsert(&editor, (char)param)) draw();

        break;
    default:
        break;
    }
}
