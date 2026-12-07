#include "editor_core.h"

static void moveBytes(char *to, const char *from, uint32_t count) {
    if (to < from) {
        while (count--) *to++ = *from++;
    }
    else if (to > from) {
        to += count;
        from += count;
        while (count--) *--to = *--from;
    }
}

void editorInit(Editor *editor, char *buffer, uint32_t capacity, int columns, int rows) {
    editor->text = buffer;
    editor->capacity = capacity;
    editor->length = 0;
    editor->cursor = 0;
    editor->top = 0;
    editor->columns = columns < 1 ? 1 : columns;
    editor->widths = 0;
    editor->rows = rows < 1 ? 1 : rows;
    editor->wantedColumn = -1;
    editor->modified = 0;
    editor->anchor = 0;
    editor->selecting = 0;
    editor->undoBuffer = 0;
    editor->undoCapacity = 0;
    editor->undoPosition = 0;
    editor->undoRemoved = 0;
    editor->undoInserted = 0;
    editor->undoState = 0;
    editor->checkpointCount = 0;
}

void editorSetText(Editor *editor, const char *text, uint32_t length) {
    if (length > editor->capacity) length = editor->capacity;
    moveBytes(editor->text, text, length);
    editor->length = length;
    editor->cursor = 0;
    editor->top = 0;
    editor->wantedColumn = -1;
    editor->modified = 0;
    editor->selecting = 0;
    editor->undoState = 0;
    editor->checkpointCount = 0;
}

/* ------------------------------------------------------------- line layout */

void editorSetWidths(Editor *editor, const uint8_t *widths, int lineWidth) {
    editor->widths = widths;
    editor->columns = lineWidth < 1 ? 1 : lineWidth;
    editor->wantedColumn = -1;
    editor->checkpointCount = 0;
}

static inline int widthOf(const uint8_t *widths, uint8_t c) {
    if (!widths) return 1;
    const int width = widths[c];
    return width ? width : 1;
}

int editorCharWidth(const Editor *editor, uint8_t c) {
    return widthOf(editor->widths, c);
}

int editorTextWidth(const Editor *editor, uint32_t from, uint32_t count) {
    if (!editor->widths) return (int)count;
    int width = 0;
    for (uint32_t i = 0; i < count; ++i) width += editorCharWidth(editor, (uint8_t)editor->text[from + i]);
    return width;
}

/* Length of the wrapped line starting at `start`. *next receives where the
 * next line starts (skipping the newline or the space the line breaks at).
 * A character that does not fit in the line width starts a new line. */
static uint32_t layoutLine(const Editor *editor, uint32_t start, uint32_t *next) {
    const int lineWidth = editor->columns;
    const uint8_t *widths = editor->widths;
    int width = 0;
    uint32_t i = start;
    uint32_t lastSpace = 0;
    int haveSpace = 0;
    while (i < editor->length) {
        const char c = editor->text[i];
        if (c == EDITOR_NEWLINE) {
            *next = i + 1;
            return i - start;
        }
        const int charWidth = widthOf(widths, (uint8_t)c);
        if (width + charWidth > lineWidth && i > start) {
            if (c == ' ') {
                *next = i + 1;
                return i - start;
            }
            if (haveSpace) {
                *next = lastSpace + 1;
                return lastSpace - start;
            }
            *next = i; /* a word longer than the line is cut */
            return i - start;
        }
        if (c == ' ') {
            lastSpace = i;
            haveSpace = 1;
        }
        width += charWidth;
        ++i;
    }
    *next = editor->length + 1;
    return i - start;
}

uint32_t editorNextLine(const Editor *editor, uint32_t lineStart) {
    uint32_t next = 0;
    layoutLine(editor, lineStart, &next);
    return next;
}

uint32_t editorLineLength(const Editor *editor, uint32_t lineStart) {
    uint32_t next = 0;
    return layoutLine(editor, lineStart, &next);
}

/* Start of the hard line (paragraph) containing `offset`. */
static uint32_t paragraphStart(const Editor *editor, uint32_t offset) {
    while (offset > 0 && editor->text[offset - 1] != EDITOR_NEWLINE) --offset;
    return offset;
}

enum { checkpointSpacing = 512 };

