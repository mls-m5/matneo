#include "disassembler.h"
#include "mls-unit-test/unittest.h"

#include <initializer_list>
#include <string>
#include <vector>

namespace {
using namespace matneo;

// Disassembles the words at $1000.
DisassembledInstruction dis(std::initializer_list<uint16_t> words) {
    std::vector<uint8_t> bytes;
    for (uint16_t word : words) {
        bytes.push_back(static_cast<uint8_t>(word >> 8));
        bytes.push_back(static_cast<uint8_t>(word));
    }
    return disassemble(std::span<const uint8_t>(bytes), 0x1000);
}

std::string text(std::initializer_list<uint16_t> words) { return dis(words).text(); }

} // namespace

TEST_SUIT_BEGIN(Disassembler)

TEST_CASE("moves and immediates in capstone syntax") {
    EXPECT_EQ(text({0x46fc, 0x2700}), std::string("move.w #$2700, sr"));
    EXPECT_EQ(text({0x303c, 0x8000}), std::string("move.w #$8000, d0"));
    EXPECT_EQ(text({0x21fc, 0x0000, 0x0001, 0x0004}), std::string("move.l #$1, $4.w"));
    EXPECT_EQ(text({0x3039, 0xffff, 0x8000}), std::string("move.w $ffff8000.l, d0"));
    EXPECT_EQ(text({0x70ff}), std::string("moveq #$ff, d0"));
    EXPECT_EQ(text({0x2a6c, 0x0008}), std::string("movea.l $8(a4), a5"));
    EXPECT_EQ(text({0x4e60}), std::string("move a0, usp"));
    EXPECT_EQ(text({0x40c0}), std::string("move.w sr, d0"));
    EXPECT_EQ(dis({0x21fc, 0x0000, 0x0001, 0x0004}).length, 8u);
}

TEST_CASE("addressing modes") {
    EXPECT_EQ(text({0x2028, 0xfffe}), std::string("move.l -$2(a0), d0"));
    EXPECT_EQ(text({0x2028, 0x0000}), std::string("move.l $0(a0), d0"));
    EXPECT_EQ(text({0x2030, 0x0800}), std::string("move.l (a0, d0.l), d0"));
    EXPECT_EQ(text({0x2030, 0x90fe}), std::string("move.l -$2(a0, a1.w), d0"));
    EXPECT_EQ(text({0x203a, 0xfffe}), std::string("move.l $1000(pc), d0"));
    EXPECT_EQ(text({0x4efb, 0x0002}), std::string("jmp $1004(pc, d0.w)"));
    EXPECT_EQ(text({0x2018}), std::string("move.l (a0)+, d0"));
    EXPECT_EQ(text({0x2f00}), std::string("move.l d0, -(a7)"));
}

TEST_CASE("branches and register lists") {
    EXPECT_EQ(text({0x66fe}), std::string("bne.b $1000"));
    EXPECT_EQ(text({0x6100, 0xfffe}), std::string("bsr.w $1000"));
    EXPECT_EQ(text({0x51c8, 0xfffe}), std::string("dbra d0, $1000"));
    EXPECT_EQ(text({0x48e7, 0xc0c0}), std::string("movem.l d0-d1/a0-a1, -(a7)"));
    EXPECT_EQ(text({0x4cdf, 0x3f3c}), std::string("movem.l (a7)+, d2-d5/a0-a5"));
    EXPECT_EQ(text({0x4e75}), std::string("rts"));
    EXPECT_EQ(text({0x4e50, 0xfffc}), std::string("link.w a0, #$fffc"));
}

TEST_CASE("arithmetic, bits and shifts") {
    EXPECT_EQ(text({0x5080}), std::string("addq.l #$8, d0"));
    EXPECT_EQ(text({0x0c00, 0x0001}), std::string("cmpi.b #$1, d0"));
    EXPECT_EQ(text({0x023c, 0x0001}), std::string("andi.b #$1, ccr"));
    EXPECT_EQ(text({0xc141}), std::string("exg.l d0, d1"));
    EXPECT_EQ(text({0xc188}), std::string("exg.l d0, a0"));
    EXPECT_EQ(text({0xb308}), std::string("cmpm.b (a0)+, (a1)+"));
    EXPECT_EQ(text({0x0810, 0x0007}), std::string("btst.b #$7, (a0)"));
    EXPECT_EQ(text({0xe148}), std::string("lsl.w #$8, d0"));
    EXPECT_EQ(text({0xe1e0}), std::string("asl.w -(a0)"));
    EXPECT_EQ(text({0xc0fc, 0x0002}), std::string("mulu.w #$2, d0"));
}

TEST_CASE("words the 68000 does not execute are dc.w") {
    const DisassembledInstruction cmpiPc = dis({0x0c3a, 0x0001, 0x0010});
    EXPECT_EQ(cmpiPc.text(), std::string("dc.w $c3a"));
    EXPECT_EQ(cmpiPc.length, 2u);
    EXPECT_EQ(cmpiPc.valid, false);
    EXPECT_EQ(text({0x4e7a, 0x0801}), std::string("dc.w $4e7a"));
    EXPECT_EQ(text({0xa000}), std::string("dc.w $a000"));
    EXPECT_EQ(text({0x4afc}), std::string("illegal"));
}

TEST_SUIT_END
