#include "flash.h"
#include "mls-unit-test/unittest.h"

#include <vector>

namespace {
using namespace matneo;

// The Neo firmware's byte-wide command style (os3kneorom $412DCE..$413076):
// byte writes at $AAA / $555 (word addresses $555 / $2AA).
void unlock(Flash &flash) {
    flash.write8(0xaaa, 0xaa);
    flash.write8(0x555, 0x55);
}

void programWord(Flash &flash, uint32_t offset, uint16_t value) {
    flash.write16(0xaaa, 0x00aa);
    flash.write16(0x554, 0x0055);
    flash.write16(0xaaa, 0x00a0);
    flash.write16(offset, value);
}

} // namespace

TEST_SUIT_BEGIN(Flash)

TEST_CASE("a new chip is erased and reads big-endian words") {
    Flash flash;
    EXPECT_EQ(flash.read16(0), 0xffff);
    std::vector<uint8_t> image{0x00, 0x07, 0xff, 0xf0};
    flash.load(0, image);
    EXPECT_EQ(flash.read16(0), 0x0007);
    EXPECT_EQ(flash.read16(2), 0xfff0);
    EXPECT_EQ(flash.read8(1), 0x07);
    EXPECT_FALSE(flash.dirty());
}

TEST_CASE("CFI query as the firmware does it: byte write $98 at $AA, odd byte reads") {
    Flash flash;
    flash.write8(0xaa, 0x98);
    EXPECT_TRUE(flash.mode() == Flash::Mode::CfiQuery);
    EXPECT_EQ(flash.read8(0x21), 'Q');
    EXPECT_EQ(flash.read8(0x23), 'R');
    EXPECT_EQ(flash.read8(0x25), 'Y');
    EXPECT_EQ(flash.read8(0x20), 0); // DQ15..8 are 0
    // Command set 0x0002, built from two byte reads like the firmware.
    EXPECT_EQ((flash.read8(0x27) | flash.read8(0x29) << 8), 2);
    EXPECT_EQ(flash.read8(0x4f), 0x16); // 2^22 bytes
    EXPECT_EQ(flash.read8(0x59), 2);    // two erase regions
    EXPECT_EQ(flash.read8(0x5b), 7);    // 8 blocks
    EXPECT_EQ(flash.read8(0x5f), 0x20); // of 8 KiB
    EXPECT_EQ(flash.read8(0x63), 0x3e); // 63 blocks
    EXPECT_EQ(flash.read8(0x69), 0x01); // of 64 KiB
    // The firmware writes $FF into query space; that must not leave query mode.
    flash.write8(0x29, 0xff);
    EXPECT_EQ(flash.read8(0x21), 'Q');
    flash.write8(0xaaa, 0xf0);
    EXPECT_TRUE(flash.mode() == Flash::Mode::ReadArray);
    EXPECT_EQ(flash.read16(0x20), 0xffff);
}

TEST_CASE("autoselect gives the ST manufacturer and M29W320EB device codes") {
    Flash flash;
    unlock(flash);
    flash.write8(0xaaa, 0x90);
    EXPECT_EQ(flash.read16(0), 0x0020);
    EXPECT_EQ(flash.read16(2), 0x2257);
    EXPECT_EQ(flash.read16(0x10004), 0); // block protection status
    flash.write8(0, 0xf0);
    EXPECT_EQ(flash.read16(0), 0xffff);
}

TEST_CASE("word program only clears bits and sets the dirty flag") {
    Flash flash;
    programWord(flash, 0x1000, 0x1234);
    EXPECT_EQ(flash.read16(0x1000), 0x1234);
    EXPECT_TRUE(flash.dirty());
    // DQ7 data polling: the read already returns the programmed data.
    EXPECT_EQ((flash.read16(0x1000) & 0x80), (0x1234 & 0x80));
    programWord(flash, 0x1000, 0xff0f);
    EXPECT_EQ(flash.read16(0x1000), 0x1204);
    EXPECT_TRUE(flash.mode() == Flash::Mode::ReadArray);
    flash.clearDirty();
    EXPECT_FALSE(flash.dirty());
}