/* Called for every edit at `position`: a line's wrapping looks at most
 * `columns` bytes past its start (every character is at least 1 wide), so
 * earlier line starts stay valid. */
static void forgetCheckpoints(Editor *editor, uint32_t position) {
    int count = 0;
    while (count < editor->checkpointCount && editor->checkpoints[count] + (uint32_t)editor->columns < position) {
        ++count;
    }
    editor->checkpointCount = count;
}

uint32_t editorLineStartOf(const Editor *editor, uint32_t offset) {
    /* The cache is not part of the editor's visible state. */
    Editor *cache = (Editor *)editor;
    /* The nearest known line start at or before the offset... */
    int index = editor->checkpointCount - 1;
    while (index >= 0 && editor->checkpoints[index] > offset) --index;
    const uint32_t checkpoint = index >= 0 ? editor->checkpoints[index] : 0;
    /* ...unless a new line comes after it: then the paragraph starts there. */
    uint32_t start = offset;
    while (start > checkpoint && editor->text[start - 1] != EDITOR_NEWLINE) --start;
    if (index < 0 && start > 0) start = paragraphStart(editor, start);
    uint32_t lastCheckpoint = index >= 0 ? checkpoint : 0;
    for (;;) {
        const uint32_t next = editorNextLine(editor, start);
        if (next > offset) return start;
        start = next;
        if (start >= lastCheckpoint + checkpointSpacing && cache->checkpointCount < EDITOR_CHECKPOINTS &&
            (cache->checkpointCount == 0 || start > cache->checkpoints[cache->checkpointCount - 1])) {
            cache->checkpoints[cache->checkpointCount++] = start;
            lastCheckpoint = start;
        }
    }
}

static uint32_t previousLineStart(const Editor *editor, uint32_t lineStart) {
    if (lineStart == 0) return 0;
    return editorLineStartOf(editor, lineStart - 1);
}

/* ------------------------------------------------------------------ editing */

enum { UNDO_NONE, UNDO_CLOSED, UNDO_TYPING, UNDO_BACKSPACE, UNDO_DELETE };

/* Notes the edit "replace `removed` bytes at `position` by `inserted` new
 * ones" for undo, before it happens. Runs of typing, Backspace and Delete
 * grow one record. */
static void recordUndo(Editor *editor, uint32_t position, uint32_t removed, uint32_t inserted, int kind) {
    char *buffer = editor->undoBuffer;
    if (!buffer) return;
    if (kind == UNDO_TYPING && editor->undoState == UNDO_TYPING && removed == 0 &&
        position == editor->undoPosition + editor->undoInserted) {
        editor->undoInserted += inserted;
        return;
    }
    if (kind == UNDO_BACKSPACE && editor->undoState == UNDO_BACKSPACE && editor->undoInserted == 0 &&
        position + removed == editor->undoPosition && editor->undoRemoved + removed <= editor->undoCapacity) {
        moveBytes(buffer + removed, buffer, editor->undoRemoved);
        moveBytes(buffer, editor->text + position, removed);
        editor->undoRemoved += removed;
        editor->undoPosition = position;
        return;
    }
    if (kind == UNDO_DELETE && editor->undoState == UNDO_DELETE && editor->undoInserted == 0 &&
        position == editor->undoPosition && editor->undoRemoved + removed <= editor->undoCapacity) {
        moveBytes(buffer + editor->undoRemoved, editor->text + position, removed);
        editor->undoRemoved += removed;
        return;
    }
    if (removed > editor->undoCapacity) {
        editor->undoState = UNDO_NONE; /* too big to keep */
        return;
    }
    moveBytes(buffer, editor->text + position, removed);
    editor->undoPosition = position;
    editor->undoRemoved = removed;
    editor->undoInserted = inserted;
    editor->undoState = kind;
}

/* Replaces `removed` bytes at `position` by `inserted` bytes from `bytes`
 * (which must not point into the text); the cursor goes after them. */
