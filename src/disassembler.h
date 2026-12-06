#pragma once

// 68000 disassembler in Motorola syntax as printed by capstone, for example
// "move.w #$2700, sr" or "movem.l d2-d7/a2, -(a7)". Only the 68000 (not the
// 68020 addressing modes): words the 68000 does not execute come out as
// "dc.w $xxxx" with length 2. See docs/cpu.md.

#include <cstdint>
#include <functional>
#include <span>
#include <string>

namespace matneo {

struct DisassembledInstruction {
    std::string mnemonic; // "move.w", "dc.w" for an invalid opcode
    std::string operands; // "#$2700, sr"; empty when there are none
    uint32_t length = 2;  // bytes
    bool valid = true;    // false for "dc.w"

    std::string text() const { return operands.empty() ? mnemonic : mnemonic + " " + operands; }
};

// read16 returns the big-endian word at an (even) address.
DisassembledInstruction disassemble(const std::function<uint16_t(uint32_t)> &read16, uint32_t address);

// bytes[0] is at `address`; bytes past the end read as zero.
DisassembledInstruction disassemble(std::span<const uint8_t> bytes, uint32_t address);

} // namespace matneo
