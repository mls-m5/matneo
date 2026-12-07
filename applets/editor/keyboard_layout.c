#include "keyboard_layout.h"

typedef struct KeyCharacters {
    uint8_t key;
    char us;
    char usShift;
    uint8_t swedish;
    uint8_t swedishShift;
    uint8_t swedishOption; /* AltGr on a Swedish PC keyboard */
} KeyCharacters;

/* Every key that types something, by logical key code (docs/hardware.md has
 * the matrix). Swedish characters are Latin-1. */
static const KeyCharacters keys[] = {
    {0x18, 'a', 'A', 'a', 'A', 0},       {0x4E, 'b', 'B', 'b', 'B', 0},
    {0x41, 'c', 'C', 'c', 'C', 0},       {0x16, 'd', 'D', 'd', 'D', 0},
    {0x20, 'e', 'E', 'e', 'E', 0x80},    {0x19, 'f', 'F', 'f', 'F', 0},
    {0x10, 'g', 'G', 'g', 'G', 0},       {0x11, 'h', 'H', 'h', 'H', 0},
    {0x1C, 'i', 'I', 'i', 'I', 0},       {0x1B, 'j', 'J', 'j', 'J', 0},
    {0x12, 'k', 'K', 'k', 'K', 0},       {0x13, 'l', 'L', 'l', 'L', 0},
    {0x46, 'm', 'M', 'm', 'M', 0xB5},    {0x4F, 'n', 'N', 'n', 'N', 0},
    {0x1D, 'o', 'O', 'o', 'O', 0},       {0x1E, 'p', 'P', 'p', 'P', 0},
    {0x22, 'q', 'Q', 'q', 'Q', 0},       {0x23, 'r', 'R', 'r', 'R', 0},
    {0x17, 's', 'S', 's', 'S', 0},       {0x07, 't', 'T', 't', 'T', 0},
    {0x24, 'u', 'U', 'u', 'U', 0},       {0x44, 'v', 'V', 'v', 'V', 0},
    {0x21, 'w', 'W', 'w', 'W', 0},       {0x42, 'x', 'X', 'x', 'X', 0},
    {0x09, 'y', 'Y', 'y', 'Y', 0},       {0x43, 'z', 'Z', 'z', 'Z', 0},
    {0x38, '1', '!', '1', '!', 0},       {0x37, '2', '@', '2', '"', '@'},
    {0x36, '3', '#', '3', '#', 0xA3},    {0x39, '4', '$', '4', 0xA4, '$'},
    {0x2F, '5', '%', '5', '%', 0},       {0x30, '6', '^', '6', '&', 0},
    {0x3A, '7', '&', '7', '/', '{'},     {0x31, '8', '*', '8', '(', '['},
    {0x32, '9', '(', '9', ')', ']'},     {0x33, '0', ')', '0', '=', '}'},
    {0x28, '-', '_', '+', '?', '\\'},    {0x25, '=', '+', 0xB4, '`', 0},
    {0x02, '[', '{', 0xE5, 0xC5, 0},     {0x00, ']', '}', 0xA8, '^', '~'},
    {0x14, ';', ':', 0xF6, 0xD6, 0},     {0x0B, '\'', '"', 0xE4, 0xC4, 0},
    {0x15, '\\', '|', '\'', '*', 0},     {0x1A, '\\', '|', '<', '>', '|'},
    {0x2E, '`', '~', 0xA7, 0xBD, 0},     {0x3B, ',', '<', ',', ';', 0},
    {0x3D, '.', '>', '.', ':', 0},       {0x47, '/', '?', '-', '_', 0},
    {0x4C, ' ', ' ', ' ', ' ', 0},       {0x06, '\t', '\t', '\t', '\t', 0},
    {0x40, '\r', '\r', '\r', '\r', 0},
};

static const char *const names[LAYOUT_COUNT] = {"US", "Swedish"};

const char *layoutName(KeyboardLayout layout) {
    return (unsigned)layout < LAYOUT_COUNT ? names[layout] : "?";
}

static int isLetter(uint8_t c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c >= 0xC0;
}

/* A key that types `c` without dead-key handling, or 0. */
static uint16_t directKey(KeyboardLayout layout, uint8_t c) {
    for (unsigned i = 0; i < sizeof keys / sizeof keys[0]; ++i) {
        const KeyCharacters *entry = &keys[i];
        if (layout == LAYOUT_SWEDISH) {
            if (entry->swedish == c) return entry->key;
            if (entry->swedishShift == c) return (uint16_t)(entry->key | NEO_MOD_LEFT_SHIFT);
            if (entry->swedishOption && entry->swedishOption == c) return (uint16_t)(entry->key | NEO_MOD_OPTION);
        }
        else {
            if ((uint8_t)entry->us == c) return entry->key;
            if ((uint8_t)entry->usShift == c) return (uint16_t)(entry->key | NEO_MOD_LEFT_SHIFT);
        }
    }
    return 0;
}

static int isSwedishDeadKey(uint8_t c) {
    return c == 0xB4 || c == '`' || c == 0xA8 || c == '^' || c == '~';
}

/* Latin-1 letters made with a dead key on a Swedish keyboard: the letter,
 * its dead key and its base letter. */