static int replaceText(Editor *editor, uint32_t position, uint32_t removed, const char *bytes, uint32_t inserted,
                       int kind) {
    if (editor->length - removed + inserted > editor->capacity) return 0;
    recordUndo(editor, position, removed, inserted, kind);
    forgetCheckpoints(editor, position);
    const uint32_t tail = position + removed;
    moveBytes(editor->text + position + inserted, editor->text + tail, editor->length - tail);
    moveBytes(editor->text + position, bytes, inserted);
    editor->length = editor->length - removed + inserted;
    editor->cursor = position + inserted;
    editor->selecting = 0;
    editor->wantedColumn = -1;
    editor->modified = 1;
    if (editor->top > editor->cursor) editor->top = editorLineStartOf(editor, editor->cursor);
    editorScrollToCursor(editor);
    return 1;
}

int editorSelection(const Editor *editor, uint32_t *start, uint32_t *end) {
    if (!editor->selecting || editor->anchor == editor->cursor) return 0;
    const uint32_t anchor = editor->anchor < editor->length ? editor->anchor : editor->length;
    *start = anchor < editor->cursor ? anchor : editor->cursor;
    *end = anchor < editor->cursor ? editor->cursor : anchor;
    return 1;
}

void editorSelectStart(Editor *editor) {
    if (!editor->selecting) {
        editor->anchor = editor->cursor;
        editor->selecting = 1;
    }
}

void editorSelectNone(Editor *editor) {
    editor->selecting = 0;
}

void editorSelectAll(Editor *editor) {
    editor->anchor = 0;
    editor->selecting = 1;
    editor->cursor = editor->length;
    editor->wantedColumn = -1;
    editorScrollToCursor(editor);
}

int editorDeleteSelection(Editor *editor) {
    uint32_t start = 0;
    uint32_t end = 0;
    if (!editorSelection(editor, &start, &end)) return 0;
    return replaceText(editor, start, end - start, editor->text, 0, UNDO_CLOSED);
}

int editorInsert(Editor *editor, char c) {
    uint32_t start = 0;
    uint32_t end = 0;
    if (editorSelection(editor, &start, &end)) return replaceText(editor, start, end - start, &c, 1, UNDO_TYPING);
    return replaceText(editor, editor->cursor, 0, &c, 1, UNDO_TYPING);
}

int editorBackspace(Editor *editor) {
    if (editorDeleteSelection(editor)) return 1;
    if (editor->cursor == 0) return 0;
    return replaceText(editor, editor->cursor - 1, 1, editor->text, 0, UNDO_BACKSPACE);
}

int editorDelete(Editor *editor) {
    if (editorDeleteSelection(editor)) return 1;
    if (editor->cursor >= editor->length) return 0;
    return replaceText(editor, editor->cursor, 1, editor->text, 0, UNDO_DELETE);
}

/* Reverses text[from, to). */
static void reverseBytes(char *text, uint32_t from, uint32_t to) {
    while (from + 1 < to) {
        const char c = text[from];
        text[from++] = text[--to];
        text[to] = c;
    }
}

int editorInsertFromTail(Editor *editor, uint32_t count) {
    editorDeleteSelection(editor);
    if (count == 0 || editor->length + count > editor->capacity) return 0;
    const uint32_t position = editor->cursor;
    forgetCheckpoints(editor, position);
    /* The new bytes are at [length, length + count): rotate them to the cursor. */
    reverseBytes(editor->text, position, editor->length);
    reverseBytes(editor->text, editor->length, editor->length + count);
    reverseBytes(editor->text, position, editor->length + count);
    if (editor->undoBuffer) {
        if (editor->undoState == UNDO_CLOSED && editor->undoInserted == 0 && editor->undoPosition == position) {
            editor->undoInserted = count; /* the selection it replaced */
        }
        else {
            editor->undoPosition = position;
            editor->undoRemoved = 0;
            editor->undoInserted = count;
            editor->undoState = UNDO_CLOSED;
        }
    }
    editor->length += count;
    editor->cursor = position + count;
    editor->selecting = 0;
    editor->wantedColumn = -1;
    editor->modified = 1;
    editorScrollToCursor(editor);
    return 1;
}

void editorSetUndoBuffer(Editor *editor, char *buffer, uint32_t capacity) {
    editor->undoBuffer = buffer;
    editor->undoCapacity = buffer ? capacity : 0;
    editor->undoState = UNDO_NONE;
}

int editorCanUndo(const Editor *editor) {
    return editor->undoBuffer && editor->undoState != UNDO_NONE;
}

