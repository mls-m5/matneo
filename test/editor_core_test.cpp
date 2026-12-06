#include "editor_core.h"
#include "keyboard_layout.h"
#include "mls-unit-test/unittest.h"

#include <string>
#include <vector>

namespace {

struct View {
    std::vector<std::string> rows;
};

void drawRow(void *context, int row, const char *text, int length) {
    auto &view = *static_cast<View *>(context);
    if (static_cast<int>(view.rows.size()) <= row) view.rows.resize(static_cast<size_t>(row) + 1);
    view.rows[static_cast<size_t>(row)].assign(text, static_cast<size_t>(length));
}

View draw(Editor &editor) {
    View view;
    editorDraw(&editor, drawRow, &view);
    return view;
}

void type(Editor &editor, const std::string &text) {
    for (char c : text) editorInsert(&editor, c == '\n' ? EDITOR_NEWLINE : c);
}

} // namespace

TEST_SUIT_BEGIN(EditorCore)

TEST_CASE("typing and wrapping at word boundaries") {
    char buffer[256];
    Editor editor;
    editorInit(&editor, buffer, sizeof buffer, 10, 3);
    type(editor, "hello world again");
    const auto view = draw(editor);
    EXPECT_EQ(view.rows[0], "hello");
    EXPECT_EQ(view.rows[1], "world");
    EXPECT_EQ(view.rows[2], "again");
    int row = 0, column = 0;
    editorCursorCell(&editor, &row, &column);
    EXPECT_EQ(row, 2);
    EXPECT_EQ(column, 5);
}

TEST_CASE("new lines, up and down keep the column") {
    char buffer[256];
    Editor editor;
    editorInit(&editor, buffer, sizeof buffer, 20, 4);
    type(editor, "first line\nab\nthird line");
    editorUp(&editor);
    int row = 0, column = 0;
    editorCursorCell(&editor, &row, &column);
    EXPECT_EQ(row, 1);
    EXPECT_EQ(column, 2);
    editorUp(&editor);
    editorCursorCell(&editor, &row, &column);
    EXPECT_EQ(row, 0);
    EXPECT_EQ(column, 10);
    editorDown(&editor);
    editorDown(&editor);
    editorCursorCell(&editor, &row, &column);
    EXPECT_EQ(row, 2);
    EXPECT_EQ(column, 10);
}

TEST_CASE("backspace, delete and buffer limits") {
    char buffer[4];
    Editor editor;
    editorInit(&editor, buffer, sizeof buffer, 10, 2);
    type(editor, "abcdef");
    EXPECT_EQ(editor.length, 4u);
    editorBackspace(&editor);
    editorTextStart(&editor);
    editorDelete(&editor);
    EXPECT_EQ(std::string(buffer, editor.length), "bc");
    EXPECT_EQ(editorBackspace(&editor), 0);
}

TEST_CASE("scrolling keeps the cursor in view") {
    char buffer[256];
    Editor editor;
    editorInit(&editor, buffer, sizeof buffer, 10, 2);
    type(editor, "1\n2\n3\n4");
    auto view = draw(editor);
    EXPECT_EQ(view.rows[0], "3");
    EXPECT_EQ(view.rows[1], "4");
    editorTextStart(&editor);
    view = draw(editor);
    EXPECT_EQ(view.rows[0], "1");
}

TEST_CASE("long words are cut at the line width") {
    char buffer[256];
    Editor editor;
    editorInit(&editor, buffer, sizeof buffer, 4, 3);
    type(editor, "abcdefghij");
    const auto view = draw(editor);
    EXPECT_EQ(view.rows[0], "abcd");
    EXPECT_EQ(view.rows[1], "efgh");
    EXPECT_EQ(view.rows[2], "ij");
}

