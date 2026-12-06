#pragma once

// Maps a PC key to a position in the Neo's 16 x 8 key matrix. Keys are given
// as USB HID usage codes (the same numbers as SDL scancodes), which name the
// physical key position, not the character. So the mapping is independent of
// the PC's keyboard layout: the Neo firmware's own tables turn the matrix
// position into a character. See docs/hardware.md (Keyboard).

#include <optional>
#include <string_view>

namespace matneo {

struct KeyPosition {
    int row = 0;
    int column = 0;
};

namespace keymap {

// HID usages for keys without a PC counterpart.
constexpr int usageApplets = 0x48; // Pause: row 6 column 4 (also keypad Enter, Menu)
constexpr int usageSend = 0x49;    // Insert: row 7 column 4
// The on/off key is not in the matrix (it switches the power circuit):
// F13, handled by EmulatorSession::setKey.
constexpr int usagePower = 0x68;

std::optional<KeyPosition> positionForUsage(int usage);

// Name of the Neo key at a matrix position ("A", "Enter", "F1"...), or empty.
std::string_view keyName(KeyPosition position);
// Matrix position for a key name as returned by keyName (case-insensitive).
std::optional<KeyPosition> positionForName(std::string_view name);

} // namespace keymap

} // namespace matneo
