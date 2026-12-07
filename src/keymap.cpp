#include "keymap.h"

namespace matneo {

namespace {

struct Entry {
    int usage;
    int row;
    int column;
    std::string_view name;
};

// The UK Neo matrix (docs/hardware.md), keyed by the HID usage the UK firmware
// sends for that key in keyboard mode. The Neo's own keys: F1-F8 are File 1-8,
// F9 Print, F10 Spell Check, F11 Find, F12 Clear File (logical key codes from
// the firmware's table); Applets and Send have no HID usage.
constexpr Entry entries[] = {
    {0x30, 0, 0, "]"},          {0x3f, 0, 1, "F6"},       {0x0e, 0, 2, "K"},        {0x0c, 0, 3, "I"},
    {0x2e, 0, 4, "="},          {0x25, 0, 5, "8"},        {0x36, 0, 6, ","},        {0xe2, 1, 4, "Option"},
    {0x4c, 1, 6, "Delete"},                  {0x40, 2, 0, "F7"},       {0x0f, 2, 2, "L"},
    {0x12, 2, 3, "O"},          {0x41, 2, 4, "F8"},       {0x26, 2, 5, "9"},        {0x37, 2, 6, "."},
    {0x2f, 3, 0, "["},          {0x34, 3, 1, "'"},        {0x33, 3, 2, ";"},        {0x13, 3, 3, "P"},
    {0x2d, 3, 4, "-"},          {0x27, 3, 5, "0"},        {0x38, 3, 7, "/"},        {0xe3, 4, 1, "Command"},
    {0x4a, 4, 3, "Home"},       {0x45, 4, 5, "F12"},      {0x29, 4, 7, "Esc"},      {0x51, 5, 1, "Down"},
    {0x4d, 5, 6, "End"},        {0x50, 5, 7, "Left"},     {keymap::usageApplets, 6, 4, "Applets"},
    {0x4f, 6, 7, "Right"},      {keymap::usageSend, 7, 4, "Send"},             {0x44, 7, 6, "F11"},
    {0x52, 7, 7, "Up"},         {0x2a, 9, 0, "Backspace"}, {0x3e, 9, 1, "F5"},      {0x28, 9, 2, "Enter"},
    {0x42, 9, 4, "F9"},         {0x43, 9, 5, "F10"},      {0x31, 9, 6, "\\"},       {0x2c, 9, 7, "Space"},
    {0x3c, 10, 0, "F3"},        {0x3d, 10, 1, "F4"},      {0x07, 10, 2, "D"},       {0x08, 10, 3, "E"},
    {0x3b, 10, 4, "F2"},        {0x20, 10, 5, "3"},       {0x06, 10, 6, "C"},       {0x39, 11, 0, "Caps Lock"},
    {0x16, 11, 2, "S"},         {0x1a, 11, 3, "W"},       {0x3a, 11, 4, "F1"},      {0x1f, 11, 5, "2"},
    {0x1b, 11, 6, "X"},         {0x2b, 12, 0, "Tab"},     {0x04, 12, 2, "A"},       {0x14, 12, 3, "Q"},
    {0x35, 12, 4, "`"},         {0x1e, 12, 5, "1"},       {0x1d, 12, 6, "Z"},       {0xe0, 12, 7, "Ctrl"},
    {0x17, 13, 0, "T"},         {0x0a, 13, 1, "G"},       {0x09, 13, 2, "F"},       {0x15, 13, 3, "R"},
    {0x22, 13, 4, "5"},         {0x21, 13, 5, "4"},       {0x19, 13, 6, "V"},       {0x05, 13, 7, "B"},
    {0xe1, 14, 0, "Left Shift"}, {0x64, 14, 2, "UK \\"},  {0xe5, 14, 6, "Right Shift"},
    {0x1c, 15, 0, "Y"},         {0x0b, 15, 1, "H"},       {0x0d, 15, 2, "J"},       {0x18, 15, 3, "U"},
    {0x23, 15, 4, "6"},         {0x24, 15, 5, "7"},       {0x10, 15, 6, "M"},       {0x11, 15, 7, "N"},
};

// The labels printed on the Neo's own keys (user manual p. 2: "the eight file
// keys, print, spell check, find, clear file, home, end, applets and send"),
// checked in matneo with OS 3.14: F1-F8 switch AlphaWord files, F9 starts
// printing, F10 spell checks, F11 opens Find, F12 asks to clear the file.
// Extra names for positionForName; keyName keeps the HID names.
constexpr Entry labels[] = {
    {0x3a, 11, 4, "File 1"}, {0x3b, 10, 4, "File 2"}, {0x3c, 10, 0, "File 3"},     {0x3d, 10, 1, "File 4"},
    {0x3e, 9, 1, "File 5"},  {0x3f, 0, 1, "File 6"},  {0x40, 2, 0, "File 7"},      {0x41, 2, 4, "File 8"},
    {0x42, 9, 4, "Print"},   {0x43, 9, 5, "Spell Check"}, {0x44, 7, 6, "Find"},    {0x45, 4, 5, "Clear File"},
};

// PC keys without their own Neo key, sent as the nearest Neo key.
constexpr Entry aliases[] = {
    {0xe4, 12, 7, "Ctrl"},   // right Ctrl
    {0xe6, 1, 4, "Option"},  // right Alt
    {0xe7, 4, 1, "Command"}, // right GUI
    {0x58, 6, 4, "Applets"},  // keypad Enter
    {0x65, 6, 4, "Applets"},  // Menu
};

} // namespace

std::optional<KeyPosition> keymap::positionForUsage(int usage) {
    for (const auto &entry : entries) {
        if (entry.usage == usage) return KeyPosition{entry.row, entry.column};
    }
    for (const auto &entry : aliases) {
        if (entry.usage == usage) return KeyPosition{entry.row, entry.column};
    }
    return std::nullopt;
}

std::string_view keymap::keyName(KeyPosition position) {
    for (const auto &entry : entries) {
        if (entry.row == position.row && entry.column == position.column) return entry.name;
    }
    return {};
}

std::optional<KeyPosition> keymap::positionForName(std::string_view name) {
    const auto lower = [](char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; };
    for (const auto &entry : entries) {
        if (entry.name.size() != name.size()) continue;
        bool same = true;
        for (size_t i = 0; i < name.size() && same; ++i) same = lower(entry.name[i]) == lower(name[i]);
        if (same) return KeyPosition{entry.row, entry.column};
    }
    for (const auto &entry : labels) {
        if (entry.name.size() != name.size()) continue;
        bool same = true;
        for (size_t i = 0; i < name.size() && same; ++i) same = lower(entry.name[i]) == lower(name[i]);
        if (same) return KeyPosition{entry.row, entry.column};
    }
    return std::nullopt;
}

} // namespace matneo
