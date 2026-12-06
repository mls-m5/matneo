/* Text editor core for our own Neo applet (roadmap A3). Plain C without any
 * library, so the same code runs in the applet (m68k, no libc) and in the
 * host unit tests (test/editor_core_test.cpp).
 *
 * The text is a byte string in the Neo's character set (Latin-1 for the
 * letters we use, '\r' = new line). The view is a grid of `columns` x `rows`
 * character cells; lines are wrapped at word boundaries. */
#ifndef MATNEO_EDITOR_CORE_H
#define MATNEO_EDITOR_CORE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EDITOR_NEWLINE '\r'

typedef struct Editor {
    char *text;
    uint32_t capacity;
    uint32_t length;
    uint32_t cursor;   /* byte offset, 0..length */
    uint32_t top;      /* offset of the first visible line */
    int columns;
    int rows;
    int wantedColumn;  /* column kept when moving up and down, -1 = none */
    int modified;
} Editor;

void editorInit(Editor *editor, char *buffer, uint32_t capacity, int columns, int rows);
/* Set the whole text (e.g. after loading a file). */
void editorSetText(Editor *editor, const char *text, uint32_t length);

/* Editing at the cursor. Return 0 when the buffer is full or nothing happens. */
int editorInsert(Editor *editor, char c);
int editorBackspace(Editor *editor);
int editorDelete(Editor *editor);

void editorLeft(Editor *editor);
void editorRight(Editor *editor);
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

/* Screen position of the cursor relative to the view (row, column). */
void editorCursorCell(const Editor *editor, int *row, int *column);

/* Calls `drawRow` for each view row with the visible text of that row
 * (length 0 for empty rows below the text). */
typedef void (*EditorDrawRow)(void *context, int row, const char *text, int length);
void editorDraw(Editor *editor, EditorDrawRow drawRow, void *context);

#ifdef __cplusplus
}
#endif

#endif
