#include "lcd.h"

#include <algorithm>

namespace matneo {

St7565::St7565() {
    reset();
}

void St7565::reset() {
    _displayOn = false;
    _reverse = false;
    _adcReverse = false;
    _powerControl = 0;
    _bias7 = false; // 1/9 bias for 1/65 duty
    _allPointsOn = false;
    _staticIndicator = false;
    _staticMode = 0;
    _boosterRatio = 0;
    commandReset();
}

void St7565::commandReset() {
    _readModifyWrite = false;
    _startLine = 0;
    _column = 0;
    _savedColumn = 0;
    _page = 0;
    _comReverse = false;
    _resistorRatio = 0;
    _volume = 32;
    _pending = Pending::None;
}

void St7565::writeCommand(uint8_t value) {
    // Second byte of a two-byte command.
    switch (_pending) {
    case Pending::Volume:
        _volume = value & 0x3f;
        _pending = Pending::None;
        return;
    case Pending::StaticIndicator:
        _staticMode = value & 0x03;
        _pending = Pending::None;
        return;
    case Pending::Booster:
        _boosterRatio = value & 0x03;
        _pending = Pending::None;
        return;
    case Pending::None:
        break;
    }

    if (value <= 0x0f) { // column address, low nibble
        _column = (_column & 0xf0) | value;
    } else if (value <= 0x1f) { // column address, high nibble
        _column = (_column & 0x0f) | (value & 0x0f) << 4;
    } else if (value <= 0x27) {
        _resistorRatio = value & 0x07;
    } else if (value <= 0x2f) {
        _powerControl = value & 0x07;
    } else if (value >= 0x40 && value <= 0x7f) {
        _startLine = value & 0x3f;
    } else if (value == 0x81) {
        _pending = Pending::Volume;
    } else if (value == 0xa0 || value == 0xa1) {
        _adcReverse = value & 1;
    } else if (value == 0xa2 || value == 0xa3) {
        _bias7 = value & 1;
    } else if (value == 0xa4 || value == 0xa5) {
        _allPointsOn = value & 1;
    } else if (value == 0xa6 || value == 0xa7) {
        _reverse = value & 1;
    } else if (value == 0xac || value == 0xad) {
        _staticIndicator = value & 1;
        _pending = Pending::StaticIndicator;
    } else if (value == 0xae || value == 0xaf) {
        _displayOn = value & 1;
    } else if (value >= 0xb0 && value <= 0xbf) {
        _page = value & 0x0f;
    } else if (value >= 0xc0 && value <= 0xcf) {
        _comReverse = value & 0x08;
    } else if (value == 0xe0) {
        _readModifyWrite = true;
        _savedColumn = _column;
    } else if (value == 0xee) {
        if (_readModifyWrite) _column = _savedColumn;
        _readModifyWrite = false;
    } else if (value == 0xe2) {
        commandReset();
    } else if (value == 0xf8) {
        _pending = Pending::Booster;
    }
    // E3 (NOP), F0 (test) and undefined codes do nothing.
}

void St7565::advanceColumn() {
    // The column address stops at $83.
    if (_column < kColumns - 1) ++_column;
}

void St7565::writeData(uint8_t value) {
    if (_page < kPages && _column < kColumns) _ram[_page][_column] = value;
    advanceColumn();
}

uint8_t St7565::readData() {
    const uint8_t result = _busHolder;
    _busHolder = (_page < kPages && _column < kColumns) ? _ram[_page][_column] : 0;
    if (!_readModifyWrite) advanceColumn();
    return result;
}

uint8_t St7565::readStatus() const {
    return static_cast<uint8_t>((_adcReverse ? 0x40 : 0) | (_displayOn ? 0 : 0x20));
}

bool St7565::pixel(int segment, int row) const {
    if (segment < 0 || segment >= kColumns || row < 0 || row >= kRows) return false;
    if (!_displayOn) return false;
    if (_allPointsOn) return true;
    const int column = _adcReverse ? kColumns - 1 - segment : segment;
    bool on;
    if (row == kRows - 1) {
        on = _ram[8][column] & 1; // COMS: page 8, D0, not scrolled
    } else {
        const int com = _comReverse ? 63 - row : row;
        const int line = (com + _startLine) & 63;
        on = (_ram[line >> 3][column] >> (line & 7)) & 1;
    }
    return on != _reverse;
}

void Lcd::reset() {
    for (auto &chip : _chips) chip.reset();
}

bool Lcd::pixel(int x, int y) const {
    if (x < 0 || x >= kWidth) return false;
    return x < St7565::kColumns ? _chips[Left].pixel(x, y) : _chips[Right].pixel(x - St7565::kColumns, y);
}

uint8_t Lcd::darkGray(int volume) {
    return static_cast<uint8_t>(std::clamp(0x20 - (volume - kOsVolume) * 4, 0x00, 0xc8));
}

uint8_t Lcd::lightGray(int volume) {
    return static_cast<uint8_t>(std::clamp(0xc8 - std::max(0, volume - kOsVolume) * 3, 0x20, 0xc8));
}

std::array<uint8_t, Lcd::kWidth * Lcd::kHeight> Lcd::pixels() const {
    std::array<uint8_t, kWidth * kHeight> out{};
    for (int y = 0; y < kHeight; ++y) {
        for (int x = 0; x < kWidth; ++x) out[y * kWidth + x] = pixel(x, y) ? 1 : 0;
    }
    return out;
}

} // namespace matneo
