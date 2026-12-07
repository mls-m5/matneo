/* Keyboard layouts for our own applets (roadmap A4): a Neo key event (the
 * logical key code in the low byte plus modifier bits, as delivered by the
 * firmware in MSG_KEY and GetKey) to a character in the Neo's character set,
 * which is Latin-1 for the letters we need (å = 0xE5, ä = 0xE4, ö = 0xF6).
 *
 * The layouts follow the key *positions*: "Swedish" puts å, ä and ö where a
 * Swedish keyboard has them, whatever is printed on the Neo's keys. */
#ifndef MATNEO_KEYBOARD_LAYOUT_H
#define MATNEO_KEYBOARD_LAYOUT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Logical key codes (the firmware's matrix table; names as in betawise). */
enum NeoKey {
    NEO_KEY_FILE_1 = 0x2D,
    NEO_KEY_FILE_2 = 0x2C,
    NEO_KEY_FILE_3 = 0x04,
    NEO_KEY_FILE_4 = 0x0F,
    NEO_KEY_FILE_5 = 0x0E,
    NEO_KEY_FILE_6 = 0x0A,
    NEO_KEY_FILE_7 = 0x01,
    NEO_KEY_FILE_8 = 0x27,
    NEO_KEY_PRINT = 0x2B,
    NEO_KEY_SPELL_CHECK = 0x35,
    NEO_KEY_FIND = 0x3F,
    NEO_KEY_CLEAR_FILE = 0x34,
    NEO_KEY_HOME = 0x1F,
    NEO_KEY_END = 0x3E,
    NEO_KEY_APPLETS = 0x29,
    NEO_KEY_SEND = 0x2A,
    NEO_KEY_BACKSPACE = 0x03,
    NEO_KEY_TAB = 0x06,
    NEO_KEY_ENTER = 0x40,
    NEO_KEY_ESC = 0x48,
    NEO_KEY_DELETE = 0x50,
    NEO_KEY_UP = 0x4B,
    NEO_KEY_DOWN = 0x0D,
    NEO_KEY_LEFT = 0x49,
    NEO_KEY_RIGHT = 0x4A,
    NEO_KEY_SPACE = 0x4C,
    NEO_KEY_NONE = 0xFF,
};

enum NeoKeyModifier {
    NEO_MOD_CTRL = 0x8000,
    NEO_MOD_CMD = 0x4000,
    NEO_MOD_OPTION = 0x1000,
    NEO_MOD_RIGHT_SHIFT = 0x0800,
    NEO_MOD_LEFT_SHIFT = 0x0400,
    NEO_MOD_CAPS_LOCK = 0x0200,
    NEO_MOD_KEY_UP = 0x0080,
    NEO_MOD_SHIFT = NEO_MOD_LEFT_SHIFT | NEO_MOD_RIGHT_SHIFT,
};

typedef enum KeyboardLayout {
    LAYOUT_US = 0,
    LAYOUT_SWEDISH = 1,
    LAYOUT_SWEDISH_DVORAK = 2, /* X11 se(dvorak): å ä ö on Q W E */
    LAYOUT_SVORAK = 3,         /* X11 se(svdvorak), "Svorak": å , . on Q W E */
    LAYOUT_COUNT
} KeyboardLayout;

/* The next layout in the order above (Cmd-L / Cmd-K cycle through them). */
KeyboardLayout layoutNext(KeyboardLayout layout);

const char *layoutName(KeyboardLayout layout);

/* Character for a key event, or 0 if the key does not type anything (arrows,
 * function keys, key releases, Ctrl/Cmd combinations). Option is AltGr on
 * the Swedish layout. Dead keys are not used: ´ ` ¨ ^ ~ type themselves. */
uint8_t layoutCharacter(KeyboardLayout layout, uint16_t keyEvent);

/* The reverse: the key events (logical key | modifier bits) that type `c` on
 * a computer set to `layout` (for Send over USB, docs/editor.md). Writes up
 * to 4 events to `events` and returns how many, 0 if the layout cannot type
 * it. Dead keys (Swedish ´ ` ¨ ^ ~) are followed by Space so they type
 * themselves; accented letters the layout has no key for are composed from a
 * dead key and the letter (é = ´ e). AltGr characters use NEO_MOD_OPTION. */
int layoutKeysFor(KeyboardLayout layout, uint8_t c, uint16_t events[4]);

/* The key events that type text[*position ...] on a computer set to
 * `layout`, for USB keyboard mode (docs/editor.md, Send): for each key the
 * modifier keys are pressed, the key pressed and released, the modifiers
 * released (the OS ignores modifier bits in queued events); AltGr characters
 * are sent with Ctrl+Option. Whole characters only, as big-endian 16-bit
 * words (byte writes: any alignment), at most `capacity` bytes. *position
 * moves past what was written and past characters the layout cannot type.
 * Returns the bytes written: 0 when the next character does not fit. */
uint32_t layoutTypeKeys(KeyboardLayout layout, const char *text, uint32_t length, uint32_t *position, uint8_t *out,
                        uint32_t capacity);

#ifdef __cplusplus
}
#endif

#endif