int editorUndo(Editor *editor) {
    if (!editorCanUndo(editor)) return 0;
    const uint32_t position = editor->undoPosition;
    const uint32_t removed = editor->undoRemoved;
    const uint32_t inserted = editor->undoInserted;
    if (position + inserted > editor->length || editor->length - inserted + removed > editor->capacity) {
        editor->undoState = UNDO_NONE;
        return 0;
    }
    const uint32_t tail = position + inserted;
    forgetCheckpoints(editor, position);
    moveBytes(editor->text + position + removed, editor->text + tail, editor->length - tail);
    moveBytes(editor->text + position, editor->undoBuffer, removed);
    editor->length = editor->length - inserted + removed;
    editor->cursor = position + removed;
    editor->selecting = 0;
    editor->undoState = UNDO_NONE;
    editor->wantedColumn = -1;
    editor->modified = 1;
    if (editor->top > editor->cursor) editor->top = editorLineStartOf(editor, editor->cursor);
    editorScrollToCursor(editor);
    return 1;
}

/* Letters and digits, including the Latin-1 letters. */
static int isWordByte(uint8_t c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= 0xC0 && c != 0xD7 && c != 0xF7);
}

static uint32_t wordLeftOf(const Editor *editor, uint32_t offset) {
    while (offset > 0 && !isWordByte((uint8_t)editor->text[offset - 1])) --offset;
    while (offset > 0 && isWordByte((uint8_t)editor->text[offset - 1])) --offset;
    return offset;
}

static uint32_t wordRightOf(const Editor *editor, uint32_t offset) {
    while (offset < editor->length && isWordByte((uint8_t)editor->text[offset])) ++offset;
    while (offset < editor->length && !isWordByte((uint8_t)editor->text[offset])) ++offset;
    return offset;
}

int editorDeleteWordLeft(Editor *editor) {
    if (editorDeleteSelection(editor)) return 1;
    const uint32_t start = wordLeftOf(editor, editor->cursor);
    if (start == editor->cursor) return 0;
    return replaceText(editor, start, editor->cursor - start, editor->text, 0, UNDO_CLOSED);
}

int editorDeleteWordRight(Editor *editor) {
    if (editorDeleteSelection(editor)) return 1;
    const uint32_t end = wordRightOf(editor, editor->cursor);
    if (end == editor->cursor) return 0;
    return replaceText(editor, editor->cursor, end - editor->cursor, editor->text, 0, UNDO_CLOSED);
}

static uint8_t foldCase(uint8_t c) {
    if ((c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7)) return (uint8_t)(c + 0x20);
    return c;
}

int editorFind(Editor *editor, const char *needle, uint32_t length) {
    if (length == 0 || length > editor->length) return 0;
    uint32_t start = 0;
    uint32_t end = 0;
    const uint32_t from = editorSelection(editor, &start, &end) ? start + 1 : editor->cursor;
    const uint32_t positions = editor->length - length + 1;
    for (uint32_t i = 0; i < positions; ++i) {
        const uint32_t position = (from + i) % positions;
        uint32_t k = 0;
        while (k < length && foldCase((uint8_t)editor->text[position + k]) == foldCase((uint8_t)needle[k])) ++k;
        if (k == length) {
            editor->anchor = position;
            editor->selecting = 1;
            editor->cursor = position + length;
            editor->wantedColumn = -1;
            editorScrollToCursor(editor);
            return 1;
        }
    }
    return 0;
}

uint32_t editorCountWords(const Editor *editor) {
    uint32_t words = 0;
    int inWord = 0;
    for (uint32_t i = 0; i < editor->length; ++i) {
        const int word = isWordByte((uint8_t)editor->text[i]);
        if (word && !inWord) ++words;
        inWord = word;
    }
    return words;
}

/* ----------------------------------------------------------------- movement */

void editorLeft(Editor *editor) {
    if (editor->cursor > 0) --editor->cursor;
    editor->wantedColumn = -1;
    editorScrollToCursor(editor);
}

void editorRight(Editor *editor) {
    if (editor->cursor < editor->length) ++editor->cursor;
    editor->wantedColumn = -1;
    editorScrollToCursor(editor);
}

void editorWordLeft(Editor *editor) {
    editor->cursor = wordLeftOf(editor, editor->cursor);
    editor->wantedColumn = -1;
    editorScrollToCursor(editor);
}

