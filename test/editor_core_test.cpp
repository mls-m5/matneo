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

std::string textOf(const Editor &editor) { return std::string(editor.text, editor.length); }

// A proportional font: 'i' 2 pixels, 'm' 8, space 3, everything else 5.
std::vector<uint8_t> proportionalWidths() {
    std::vector<uint8_t> widths(256, 5);
    widths['i'] = 2;
    widths['m'] = 8;
    widths[' '] = 3;
    widths[0] = 0; // counts as 1
    return widths;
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

TEST_CASE("word movement and word delete") {
    char buffer[256];
    Editor editor;
    editorInit(&editor, buffer, sizeof buffer, 40, 3);
    type(editor, "one, two  three");
    editorWordLeft(&editor);
    EXPECT_EQ(editor.cursor, 10u); // start of "three"
    editorWordLeft(&editor);
    EXPECT_EQ(editor.cursor, 5u); // "two"
    editorWordRight(&editor);
    EXPECT_EQ(editor.cursor, 10u);
    EXPECT_TRUE(editorDeleteWordLeft(&editor)); // "two  "
    EXPECT_EQ(textOf(editor), std::string("one, three"));
    editorTextStart(&editor);
    EXPECT_TRUE(editorDeleteWordRight(&editor)); // "one, "
    EXPECT_EQ(textOf(editor), std::string("three"));
    EXPECT_EQ(editorCountWords(&editor), 1u);
}

TEST_CASE("selection with shifted movement: typing replaces it, Backspace deletes it") {
    char buffer[256];
    Editor editor;
    editorInit(&editor, buffer, sizeof buffer, 40, 3);
    type(editor, "hello world");
    editorSelectStart(&editor);
    editorWordLeft(&editor);
    uint32_t start = 0, end = 0;
    EXPECT_TRUE(editorSelection(&editor, &start, &end));
    EXPECT_EQ(start, 6u);
    EXPECT_EQ(end, 11u);
    type(editor, "there");
    EXPECT_EQ(textOf(editor), std::string("hello there"));
    EXPECT_FALSE(editorSelection(&editor, &start, &end));
    editorSelectAll(&editor);
    EXPECT_TRUE(editorBackspace(&editor));
    EXPECT_EQ(editor.length, 0u);
    // Moving without Shift drops the selection.
    type(editor, "abc");
    editorSelectStart(&editor);
    editorLeft(&editor);
    editorSelectNone(&editor);
    editorLeft(&editor);
    EXPECT_FALSE(editorSelection(&editor, &start, &end));
    EXPECT_EQ(editor.cursor, 1u);
}

TEST_CASE("paste from the free tail of the buffer replaces the selection") {
    char buffer[64];
    Editor editor;
    editorInit(&editor, buffer, sizeof buffer, 40, 3);
    char undo[32];
    editorSetUndoBuffer(&editor, undo, sizeof undo);
    type(editor, "one two three");
    editor.cursor = 4;
    editorSelectStart(&editor);
    editorWordRight(&editor); // "two "
    // The caller writes the clipboard after the text, then inserts it.
    const std::string clip = "2 ";
    editorDeleteSelection(&editor);
    for (size_t i = 0; i < clip.size(); ++i) buffer[editor.length + i] = clip[i];
    EXPECT_TRUE(editorInsertFromTail(&editor, static_cast<uint32_t>(clip.size())));
    EXPECT_EQ(textOf(editor), std::string("one 2 three"));
    EXPECT_EQ(editor.cursor, 6u);
    // One undo restores the replaced word.
    EXPECT_TRUE(editorUndo(&editor));
    EXPECT_EQ(textOf(editor), std::string("one two three"));
}

TEST_CASE("undo: a typing run, a Backspace run, a Delete run, a replaced selection") {
    char buffer[256];
    Editor editor;
    editorInit(&editor, buffer, sizeof buffer, 40, 3);
    EXPECT_FALSE(editorCanUndo(&editor)); // no buffer
    char undo[16];
    editorSetUndoBuffer(&editor, undo, sizeof undo);
    type(editor, "abc def");
    EXPECT_TRUE(editorUndo(&editor));
    EXPECT_EQ(editor.length, 0u);
    EXPECT_FALSE(editorUndo(&editor)); // one level
    type(editor, "abc def");
    editorBackspace(&editor);
    editorBackspace(&editor);
    EXPECT_EQ(textOf(editor), std::string("abc d"));
    EXPECT_TRUE(editorUndo(&editor));
    EXPECT_EQ(textOf(editor), std::string("abc def"));
    EXPECT_EQ(editor.cursor, 7u);
    editorTextStart(&editor);
    editorDelete(&editor);
    editorDelete(&editor);
    EXPECT_EQ(textOf(editor), std::string("c def"));
    EXPECT_TRUE(editorUndo(&editor));
    EXPECT_EQ(textOf(editor), std::string("abc def"));
    editorSelectAll(&editor);
    type(editor, "xy");
    EXPECT_EQ(textOf(editor), std::string("xy"));
    EXPECT_TRUE(editorUndo(&editor));
    EXPECT_EQ(textOf(editor), std::string("abc def"));
    // Removing more than the undo buffer holds cannot be undone.
    type(editor, " 0123456789abcdef");
    editorSelectAll(&editor);
    editorDeleteSelection(&editor);
    EXPECT_FALSE(editorCanUndo(&editor));
}

TEST_CASE("find: case-insensitive, after the cursor, wrapping, selects the match") {
    char buffer[256];
    Editor editor;
    editorInit(&editor, buffer, sizeof buffer, 40, 3);
    type(editor, "Ett tv\xe5 ETT \xc5");
    editorTextStart(&editor);
    EXPECT_TRUE(editorFind(&editor, "ett", 3));
    uint32_t start = 0, end = 0;
    EXPECT_TRUE(editorSelection(&editor, &start, &end));
    EXPECT_EQ(start, 0u);
    EXPECT_TRUE(editorFind(&editor, "ett", 3)); // the next one
    editorSelection(&editor, &start, &end);
    EXPECT_EQ(start, 8u);
    EXPECT_TRUE(editorFind(&editor, "ett", 3)); // wraps to the first
    editorSelection(&editor, &start, &end);
    EXPECT_EQ(start, 0u);
    EXPECT_TRUE(editorFind(&editor, "\xe5", 1)); // \xe5 finds \xe5 and \xc5
    editorSelection(&editor, &start, &end);
    EXPECT_EQ(start, 6u);
    EXPECT_TRUE(editorFind(&editor, "\xe5", 1));
    editorSelection(&editor, &start, &end);
    EXPECT_EQ(start, 12u);
    EXPECT_FALSE(editorFind(&editor, "four", 4));
}

TEST_CASE("the cursor stays on screen at the end of a full line") {
    char buffer[256];
    Editor editor;
    editorInit(&editor, buffer, sizeof buffer, 10, 3);
    type(editor, "abcdefghij"); // exactly 10 columns
    int row = 0, column = 0;
    editorCursorCell(&editor, &row, &column);
    EXPECT_EQ(row, 0);
    EXPECT_EQ(column, 9);
}

TEST_CASE("line starts with checkpoints match a fresh layout after random edits") {
    static char buffer[20000];
    static char undo[256];
    Editor editor;
    editorInit(&editor, buffer, sizeof buffer, 41, 3);
    editorSetUndoBuffer(&editor, undo, sizeof undo);
    uint32_t seed = 12345;
    const auto random = [&seed](uint32_t limit) {
        seed = seed * 1103515245u + 12345u;
        return (seed >> 8) % limit;
    };
    for (int i = 0; i < 16000; ++i) editorInsert(&editor, static_cast<char>(i % 7 == 6 ? ' ' : 'a' + i % 7));
    static char copy[20000];
    for (int step = 0; step < 300; ++step) {
        editor.cursor = random(editor.length + 1);
        const uint32_t action = random(6);
        if (action == 0) editorInsert(&editor, ' ');
        else if (action == 1) editorInsert(&editor, 'x');
        else if (action == 2) editorBackspace(&editor);
        else if (action == 3) editorDelete(&editor);
        else if (action == 4 && random(10) == 0) editorInsert(&editor, EDITOR_NEWLINE);
        else if (action == 5) editorUndo(&editor);
        // A fresh editor without checkpoints is the reference.
        Editor fresh;
        for (uint32_t k = 0; k < editor.length; ++k) copy[k] = buffer[k];
        editorInit(&fresh, copy, sizeof copy, 41, 3);
        fresh.length = editor.length;
        for (int probe = 0; probe < 5; ++probe) {
            const uint32_t offset = random(editor.length + 1);
            const uint32_t expected = editorLineStartOf(&fresh, offset);
            fresh.checkpointCount = 0;
            const uint32_t actual = editorLineStartOf(&editor, offset);
            if (actual != expected) {
                EXPECT_EQ(actual, expected);
                return;
            }
        }
    }
    EXPECT_TRUE(editor.checkpointCount > 0);
}

TEST_CASE("layoutTypeKeys: whole characters only, never an empty reply loop") {
    const char text[] = "a@";
    uint8_t out[64];
    uint32_t position = 0;
    // No room: nothing written, nothing skipped.
    EXPECT_EQ(layoutTypeKeys(LAYOUT_SWEDISH, text, 2, &position, out, 0), 0u);
    EXPECT_EQ(position, 0u);
    // 'a' (press and release: 4 bytes) fits, '@' (Ctrl, Option, 2, and the
    // releases: 12 bytes) does not.
    EXPECT_EQ(layoutTypeKeys(LAYOUT_SWEDISH, text, 2, &position, out, 8), 4u);
    EXPECT_EQ(position, 1u);
    EXPECT_EQ(int{out[0]}, 0x00);
    EXPECT_EQ(int{out[1]}, 0x18); // a down
    EXPECT_EQ(int{out[3]}, 0x98); // a up
    EXPECT_EQ(layoutTypeKeys(LAYOUT_SWEDISH, text, 2, &position, out, 64), 12u);
    EXPECT_EQ(position, 2u);
    const uint8_t expected[12] = {0x00, 0x08 + 0x45, 0x00, 0x26, 0x00, 0x37, 0x00, 0xb7, 0x00, 0xa6, 0x00, 0xcd};
    // Ctrl ($4D) down, Option ($26) down, 2 ($37) down/up, Option up, Ctrl up.
    EXPECT_EQ(int{out[1]}, int{expected[1]});
    EXPECT_EQ(int{out[3]}, 0x26);
    EXPECT_EQ(int{out[5]}, 0x37);
    EXPECT_EQ(int{out[7]}, 0xb7);
    EXPECT_EQ(int{out[9]}, 0xa6);
    EXPECT_EQ(int{out[11]}, 0xcd);
    // A character the layout cannot type is skipped.
    const char swedish[] = "\xe5";
    position = 0;
    EXPECT_EQ(layoutTypeKeys(LAYOUT_US, swedish, 1, &position, out, 64), 0u);
    EXPECT_EQ(position, 1u);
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

TEST_CASE("Swedish Dvorak matches the owner's UK remap scheme key by key") {
    // remap-scheme-uk-sv-dvorak.md: on the UK Neo with the OS's Dvorak, the keys
    // that gave ' , . show å ä ö, the ISO key <, Z ., the # key ' and *.
    const auto c = [](uint16_t event) { return int{layoutCharacter(LAYOUT_SWEDISH_DVORAK, event)}; };
    EXPECT_EQ(c(0x22), 0xe5);                      // Q -> å
    EXPECT_EQ(c(0x21), 0xe4);                      // W -> ä
    EXPECT_EQ(c(0x20), 0xf6);                      // E -> ö
    EXPECT_EQ(c(0x20 | NEO_MOD_LEFT_SHIFT), 0xd6); // Ö
    EXPECT_EQ(c(0x1A), '<');                       // ISO key
    EXPECT_EQ(c(0x1A | NEO_MOD_LEFT_SHIFT), '>');
    EXPECT_EQ(c(0x43), '.');                       // Z
    EXPECT_EQ(c(0x15), '\'');                      // # key
    EXPECT_EQ(c(0x15 | NEO_MOD_LEFT_SHIFT), '*');
    EXPECT_EQ(c(0x28), '+');                       // key right of 0
    EXPECT_EQ(c(0x28 | NEO_MOD_LEFT_SHIFT), '?');
    EXPECT_EQ(c(0x02), ',');                       // key right of P
    EXPECT_EQ(c(0x02 | NEO_MOD_LEFT_SHIFT), ';');
    EXPECT_EQ(c(0x18), 'a');                       // home row a o e u i d h t n s -
    EXPECT_EQ(c(0x17), 'o');
    EXPECT_EQ(c(0x14), 's');
    EXPECT_EQ(c(0x0B), '-');
    EXPECT_EQ(c(0x38 | NEO_MOD_LEFT_SHIFT), '!'); // number row as Swedish
    EXPECT_EQ(c(0x37 | NEO_MOD_OPTION), '@');
}

TEST_CASE("Svorak: å , . on Q W E, ö on the ISO key, ä left of Q's row") {
    const auto c = [](uint16_t event) { return int{layoutCharacter(LAYOUT_SVORAK, event)}; };
    EXPECT_EQ(c(0x22), 0xe5);
    EXPECT_EQ(c(0x21), ',');
    EXPECT_EQ(c(0x20), '.');
    EXPECT_EQ(c(0x1A), 0xf6);
    EXPECT_EQ(c(0x43), 0xe4);
    EXPECT_EQ(c(0x15), '<');
    EXPECT_EQ(c(0x02), '\'');
    EXPECT_EQ(c(0x02 | NEO_MOD_LEFT_SHIFT), '*');
    EXPECT_EQ(layoutNext(LAYOUT_US), LAYOUT_SWEDISH);
    EXPECT_EQ(layoutNext(LAYOUT_SVORAK), LAYOUT_US);
}

TEST_CASE("every layout: every key types a character that Send types back the same way") {
    const uint16_t modifiers[] = {0, NEO_MOD_LEFT_SHIFT, NEO_MOD_OPTION};
    for (int layout = 0; layout < LAYOUT_COUNT; ++layout) {
        const auto l = static_cast<KeyboardLayout>(layout);
        int typed = 0;
        // Key -> character -> keys -> the same character.
        for (int key = 0; key < 0x50; ++key) {
            for (const uint16_t modifier : modifiers) {
                const uint8_t ch = layoutCharacter(l, static_cast<uint16_t>(key | modifier));
                if (!ch) continue;
                ++typed;
                uint16_t keys[4];
                const int n = layoutKeysFor(l, ch, keys);
                EXPECT_TRUE(n >= 1);
                if (n >= 1) EXPECT_EQ(int{layoutCharacter(l, keys[0])}, int{ch}); // dead keys: then Space
            }
        }
        EXPECT_TRUE(typed >= 90);
        // Character -> keys -> character, for every Latin-1 character the layout can send.
        for (int ch = 0x20; ch < 0x100; ++ch) {
            uint16_t keys[4];
            const int n = layoutKeysFor(l, static_cast<uint8_t>(ch), keys);
            if (n == 1) EXPECT_EQ(int{layoutCharacter(l, keys[0])}, ch);
            if (n == 2) EXPECT_TRUE(layoutCharacter(l, keys[0]) != 0 && layoutCharacter(l, keys[1]) != 0);
        }
        // Every Swedish-family layout sends å ä ö Å Ä Ö with one key.
        if (l != LAYOUT_US) {
            for (const int ch : {0xe5, 0xe4, 0xf6, 0xc5, 0xc4, 0xd6}) {
                uint16_t keys[4];
                EXPECT_EQ(layoutKeysFor(l, static_cast<uint8_t>(ch), keys), 1);
            }
        }
    }
}

TEST_CASE("wrapping by pixel widths") {
    char buffer[256];
    Editor editor;
    editorInit(&editor, buffer, sizeof buffer, 40, 4);
    const auto widths = proportionalWidths();
    editorSetWidths(&editor, widths.data(), 30);
    // "iiiii iiiii" = 10 + 3 + 10 = 23 pixels; "mmm" = 24 does not fit after it.
    type(editor, "iiiii iiiii mmm mmmmm");
    auto view = draw(editor);
    EXPECT_EQ(view.rows[0], "iiiii iiiii");
    EXPECT_EQ(view.rows[1], "mmm");
    // A word wider than the line is cut where the next character does not fit
    // (3 x 8 = 24, 4 x 8 = 32 > 30).
    EXPECT_EQ(view.rows[2], "mmm");
    EXPECT_EQ(view.rows[3], "mm");
    EXPECT_EQ(editorTextWidth(&editor, 0, 5), 10);
    EXPECT_EQ(editorCharWidth(&editor, 0), 1);
}

TEST_CASE("a line that fills the width exactly breaks at the following space") {
    char buffer[256];
    Editor editor;
    editorInit(&editor, buffer, sizeof buffer, 40, 4);
    const auto widths = proportionalWidths();
    editorSetWidths(&editor, widths.data(), 24);
    type(editor, "mmm mmm");
    auto view = draw(editor);
    EXPECT_EQ(view.rows[0], "mmm");
    EXPECT_EQ(view.rows[1], "mmm");
}

TEST_CASE("up and down keep the pixel position") {
    char buffer[256];
    Editor editor;
    editorInit(&editor, buffer, sizeof buffer, 40, 4);
    const auto widths = proportionalWidths();
    editorSetWidths(&editor, widths.data(), 200);
    // Cursor after "mm" (x = 16); the line above is all i (2 wide): x 16 is after 8 of them.
    type(editor, "iiiiiiiiiiii\nmmmm");
    editorLeft(&editor);
    editorLeft(&editor);
    editorUp(&editor);
    int row = 0, column = 0;
    editorCursorCell(&editor, &row, &column);
    EXPECT_EQ(row, 0);
    EXPECT_EQ(column, 8);
    // Back down: the same x, after two m.
    editorDown(&editor);
    editorCursorCell(&editor, &row, &column);
    EXPECT_EQ(row, 1);
    EXPECT_EQ(column, 2);
    // From x = 2 (one i) down to the m line: the nearest boundary is 0 (8 wide m).
    editorTextStart(&editor);
    editorRight(&editor);
    editorDown(&editor);
    editorCursorCell(&editor, &row, &column);
    EXPECT_EQ(row, 1);
    EXPECT_EQ(column, 0);
}

TEST_CASE("switching widths back to characters") {
    char buffer[256];
    Editor editor;
    editorInit(&editor, buffer, sizeof buffer, 10, 3);
    const auto widths = proportionalWidths();
    type(editor, "hello world again");
    editorSetWidths(&editor, widths.data(), 60);
    EXPECT_EQ(draw(editor).rows[0], "hello world");
    editorSetWidths(&editor, nullptr, 10);
    EXPECT_EQ(draw(editor).rows[0], "hello");
}

TEST_SUIT_END