TEST_CASE("Swedish layout puts å ä ö on the keys right of P and L") {
    EXPECT_EQ(layoutCharacter(LAYOUT_SWEDISH, 0x02), 0xe5);                 // [ -> å
    EXPECT_EQ(layoutCharacter(LAYOUT_SWEDISH, 0x02 | NEO_MOD_LEFT_SHIFT), 0xc5);
    EXPECT_EQ(layoutCharacter(LAYOUT_SWEDISH, 0x14), 0xf6);                 // ; -> ö
    EXPECT_EQ(layoutCharacter(LAYOUT_SWEDISH, 0x0b | NEO_MOD_CAPS_LOCK), 0xc4); // ' -> Ä
    EXPECT_EQ(layoutCharacter(LAYOUT_SWEDISH, 0x37 | NEO_MOD_OPTION), '@');
    EXPECT_EQ(layoutCharacter(LAYOUT_US, 0x37 | NEO_MOD_RIGHT_SHIFT), '@');
    EXPECT_EQ(layoutCharacter(LAYOUT_US, 0x18), 'a');
    EXPECT_EQ(layoutCharacter(LAYOUT_US, 0x18 | NEO_MOD_KEY_UP), 0);
    EXPECT_EQ(layoutCharacter(LAYOUT_US, 0x4b), 0); // Up arrow
}

TEST_CASE("layoutKeysFor: characters to key events for the computer's layout") {
    uint16_t keys[4];
    // Swedish: å ä ö on their own keys, AltGr as Option, Shift for =.
    EXPECT_EQ(layoutKeysFor(LAYOUT_SWEDISH, 0xF6, keys), 1); // ö
    EXPECT_EQ(int{keys[0]}, int{0x14});
    EXPECT_EQ(layoutKeysFor(LAYOUT_SWEDISH, 0xE5, keys), 1); // å
    EXPECT_EQ(int{keys[0]}, int{0x02});
    EXPECT_EQ(layoutKeysFor(LAYOUT_SWEDISH, '@', keys), 1);
    EXPECT_EQ(int{keys[0]}, int{0x37 | NEO_MOD_OPTION});
    EXPECT_EQ(layoutKeysFor(LAYOUT_SWEDISH, '=', keys), 1);
    EXPECT_EQ(int{keys[0]}, int{0x33 | NEO_MOD_LEFT_SHIFT});
    EXPECT_EQ(layoutKeysFor(LAYOUT_SWEDISH, '+', keys), 1);
    EXPECT_EQ(int{keys[0]}, int{0x28});
    // Dead keys type themselves with Space; é is ´ then e.
    EXPECT_EQ(layoutKeysFor(LAYOUT_SWEDISH, '^', keys), 2);
    EXPECT_EQ(int{keys[0]}, int{0x00 | NEO_MOD_LEFT_SHIFT});
    EXPECT_EQ(int{keys[1]}, int{NEO_KEY_SPACE});
    EXPECT_EQ(layoutKeysFor(LAYOUT_SWEDISH, 0xE9, keys), 2); // é
    EXPECT_EQ(int{keys[0]}, int{0x25});
    EXPECT_EQ(int{keys[1]}, int{0x20});
    EXPECT_EQ(layoutKeysFor(LAYOUT_SWEDISH, '\r', keys), 1);
    EXPECT_EQ(int{keys[0]}, int{NEO_KEY_ENTER});
    // US: no ö; @ is Shift 2; round trip through layoutCharacter.
    EXPECT_EQ(layoutKeysFor(LAYOUT_US, 0xF6, keys), 0);
    EXPECT_EQ(layoutKeysFor(LAYOUT_US, '@', keys), 1);
    EXPECT_EQ(int{keys[0]}, int{0x37 | NEO_MOD_LEFT_SHIFT});
    for (int c = 0x20; c < 0x7f; ++c) {
        if (layoutKeysFor(LAYOUT_US, static_cast<uint8_t>(c), keys) == 1) {
            EXPECT_EQ(layoutCharacter(LAYOUT_US, keys[0]), c);
        }
    }
}

TEST_SUIT_END
