/* Text editor core for our own Neo applet (roadmap A3). Plain C without any
 * library, so the same code runs in the applet (m68k, no libc) and in the
 * host unit tests (test/editor_core_test.cpp).
 *
 * The text is a byte string in the Neo's character set (Latin-1 for the
 * letters we use, '\r' = new line). The view is `rows` lines of `columns`
 * width units; lines are wrapped at word boundaries. Without a width table
 * every character is 1 unit (a grid of character cells); with one
 * (editorSetWidths) the units are pixels of a proportional font. */
#ifndef MATNEO_EDITOR_CORE_H
#define MATNEO_EDITOR_CORE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EDITOR_NEWLINE '\r'
#define EDITOR_CHECKPOINTS 32

typedef struct Editor {
    char *text;
    uint32_t capacity;
    uint32_t length;
    uint32_t cursor;   /* byte offset, 0..length */
    uint32_t top;      /* offset of the first visible line */
    int columns;       /* the line width, in characters or (with widths) pixels */
    int rows;
    const uint8_t *widths; /* 256 character widths, or 0: every character is 1 wide */
    int wantedColumn;  /* x (width from the line start) kept when moving up and down, -1 = none */
    int modified;
    /* Selection: from `anchor` to the cursor while `selecting` is set. */
    uint32_t anchor;
    int selecting;
    /* One level of undo (editorSetUndoBuffer): the last edit replaced
     * `undoRemoved` bytes (kept in undoBuffer) at undoPosition with
     * `undoInserted` new ones. Typing, Backspace and Delete runs extend it. */
    char *undoBuffer;
    uint32_t undoCapacity;
    uint32_t undoPosition;
    uint32_t undoRemoved;
    uint32_t undoInserted;
    int undoState;
    /* Known line starts (ascending, at least 512 bytes apart), so finding the
     * line of an offset does not lay out a long paragraph from its start every
     * time. An edit at p drops those at or after p - columns. */
    uint32_t checkpoints[EDITOR_CHECKPOINTS];
    int checkpointCount;
} Editor;

void editorInit(Editor *editor, char *buffer, uint32_t capacity, int columns, int rows);
/* Wrap by pixel widths: `widths` holds the width of each character code (a
 * font's width table; 0 counts as 1), `lineWidth` the line in pixels. With
 * widths 0, `lineWidth` is the number of characters per line again. */
void editorSetWidths(Editor *editor, const uint8_t *widths, int lineWidth);
int editorCharWidth(const Editor *editor, uint8_t c);
/* The width of text[from, from + count). */
int editorTextWidth(const Editor *editor, uint32_t from, uint32_t count);
/* Set the whole text (e.g. after loading a file). */
void editorSetText(Editor *editor, const char *text, uint32_t length);

/* Editing at the cursor; with a selection, these replace or delete it.
 * Return 0 when the buffer is full or nothing happens. */
int editorInsert(Editor *editor, char c);
int editorBackspace(Editor *editor);
int editorDelete(Editor *editor);
int editorDeleteWordLeft(Editor *editor);
int editorDeleteWordRight(Editor *editor);

/* Selection. Before a movement: editorSelectStart to extend the selection
 * (Shift), editorSelectNone to drop it. */
void editorSelectStart(Editor *editor);
void editorSelectNone(Editor *editor);
void editorSelectAll(Editor *editor);
/* The selected range [start, end); 0 when nothing is selected. */
int editorSelection(const Editor *editor, uint32_t *start, uint32_t *end);
int editorDeleteSelection(Editor *editor);
/* Pasting without a second buffer: the caller puts `count` bytes in the free
 * space after the text (text + length, up to capacity - length) and this
 * moves them to the cursor (replacing the selection). */
int editorInsertFromTail(Editor *editor, uint32_t count);

/* Undo. Without a buffer (or for an edit that removed more than it holds)
 * there is nothing to undo. */
void editorSetUndoBuffer(Editor *editor, char *buffer, uint32_t capacity);
int editorCanUndo(const Editor *editor);
int editorUndo(Editor *editor);

/* Finds `needle` (ASCII case-insensitive) after the cursor or selection,
 * wrapping around, and selects it. Returns 0 if it is not in the text. */
int editorFind(Editor *editor, const char *needle, uint32_t length);
uint32_t editorCountWords(const Editor *editor);

void editorLeft(Editor *editor);
void editorRight(Editor *editor);
void editorWordLeft(Editor *editor);  /* to the start of this or the previous word */
void editorWordRight(Editor *editor); /* to the start of the next word */
void editorUp(Editor *editor);
void editorDown(Editor *editor);
void editorLineStart(Editor *editor);
void editorLineEnd(Editor *editor);
void editorTextStart(Editor *editor);
void editorTextEnd(Editor *editor);
void editorPageUp(Editor *editor);
void editorPageDown(Editor *editor);

/* Visual line containing `offset`: start offset and length (without the
 * newline or the trailing space it wraps at). */
uint32_t editorLineStartOf(const Editor *editor, uint32_t offset);
uint32_t editorLineLength(const Editor *editor, uint32_t lineStart);
/* Start of the next visual line, or editor->length + 1 after the last line. */
uint32_t editorNextLine(const Editor *editor, uint32_t lineStart);

/* Make the cursor visible by moving `top`. */
void editorScrollToCursor(Editor *editor);

/* Screen position of the cursor relative to the view (row, column in
 * characters from the line start). At the end of a full line the column is
 * capped at columns - 1, so the cursor stays on the screen (the next
 * character starts a new line). With widths, the x position is
 * editorTextWidth(editor, line start, column). */
void editorCursorCell(const Editor *editor, int *row, int *column);

/* Calls `drawRow` for each view row with the visible text of that row
 * (length 0 for empty rows below the text). */
typedef void (*EditorDrawRow)(void *context, int row, const char *text, int length);
void editorDraw(Editor *editor, EditorDrawRow drawRow, void *context);

#ifdef __cplusplus
}
#endif

#endif