TEST_CASE("F0 in the data cycle of a program is data, not reset") {
    Flash flash;
    programWord(flash, 0x2000, 0x00f0);
    EXPECT_EQ(flash.read16(0x2000), 0x00f0);
}

TEST_CASE("a broken unlock sequence returns to read array") {
    Flash flash;
    flash.write8(0xaaa, 0xaa);
    flash.write8(0x554, 0x55); // word $2AA is byte $554/$555: still valid
    flash.write8(0x100, 0xa0); // wrong address for the command
    flash.write16(0x3000, 0x0000);
    EXPECT_EQ(flash.read16(0x3000), 0xffff);
    EXPECT_TRUE(flash.mode() == Flash::Mode::ReadArray);
}

TEST_CASE("block erase clears one 8 KiB boot block or one 64 KiB main block") {
    Flash flash;
    std::vector<uint8_t> zeros(Flash::kSize, 0);
    flash.load(0, zeros);
    // Firmware sequence: F0, AA 55 80 AA 55, then $30 at the block.
    flash.write8(0xaaa, 0xf0);
    unlock(flash);
    flash.write8(0xaaa, 0x80);
    unlock(flash);
    flash.write8(0x2001, 0x30);
    EXPECT_EQ(flash.read16(0x1ffe), 0x0000);
    EXPECT_EQ(flash.read16(0x2000), 0xffff);
    EXPECT_EQ(flash.read16(0x3ffe), 0xffff);
    EXPECT_EQ(flash.read16(0x4000), 0x0000);
    EXPECT_EQ(flash.read8(0x2001), 0xff); // the firmware polls until $FF

    unlock(flash);
    flash.write8(0xaaa, 0x80);
    unlock(flash);
    flash.write8(0x70000, 0x30);
    EXPECT_EQ(flash.read16(0x6fffe), 0x0000);
    EXPECT_EQ(flash.read16(0x70000), 0xffff);
    EXPECT_EQ(flash.read16(0x7fffe), 0xffff);
    EXPECT_EQ(flash.read16(0x80000), 0x0000);
}

TEST_CASE("chip erase") {
    Flash flash;
    std::vector<uint8_t> zeros(16, 0);
    flash.load(0x3ffff0, zeros);
    unlock(flash);
    flash.write8(0xaaa, 0x80);
    unlock(flash);
    flash.write8(0xaaa, 0x10);
    EXPECT_EQ(flash.read16(0x3ffff0), 0xffff);
    EXPECT_TRUE(flash.dirty());
}

TEST_CASE("unlock bypass programs with two cycles and leaves with 90 00") {
    Flash flash;
    unlock(flash);
    flash.write8(0xaaa, 0x20);
    flash.write16(0, 0x00a0);
    flash.write16(0x100, 0xabcd);
    flash.write16(0, 0x00a0);
    flash.write16(0x102, 0x1234);
    EXPECT_EQ(flash.read16(0x100), 0xabcd);
    EXPECT_EQ(flash.read16(0x102), 0x1234);
    flash.write16(0, 0x0090);
    flash.write16(0, 0x0000);
    EXPECT_TRUE(flash.mode() == Flash::Mode::ReadArray);
}

TEST_CASE("stray 90 00 in read array mode is ignored") {
    Flash flash;
    flash.write8(0xaaa, 0x90);
    flash.write8(0xaaa, 0x00);
    EXPECT_TRUE(flash.mode() == Flash::Mode::ReadArray);
    EXPECT_EQ(flash.read16(0), 0xffff);
}

TEST_CASE("block geometry") {
    EXPECT_EQ(Flash::blockStart(0x5432), 0x4000u);
    EXPECT_EQ(Flash::blockSize(0xfffe), 0x2000u);
    EXPECT_EQ(Flash::blockStart(0x12345), 0x10000u);
    EXPECT_EQ(Flash::blockSize(0x3fffff), 0x10000u);
}

TEST_SUIT_END
