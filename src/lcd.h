#pragma once

// The Neo's 264x65 LCD: two ST7565R-compatible controllers, each driving one half
// of the panel (132 columns x 65 rows). The left controller sits at $01008000
// (command) / $01008001 (data), the right one at $01000000 / $01000001. See
// docs/lcd.md and docs/hardware.md.

#include <array>
#include <cstdint>

namespace matneo {

// One ST7565R in parallel (8080/6800) mode: 9 pages x 132 columns of display RAM.
// Pages 0..7 are the 64 main rows (scrolled by the display start line), page 8 bit 0
// is the fixed indicator row COMS. Command and data timing are not modelled; the
// chip is never busy.
class St7565 {
public:
    static constexpr int kColumns = 132;
    static constexpr int kPages = 9;
    static constexpr int kRows = 65; // 64 main rows + COMS

    St7565();

    // The /RES pin: default state of datasheet "The Reset Circuit" (RAM is kept).
    void reset();

    void writeCommand(uint8_t value);
    void writeData(uint8_t value);
    // Display data read through the bus holder: the first read after setting the
    // address or writing returns stale data (the datasheet's dummy read).
    uint8_t readData();
    // BUSY (bit 7, always 0), ADC (bit 6, 1 = reverse), ON/OFF (bit 5, 1 = off),
    // RESET (bit 4, always 0).
    uint8_t readStatus() const;

    // True when the pixel at segment output `segment` (0..131) and row `row`
    // (0..64, row 64 = COMS) is dark, after start line, ADC, COM direction,
    // reverse, all-points and display-off are applied.
    bool pixel(int segment, int row) const;

    uint8_t ram(int page, int column) const { return _ram[page][column]; }
    int page() const { return _page; }
    int column() const { return _column; }
    int startLine() const { return _startLine; }
    bool displayOn() const { return _displayOn; }
    bool reverse() const { return _reverse; }
    bool allPointsOn() const { return _allPointsOn; }
    bool adcReverse() const { return _adcReverse; }
    bool comReverse() const { return _comReverse; }
    bool readModifyWrite() const { return _readModifyWrite; }
    // Electronic volume (contrast), 0..63; reset value 32.
    uint8_t volume() const { return _volume; }
    // Power control bits: 4 = booster, 2 = voltage regulator, 1 = voltage follower.
    uint8_t powerControl() const { return _powerControl; }
    uint8_t resistorRatio() const { return _resistorRatio; }
    uint8_t boosterRatio() const { return _boosterRatio; }
    bool bias7() const { return _bias7; } // true after A3 (1/7), false after A2 (1/9)
    bool staticIndicator() const { return _staticIndicator; }

private:
    enum class Pending {
        None,
        Volume,          // after 81: the next command byte is the volume
        StaticIndicator, // after AC/AD: the next command byte is the blink mode
        Booster,         // after F8: the next command byte is the booster ratio
    };

    void commandReset(); // the E2 command: items 11..19 of the reset list
    void advanceColumn();

    std::array<std::array<uint8_t, kColumns>, kPages> _ram{};
    int _page = 0;
    int _column = 0;
    int _savedColumn = 0;
    int _startLine = 0;
    uint8_t _busHolder = 0;
    bool _displayOn = false;
    bool _reverse = false;
    bool _allPointsOn = false;
    bool _adcReverse = false;
    bool _comReverse = false;
    bool _readModifyWrite = false;
    bool _bias7 = false;
    bool _staticIndicator = false;
    uint8_t _volume = 32;
    uint8_t _powerControl = 0;
    uint8_t _resistorRatio = 0;
    uint8_t _boosterRatio = 0;
    uint8_t _staticMode = 0;
    Pending _pending = Pending::None;
};

// The panel: the left controller drives x = 0..131, the right one x = 132..263
// (segment n of either controller is x = n within its half).
class Lcd {
public:
    static constexpr int kWidth = 2 * St7565::kColumns; // 264
    static constexpr int kHeight = St7565::kRows;       // 65

    enum Controller : int {
        Left = 0,  // $01008000
        Right = 1, // $01000000
    };

    void reset();

    void writeCommand(Controller controller, uint8_t value) { _chips[controller].writeCommand(value); }
    void writeData(Controller controller, uint8_t value) { _chips[controller].writeData(value); }
    uint8_t readData(Controller controller) { return _chips[controller].readData(); }
    uint8_t readStatus(Controller controller) const { return _chips[controller].readStatus(); }

    // Pixels row by row, kWidth x kHeight, 1 = dark.
    std::array<uint8_t, kWidth * kHeight> pixels() const;

    // Contrast: the left controller's electronic volume drives the panel (the
    // right one uses its supply). The OS sets 43; there a dark pixel is grey
    // $20 and a light one $C8 (the colours of the screenshots). Higher values
    // darken the dark pixels and, above 43, grey the light ones too; lower
    // values fade the dark pixels until they vanish.
    static constexpr int kOsVolume = 43;
    int volume() const { return _chips[Left].volume(); }
    static uint8_t darkGray(int volume);
    static uint8_t lightGray(int volume);
    bool pixel(int x, int y) const;

    St7565 &controller(Controller controller) { return _chips[controller]; }
    const St7565 &controller(Controller controller) const { return _chips[controller]; }

private:
    std::array<St7565, 2> _chips;
};

} // namespace matneo
