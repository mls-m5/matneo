#include "lcd.h"
#include "mls-unit-test/unittest.h"

#include <initializer_list>

namespace {
using namespace matneo;

void commands(Lcd &lcd, Lcd::Controller controller, std::initializer_list<uint8_t> values) {
    for (auto value : values) lcd.writeCommand(controller, value);
}

// The Small ROM's init sequence ($00400806..).
void smallRomInit(Lcd &lcd) {
    for (auto c : {Lcd::Left, Lcd::Right}) commands(lcd, c, {0xa3, 0xa0, 0xc0, 0xa6});
    commands(lcd, Lcd::Left, {0xf8, 0x00, 0x22, 0x81, 0x1c, 0x2f});
    commands(lcd, Lcd::Right, {0x28});
    for (auto c : {Lcd::Left, Lcd::Right}) commands(lcd, c, {0x40, 0xb0, 0x10, 0x00, 0xaf});
}

} // namespace

TEST_SUIT_BEGIN(Lcd)

TEST_CASE("reset state: display off, contrast 32, status says off") {
    Lcd lcd;
    const auto &chip = lcd.controller(Lcd::Left);
    EXPECT_FALSE(chip.displayOn());
    EXPECT_EQ(chip.volume(), 32);
    EXPECT_EQ(lcd.readStatus(Lcd::Left), 0x20);
    EXPECT_FALSE(lcd.pixel(0, 0));
}

TEST_CASE("Small ROM init sequence sets the registers") {
    Lcd lcd;
    smallRomInit(lcd);
    const auto &left = lcd.controller(Lcd::Left);
    const auto &right = lcd.controller(Lcd::Right);
    EXPECT_TRUE(left.bias7());
    EXPECT_EQ(left.boosterRatio(), 0);
    EXPECT_EQ(left.resistorRatio(), 2);
    EXPECT_EQ(left.volume(), 0x1c);
    EXPECT_EQ(left.powerControl(), 7);
    EXPECT_EQ(right.powerControl(), 0);
    EXPECT_TRUE(left.displayOn());
    EXPECT_TRUE(right.displayOn());
    EXPECT_EQ(lcd.readStatus(Lcd::Right), 0x00);
}

TEST_CASE("data bytes are 8 vertical pixels, bit 0 on top, column auto-increments") {
    Lcd lcd;
    smallRomInit(lcd);
    commands(lcd, Lcd::Left, {0xb1, 0x10, 0x05});
    lcd.writeData(Lcd::Left, 0x81);
    lcd.writeData(Lcd::Left, 0x02);
    EXPECT_TRUE(lcd.pixel(5, 8));
    EXPECT_TRUE(lcd.pixel(5, 15));
    EXPECT_FALSE(lcd.pixel(5, 9));
    EXPECT_TRUE(lcd.pixel(6, 9));
    EXPECT_EQ(lcd.controller(Lcd::Left).column(), 7);
}

TEST_CASE("the right controller drives x = 132 + column") {
    Lcd lcd;
    smallRomInit(lcd);
    commands(lcd, Lcd::Right, {0xb0, 0x10, 0x00});
    lcd.writeData(Lcd::Right, 0x01);
    EXPECT_TRUE(lcd.pixel(132, 0));
    EXPECT_FALSE(lcd.pixel(0, 0));
    const auto pixels = lcd.pixels();
    EXPECT_EQ(pixels.size(), static_cast<size_t>(264 * 65));
    EXPECT_EQ(pixels[132], 1);
    EXPECT_EQ(pixels[0], 0);
}

TEST_CASE("column address stops at 131") {
    Lcd lcd;
    commands(lcd, Lcd::Left, {0x18, 0x03}); // $83
    lcd.writeData(Lcd::Left, 0xff);
    lcd.writeData(Lcd::Left, 0x0f);
    EXPECT_EQ(lcd.controller(Lcd::Left).column(), 131);
    EXPECT_EQ(lcd.controller(Lcd::Left).ram(0, 131), 0x0f);
}

TEST_CASE("data reads go through the bus holder: one dummy read after setting the address") {
    Lcd lcd;
    commands(lcd, Lcd::Left, {0xb2, 0x10, 0x00});
    lcd.writeData(Lcd::Left, 0x11);
    lcd.writeData(Lcd::Left, 0x22);
    commands(lcd, Lcd::Left, {0x10, 0x00});
    lcd.readData(Lcd::Left); // dummy
    EXPECT_EQ(lcd.readData(Lcd::Left), 0x11);
    EXPECT_EQ(lcd.readData(Lcd::Left), 0x22);
}