static const struct {
    uint8_t letter, dead, base;
} composed[] = {
    {0xE1, 0xB4, 'a'}, {0xE9, 0xB4, 'e'}, {0xED, 0xB4, 'i'}, {0xF3, 0xB4, 'o'}, {0xFA, 0xB4, 'u'}, {0xFD, 0xB4, 'y'},
    {0xC1, 0xB4, 'A'}, {0xC9, 0xB4, 'E'}, {0xCD, 0xB4, 'I'}, {0xD3, 0xB4, 'O'}, {0xDA, 0xB4, 'U'}, {0xDD, 0xB4, 'Y'},
    {0xE0, '`', 'a'},  {0xE8, '`', 'e'},  {0xEC, '`', 'i'},  {0xF2, '`', 'o'},  {0xF9, '`', 'u'},
    {0xC0, '`', 'A'},  {0xC8, '`', 'E'},  {0xCC, '`', 'I'},  {0xD2, '`', 'O'},  {0xD9, '`', 'U'},
    {0xE2, '^', 'a'},  {0xEA, '^', 'e'},  {0xEE, '^', 'i'},  {0xF4, '^', 'o'},  {0xFB, '^', 'u'},
    {0xC2, '^', 'A'},  {0xCA, '^', 'E'},  {0xCE, '^', 'I'},  {0xD4, '^', 'O'},  {0xDB, '^', 'U'},
    {0xEB, 0xA8, 'e'}, {0xEF, 0xA8, 'i'}, {0xFC, 0xA8, 'u'}, {0xFF, 0xA8, 'y'},
    {0xCB, 0xA8, 'E'}, {0xCF, 0xA8, 'I'}, {0xDC, 0xA8, 'U'},
    {0xF1, '~', 'n'},  {0xD1, '~', 'N'},  {0xE3, '~', 'a'},  {0xF5, '~', 'o'},
};

int layoutKeysFor(KeyboardLayout layout, uint8_t c, uint16_t events[4]) {
    if (c == '\r' || c == '\n') {
        events[0] = NEO_KEY_ENTER;
        return 1;
    }
    if (layout == LAYOUT_SWEDISH) {
        if (isSwedishDeadKey(c)) {
            events[0] = directKey(layout, c);
            events[1] = NEO_KEY_SPACE;
            return events[0] ? 2 : 0;
        }
        for (unsigned i = 0; i < sizeof composed / sizeof composed[0]; ++i) {
            if (composed[i].letter != c) continue;
            events[0] = directKey(layout, composed[i].dead);
            events[1] = directKey(layout, composed[i].base);
            return events[0] && events[1] ? 2 : 0;
        }
    }
    events[0] = directKey(layout, c);
    return events[0] ? 1 : 0;
}

uint32_t layoutTypeKeys(KeyboardLayout layout, const char *text, uint32_t length, uint32_t *position, uint8_t *out,
                        uint32_t capacity) {
    /* Logical codes of the modifier keys (betawise os3k_keyboard.h). */
    static const struct {
        uint16_t bit;
        uint8_t key;
    } modifierKeys[] = {{NEO_MOD_LEFT_SHIFT, 0x08}, {NEO_MOD_CTRL, 0x4D}, {NEO_MOD_OPTION, 0x26}};
    uint32_t written = 0;
    while (*position < length) {
        uint16_t events[4];
        const int n = layoutKeysFor(layout, (uint8_t)text[*position], events);
        uint16_t words[16];
        int count = 0;
        for (int i = 0; i < n; ++i) {
            uint16_t event = events[i];
            if (event & NEO_MOD_OPTION) event |= NEO_MOD_CTRL; /* AltGr = Ctrl+Alt (Windows) */
            for (unsigned m = 0; m < 3; ++m) {
                if (event & modifierKeys[m].bit) words[count++] = modifierKeys[m].key;
            }
            words[count++] = (uint8_t)event;
            words[count++] = (uint16_t)((uint8_t)event | NEO_MOD_KEY_UP);
            for (int m = 2; m >= 0; --m) {
                if (event & modifierKeys[m].bit) words[count++] = (uint16_t)(modifierKeys[m].key | NEO_MOD_KEY_UP);
            }
        }
        if (written + 2u * (uint32_t)count > capacity) break; /* does not fit: next time */
        for (int i = 0; i < count; ++i) {
            out[written++] = (uint8_t)(words[i] >> 8);
            out[written++] = (uint8_t)words[i];
        }
        ++*position;
    }
    return written;
}

uint8_t layoutCharacter(KeyboardLayout layout, uint16_t keyEvent) {
    if (keyEvent & (NEO_MOD_KEY_UP | NEO_MOD_CTRL | NEO_MOD_CMD)) return 0;
    const uint8_t key = (uint8_t)(keyEvent & 0xFF);
    int shift = (keyEvent & NEO_MOD_SHIFT) != 0;
    const int option = (keyEvent & NEO_MOD_OPTION) != 0;
    for (unsigned i = 0; i < sizeof keys / sizeof keys[0]; ++i) {
        const KeyCharacters *entry = &keys[i];
        if (entry->key != key) continue;
        const uint8_t normal = layout == LAYOUT_SWEDISH ? entry->swedish : (uint8_t)entry->us;
        /* Caps Lock shifts letters only. */
        if ((keyEvent & NEO_MOD_CAPS_LOCK) && isLetter(normal)) shift = !shift;
        if (layout == LAYOUT_SWEDISH) {
            if (option) return entry->swedishOption;
            return shift ? entry->swedishShift : entry->swedish;
        }
        if (option) return 0;
        return (uint8_t)(shift ? entry->usShift : entry->us);
    }
    return 0;
}
