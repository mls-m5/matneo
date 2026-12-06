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
    editor->rows = rows < 1 ? 1 : rows;
    editor->wantedColumn = -1;
    editor->modified = 0;
}

void editorSetText(Editor *editor, const char *text, uint32_t length) {
    if (length > editor->capacity) length = editor->capacity;
    moveBytes(editor->text, text, length);
    editor->length = length;
    editor->cursor = 0;
    editor->top = 0;
    editor->wantedColumn = -1;
    editor->modified = 0;
}

/* ------------------------------------------------------------- line layout */

/* Length of the wrapped line starting at `start`. *next receives where the
 * next line starts (skipping the newline or the space the line breaks at). */
static uint32_t layoutLine(const Editor *editor, uint32_t start, uint32_t *next) {
    const uint32_t columns = (uint32_t)editor->columns;
    uint32_t i = start;
    uint32_t lastSpace = 0;
    int haveSpace = 0;
    while (i < editor->length) {
        const char c = editor->text[i];
        if (c == EDITOR_NEWLINE) {
            *next = i + 1;
            return i - start;
        }
        if (i - start == columns) {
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

uint32_t editorLineStartOf(const Editor *editor, uint32_t offset) {
    uint32_t start = paragraphStart(editor, offset);
    for (;;) {
        const uint32_t next = editorNextLine(editor, start);
        if (next > offset) return start;
        start = next;
    }
}

static uint32_t previousLineStart(const Editor *editor, uint32_t lineStart) {
    if (lineStart == 0) return 0;
    return editorLineStartOf(editor, lineStart - 1);
}

/* ------------------------------------------------------------------ editing */

int editorInsert(Editor *editor, char c) {
    if (editor->length >= editor->capacity) return 0;
    moveBytes(editor->text + editor->cursor + 1, editor->text + editor->cursor, editor->length - editor->cursor);
    editor->text[editor->cursor] = c;
    ++editor->length;
    ++editor->cursor;
    editor->wantedColumn = -1;
    editor->modified = 1;
    editorScrollToCursor(editor);
    return 1;
}

int editorBackspace(Editor *editor) {
    if (editor->cursor == 0) return 0;
    --editor->cursor;
    return editorDelete(editor);
}

int editorDelete(Editor *editor) {
    if (editor->cursor >= editor->length) return 0;
    moveBytes(editor->text + editor->cursor, editor->text + editor->cursor + 1, editor->length - editor->cursor - 1);
    --editor->length;
    editor->wantedColumn = -1;
    editor->modified = 1;
    if (editor->top > editor->cursor) editor->top = editorLineStartOf(editor, editor->cursor);
    editorScrollToCursor(editor);
    return 1;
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

static void moveToColumn(Editor *editor, uint32_t lineStart, int column) {
    const uint32_t length = editorLineLength(editor, lineStart);
    const uint32_t wanted = (uint32_t)column;
    editor->cursor = lineStart + (wanted < length ? wanted : length);
}

void editorUp(Editor *editor) {
    const uint32_t start = editorLineStartOf(editor, editor->cursor);
    if (editor->wantedColumn < 0) editor->wantedColumn = (int)(editor->cursor - start);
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
    if (editor->wantedColumn < 0) editor->wantedColumn = (int)(editor->cursor - start);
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
