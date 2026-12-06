#include "cpu.h"
#include "mls-unit-test/unittest.h"

#include <initializer_list>
#include <vector>

namespace {
using namespace matneo;

class RamBus final : public ICpuBus {
public:
    uint8_t read8(uint32_t address) override { return bytes[address & 0xffff]; }
    uint16_t read16(uint32_t address) override {
        return static_cast<uint16_t>(read8(address) << 8 | read8(address + 1));
    }
    void write8(uint32_t address, uint8_t value) override { bytes[address & 0xffff] = value; }
    void write16(uint32_t address, uint16_t value) override {
        write8(address, static_cast<uint8_t>(value >> 8));
        write8(address + 1, static_cast<uint8_t>(value));
    }
    void words(uint32_t address, std::initializer_list<uint16_t> values) {
        for (auto value : values) {
            write16(address, value);
            address += 2;
        }
    }
    std::vector<uint8_t> bytes = std::vector<uint8_t>(65536);
};

// Reset vectors: SSP $8000, PC $1000.
void setVectors(RamBus &bus) {
    bus.words(0, {0x0000, 0x8000, 0x0000, 0x1000});
}

} // namespace

TEST_SUIT_BEGIN(Cpu)

TEST_CASE("reset loads the stack pointer and program counter") {
    RamBus bus;
    setVectors(bus);
    Cpu cpu{bus};
    cpu.reset();
    EXPECT_EQ(cpu.pc(), 0x1000u);
    EXPECT_EQ(cpu.a(7), 0x8000u);
    EXPECT_EQ(cpu.sr(), 0x2700);
}

TEST_CASE("moveq, add and a store to memory") {
    RamBus bus;
    setVectors(bus);
    // moveq #5,d0; moveq #-3,d1; add.l d1,d0; move.w d0,$2000.w
    bus.words(0x1000, {0x7005, 0x72fd, 0xd081, 0x31c0, 0x2000});
    Cpu cpu{bus};
    cpu.reset();
    for (int i = 0; i < 4; ++i) cpu.step();
    EXPECT_EQ(cpu.d(0), 2u);
    EXPECT_EQ(bus.read16(0x2000), 2);
    EXPECT_EQ(cpu.pc(), 0x100au);
}

TEST_CASE("dbf loop and bsr/rts") {
    RamBus bus;
    setVectors(bus);
    // moveq #3,d0; loop: addq.l #1,d1; dbf d0,loop; bsr sub; nop ... sub: moveq #9,d2; rts
    bus.words(0x1000, {0x7003, 0x5281, 0x51c8, 0xfffc, 0x6102, 0x4e71, 0x7409, 0x4e75});
    Cpu cpu{bus};
    cpu.reset();
    for (int i = 0; i < 1 + 4 * 2 + 3; ++i) cpu.step();
    EXPECT_EQ(cpu.d(1), 4u);
    EXPECT_EQ(cpu.d(2), 9u);
    EXPECT_EQ(cpu.pc(), 0x100au);
}

TEST_CASE("interrupt above the mask is taken with the autovector") {
    RamBus bus;
    setVectors(bus);
    bus.words(0x64 + 4 * 3, {0x0000, 0x3000}); // level 4 autovector (28)
    bus.words(0x1000, {0x46fc, 0x2000, 0x4e71}); // move #$2000,sr; nop
    Cpu cpu{bus};
    cpu.reset();
    cpu.step();
    cpu.setInterruptLevel(4);
    cpu.step();
    EXPECT_EQ(cpu.pc(), 0x3000u);
    EXPECT_EQ((cpu.sr() & 0x0700), 0x0400);
}

TEST_SUIT_END
