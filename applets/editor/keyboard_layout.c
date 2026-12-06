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