void editorWordRight(Editor *editor) {
    editor->cursor = wordRightOf(editor, editor->cursor);
    editor->wantedColumn = -1;
    editorScrollToCursor(editor);
}

/* `column` is a width from the line start: the cursor goes to the character
 * boundary nearest to it. */
static void moveToColumn(Editor *editor, uint32_t lineStart, int column) {
    const uint32_t length = editorLineLength(editor, lineStart);
    uint32_t offset = 0;
    int x = 0;
    while (offset < length) {
        const int width = editorCharWidth(editor, (uint8_t)editor->text[lineStart + offset]);
        if (2 * x + width > 2 * column) break;
        x += width;
        ++offset;
    }
    editor->cursor = lineStart + offset;
}

void editorUp(Editor *editor) {
    const uint32_t start = editorLineStartOf(editor, editor->cursor);
    if (editor->wantedColumn < 0) editor->wantedColumn = editorTextWidth(editor, start, editor->cursor - start);
    if (start == 0) {
        editor->cursor = 0;
    }
    else {
        moveToColumn(editor, previousLineStart(editor, start), editor->wantedColumn);
    }
    editorScrollToCursor(editor);
}

void editorDown(Editor *editor) {
    const uint32_t start = editorLineStartOf(editor, editor->cursor);
    if (editor->wantedColumn < 0) editor->wantedColumn = editorTextWidth(editor, start, editor->cursor - start);
    const uint32_t next = editorNextLine(editor, start);
    if (next > editor->length) {
        editor->cursor = editor->length;
    }
    else {
        moveToColumn(editor, next, editor->wantedColumn);
    }
    editorScrollToCursor(editor);
}

void editorLineStart(Editor *editor) {
    editor->cursor = editorLineStartOf(editor, editor->cursor);
    editor->wantedColumn = -1;
    editorScrollToCursor(editor);
}

void editorLineEnd(Editor *editor) {
    const uint32_t start = editorLineStartOf(editor, editor->cursor);
    editor->cursor = start + editorLineLength(editor, start);
    editor->wantedColumn = -1;
    editorScrollToCursor(editor);
}

void editorTextStart(Editor *editor) {
    editor->cursor = 0;
    editor->wantedColumn = -1;
    editorScrollToCursor(editor);
}

void editorTextEnd(Editor *editor) {
    editor->cursor = editor->length;
    editor->wantedColumn = -1;
    editorScrollToCursor(editor);
}

void editorPageUp(Editor *editor) {
    for (int i = 0; i < editor->rows - 1; ++i) editorUp(editor);
}

void editorPageDown(Editor *editor) {
    for (int i = 0; i < editor->rows - 1; ++i) editorDown(editor);
}

/* ------------------------------------------------------------------- view */

void editorScrollToCursor(Editor *editor) {
    const uint32_t cursorLine = editorLineStartOf(editor, editor->cursor);
    if (editor->top > editor->length) editor->top = 0;
    editor->top = editorLineStartOf(editor, editor->top);
    if (cursorLine < editor->top) {
        editor->top = cursorLine;
        return;
    }
    /* Count the lines from top to the cursor line. */
    int row = 0;
    uint32_t line = editor->top;
    while (line < cursorLine) {
        line = editorNextLine(editor, line);
        ++row;
    }
    while (row >= editor->rows) {
        editor->top = editorNextLine(editor, editor->top);
        --row;
    }
}

void editorCursorCell(const Editor *editor, int *row, int *column) {
    const uint32_t cursorLine = editorLineStartOf(editor, editor->cursor);
    int r = 0;
    uint32_t line = editor->top;
    while (line < cursorLine && line <= editor->length) {
        line = editorNextLine(editor, line);
        ++r;
    }
    *row = r;
    *column = (int)(editor->cursor - cursorLine);
    if (*column >= editor->columns) *column = editor->columns - 1;
}

void editorDraw(Editor *editor, EditorDrawRow drawRow, void *context) {
    uint32_t line = editor->top;
    for (int row = 0; row < editor->rows; ++row) {
        if (line > editor->length) {
            drawRow(context, row, editor->text, 0);
            continue;
        }
        uint32_t next = 0;
        const uint32_t length = layoutLine(editor, line, &next);
        drawRow(context, row, editor->text + line, (int)length);
        line = next;
    }
}