TEST_CASE("read-modify-write as the OS does it ($42070A): dummy read, read, write") {
    Lcd lcd;
    commands(lcd, Lcd::Left, {0xb0, 0x10, 0x00});
    for (uint8_t v : {0x01, 0x02, 0x04}) lcd.writeData(Lcd::Left, v);
    commands(lcd, Lcd::Left, {0x10, 0x00, 0xe0});
    for (int i = 0; i < 3; ++i) {
        lcd.readData(Lcd::Left);
        const uint8_t value = lcd.readData(Lcd::Left);
        lcd.writeData(Lcd::Left, value | 0x80);
    }
    lcd.writeCommand(Lcd::Left, 0xee);
    const auto &chip = lcd.controller(Lcd::Left);
    EXPECT_EQ(chip.ram(0, 0), 0x81);
    EXPECT_EQ(chip.ram(0, 1), 0x82);
    EXPECT_EQ(chip.ram(0, 2), 0x84);
    EXPECT_EQ(chip.column(), 0); // EE restores the column from E0
    EXPECT_FALSE(chip.readModifyWrite());
}

TEST_CASE("start line scrolls the 64 main rows; row 64 (COMS) is page 8 and fixed") {
    Lcd lcd;
    smallRomInit(lcd);
    commands(lcd, Lcd::Left, {0xb0, 0x10, 0x00});
    lcd.writeData(Lcd::Left, 0x01); // RAM line 0
    commands(lcd, Lcd::Left, {0xb8, 0x10, 0x00});
    lcd.writeData(Lcd::Left, 0x01); // COMS
    EXPECT_TRUE(lcd.pixel(0, 0));
    EXPECT_TRUE(lcd.pixel(0, 64));
    lcd.writeCommand(Lcd::Left, 0x41); // start line 1: RAM line 0 is shown on row 63
    EXPECT_FALSE(lcd.pixel(0, 0));
    EXPECT_TRUE(lcd.pixel(0, 63));
    EXPECT_TRUE(lcd.pixel(0, 64));
}

TEST_CASE("reverse, all points on, display off, ADC and COM direction") {
    Lcd lcd;
    smallRomInit(lcd);
    commands(lcd, Lcd::Left, {0xb0, 0x10, 0x00});
    lcd.writeData(Lcd::Left, 0x01);
    lcd.writeCommand(Lcd::Left, 0xa7);
    EXPECT_FALSE(lcd.pixel(0, 0));
    EXPECT_TRUE(lcd.pixel(1, 0));
    lcd.writeCommand(Lcd::Left, 0xa6);
    lcd.writeCommand(Lcd::Left, 0xa5);
    EXPECT_TRUE(lcd.pixel(50, 30));
    lcd.writeCommand(Lcd::Left, 0xa4);
    lcd.writeCommand(Lcd::Left, 0xa1); // column 0 drives SEG 131
    EXPECT_TRUE(lcd.pixel(131, 0));
    EXPECT_EQ(lcd.readStatus(Lcd::Left), 0x40);
    lcd.writeCommand(Lcd::Left, 0xa0);
    lcd.writeCommand(Lcd::Left, 0xc8); // COM reverse: RAM line 0 on row 63
    EXPECT_TRUE(lcd.pixel(0, 63));
    lcd.writeCommand(Lcd::Left, 0xc0);
    lcd.writeCommand(Lcd::Left, 0xae);
    EXPECT_FALSE(lcd.pixel(0, 0));
}

TEST_CASE("E2 command reset keeps RAM and display on, clears addresses and volume") {
    Lcd lcd;
    smallRomInit(lcd);
    commands(lcd, Lcd::Left, {0xb3, 0x12, 0x05});
    lcd.writeData(Lcd::Left, 0x01);
    lcd.writeCommand(Lcd::Left, 0xe2);
    const auto &chip = lcd.controller(Lcd::Left);
    EXPECT_EQ(chip.page(), 0);
    EXPECT_EQ(chip.column(), 0);
    EXPECT_EQ(chip.volume(), 32);
    EXPECT_TRUE(chip.displayOn());
    EXPECT_EQ(chip.ram(3, 0x25), 0x01);
}

TEST_CASE("two-byte commands: volume, booster and static indicator take the next byte") {
    Lcd lcd;
    commands(lcd, Lcd::Left, {0x81, 0xff, 0xf8, 0x01, 0xad, 0x02});
    const auto &chip = lcd.controller(Lcd::Left);
    EXPECT_EQ(chip.volume(), 0x3f);
    EXPECT_EQ(chip.boosterRatio(), 1);
    EXPECT_TRUE(chip.staticIndicator());
    // The byte after 81 is not executed as a command.
    commands(lcd, Lcd::Left, {0x81, 0xaf});
    EXPECT_FALSE(chip.displayOn());
}

TEST_SUIT_END
