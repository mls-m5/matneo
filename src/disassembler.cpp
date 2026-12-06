#include "disassembler.h"

#include <cstdio>

// GCC 12 reports false -Wrestrict warnings for `"(" + std::string` chains.
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wrestrict"
#endif

namespace matneo {
namespace {

// Effective address classes as bit masks over the twelve 68000 modes.
enum EaBits : unsigned {
    eaDn = 1u << 0,
    eaAn = 1u << 1,
    eaIndirect = 1u << 2,
    eaPostIncrement = 1u << 3,
    eaPreDecrement = 1u << 4,
    eaDisplacement = 1u << 5,
    eaIndex = 1u << 6,
    eaAbsoluteWord = 1u << 7,
    eaAbsoluteLong = 1u << 8,
    eaPcDisplacement = 1u << 9,
    eaPcIndex = 1u << 10,
    eaImmediate = 1u << 11,

    eaAll = 0xfffu,
    eaData = eaAll & ~eaAn,
    eaMemory = eaData & ~eaDn,
    eaControl = eaIndirect | eaDisplacement | eaIndex | eaAbsoluteWord | eaAbsoluteLong | eaPcDisplacement | eaPcIndex,
    eaAlterable = eaDn | eaAn | eaIndirect | eaPostIncrement | eaPreDecrement | eaDisplacement | eaIndex |
                  eaAbsoluteWord | eaAbsoluteLong,
    eaDataAlterable = eaAlterable & ~eaAn,
    eaMemoryAlterable = eaDataAlterable & ~eaDn,
};

constexpr unsigned eaBit(int mode, int reg) {
    if (mode < 7) return 1u << mode;
    return reg <= 4 ? 1u << (7 + reg) : 0u;
}

std::string hex(uint32_t value) {
    char buffer[16];
    std::snprintf(buffer, sizeof buffer, "$%x", value);
    return buffer;
}

std::string signedHex(int32_t value) {
    return value < 0 ? "-" + hex(0u - static_cast<uint32_t>(value)) : hex(static_cast<uint32_t>(value));
}

const char *const conditionNames[16] = {"t",  "f",  "hi", "ls", "cc", "cs", "ne", "eq",
                                        "vc", "vs", "pl", "mi", "ge", "lt", "gt", "le"};

char sizeSuffix(int size) { return size == 1 ? 'b' : size == 2 ? 'w' : 'l'; }

int sizeFromBits(int bits) { return bits == 0 ? 1 : bits == 1 ? 2 : 4; }

std::string dataRegister(int reg) { return "d" + std::to_string(reg); }
std::string addressRegister(int reg) { return "a" + std::to_string(reg); }

// Register list of MOVEM: "d0-d1/d7/a0-a1". Bit 0 is d0 (reversed for -(An)).
std::string registerList(uint16_t mask, bool reversed) {
    if (reversed) {
        uint16_t flipped = 0;
        for (int i = 0; i < 16; ++i)
            if (mask & (1u << i)) flipped |= static_cast<uint16_t>(1u << (15 - i));
        mask = flipped;
    }
    std::string out;
    for (int bank = 0; bank < 2; ++bank) {
        const char prefix = bank == 0 ? 'd' : 'a';
        int i = 0;
        while (i < 8) {
            if (!(mask & (1u << (bank * 8 + i)))) {
                ++i;
                continue;
            }
            int last = i;
            while (last + 1 < 8 && (mask & (1u << (bank * 8 + last + 1)))) ++last;
            if (!out.empty()) out += '/';
            out += prefix + std::to_string(i);
            if (last > i) out += std::string("-") + prefix + std::to_string(last);
            i = last + 1;
        }
    }
    return out;
}

class Decoder {
public:
    Decoder(const std::function<uint16_t(uint32_t)> &read16, uint32_t address)
        : _read16(read16), _start(address), _pc(address) {}

    DisassembledInstruction run() {
        const uint16_t opcode = fetch();
        DisassembledInstruction out;
        if (!decode(opcode, out)) {
            out.mnemonic = "dc.w";
            out.operands = hex(opcode);
            out.valid = false;
            out.length = 2;
            return out;
        }
        out.length = _pc - _start;
        return out;
    }

private:
    uint16_t fetch() {
        const uint16_t value = _read16(_pc);
        _pc += 2;
        return value;
    }

    std::string indexSuffix(uint16_t extension) {
        const int reg = (extension >> 12) & 7;
        std::string out = (extension & 0x8000) ? addressRegister(reg) : dataRegister(reg);
        out += (extension & 0x0800) ? ".l" : ".w";
        return out;
    }

    // Formats the effective address, fetching its extension words. Returns
    // false (and nothing) when the mode is not in `allowed`.
    bool ea(int mode, int reg, int size, unsigned allowed, std::string &out) {
        if (!(eaBit(mode, reg) & allowed)) return false;
        switch (mode) {
        case 0:
            out = dataRegister(reg);
            return true;
        case 1:
            out = addressRegister(reg);
            return true;
        case 2:
            out = "(" + addressRegister(reg) + ")";
            return true;
        case 3:
            out = "(" + addressRegister(reg) + ")+";
            return true;
        case 4:
            out = "-(" + addressRegister(reg) + ")";
            return true;
        case 5:
            out = signedHex(static_cast<int16_t>(fetch())) + "(" + addressRegister(reg) + ")";
            return true;
        case 6: {
            const uint16_t extension = fetch();
            const auto displacement = static_cast<int8_t>(extension & 0xff);
            out = (displacement ? signedHex(displacement) : std::string()) + "(" + addressRegister(reg) + ", " +
                  indexSuffix(extension) + ")";
            return true;
        }
        default:
            break;
        }
        switch (reg) {
        case 0:
            out = hex(fetch()) + ".w";
            return true;
        case 1: {
            const uint32_t high = fetch();
            out = hex(high << 16 | fetch()) + ".l";
            return true;
        }
        case 2: {
            const uint32_t base = _pc;
            out = hex(base + static_cast<uint32_t>(static_cast<int16_t>(fetch()))) + "(pc)";
            return true;
        }
        case 3: {
            const uint32_t base = _pc;
            const uint16_t extension = fetch();
            const uint32_t target = base + static_cast<uint32_t>(static_cast<int8_t>(extension & 0xff));
            out = hex(target) + "(pc, " + indexSuffix(extension) + ")";
            return true;
        }
        default:
            out = "#" + hex(immediate(size));
            return true;
        }
    }

    uint32_t immediate(int size) {
        if (size == 4) {
            const uint32_t high = fetch();
            return high << 16 | fetch();
        }
        const uint16_t word = fetch();
        return size == 1 ? word & 0xffu : word;
    }

    static void set(DisassembledInstruction &out, std::string mnemonic, std::string operands = {}) {
        out.mnemonic = std::move(mnemonic);
        out.operands = std::move(operands);
    }

    static std::string sized(const char *name, int size) { return std::string(name) + "." + sizeSuffix(size); }

    bool decode(uint16_t op, DisassembledInstruction &out) {
        const int mode = (op >> 3) & 7;
        const int reg = op & 7;
        const int reg2 = (op >> 9) & 7;
        const int opmode = (op >> 6) & 7;
        std::string a;
        std::string b;
        switch (op >> 12) {
        case 0x0:
            return decodeGroup0(op, out);
        case 0x1:
        case 0x2:
        case 0x3: {
            const int size = (op >> 12) == 1 ? 1 : (op >> 12) == 2 ? 4 : 2;
            const int destMode = (op >> 6) & 7;
            unsigned sourceAllowed = size == 1 ? eaAll & ~eaAn : eaAll;
            if (destMode == 1 && size == 1) return false;
            if (!ea(mode, reg, size, sourceAllowed, a)) return false;
            if (destMode == 1) {
                set(out, sized("movea", size), a + ", " + addressRegister(reg2));
                return true;
            }
            if (!ea(destMode, reg2, size, eaDataAlterable, b)) return false;
            set(out, sized("move", size), a + ", " + b);
            return true;
        }
        case 0x4:
            return decodeGroup4(op, out);
        case 0x5: {
            if ((op & 0xc0) == 0xc0) {
                const int condition = (op >> 8) & 15;
                if (mode == 1) {
                    const uint32_t base = _pc;
                    const uint32_t target = base + static_cast<uint32_t>(static_cast<int16_t>(fetch()));
                    set(out, condition == 1 ? std::string("dbra") : std::string("db") + conditionNames[condition],
                        dataRegister(reg) + ", " + hex(target));
                    return true;
                }
                if (!ea(mode, reg, 1, eaDataAlterable, a)) return false;
                set(out, std::string("s") + conditionNames[condition] + ".b", a);
                return true;
            }
            const int size = sizeFromBits((op >> 6) & 3);
            if (!ea(mode, reg, size, size == 1 ? eaDataAlterable : eaAlterable, a)) return false;
            const int quick = reg2 == 0 ? 8 : reg2;
            set(out, sized((op & 0x100) ? "subq" : "addq", size), "#" + hex(static_cast<uint32_t>(quick)) + ", " + a);
            return true;
        }
        case 0x6: {
            const int condition = (op >> 8) & 15;
            const uint32_t base = _pc;
            int32_t displacement = static_cast<int8_t>(op & 0xff);
            bool word = false;
            if (displacement == 0) {
                displacement = static_cast<int16_t>(fetch());
                word = true;
            }
            const char *name = condition == 0 ? "ra" : condition == 1 ? "sr" : conditionNames[condition];
            set(out, std::string("b") + name + (word ? ".w" : ".b"), hex(base + static_cast<uint32_t>(displacement)));
            return true;
        }
        case 0x7:
            if (op & 0x100) return false;
            set(out, "moveq", "#" + hex(op & 0xffu) + ", " + dataRegister(reg2));
            return true;
        case 0x8:
        case 0xc: {
            const bool isAnd = (op >> 12) == 0xc;
            if (opmode == 3 || opmode == 7) {
                if (!ea(mode, reg, 2, eaData, a)) return false;
                const char *name = isAnd ? (opmode == 3 ? "mulu.w" : "muls.w") : (opmode == 3 ? "divu.w" : "divs.w");
                set(out, name, a + ", " + dataRegister(reg2));
                return true;
            }
            if (opmode == 4 && mode <= 1) {
                const char *name = isAnd ? "abcd.b" : "sbcd.b";
                if (mode == 0) set(out, name, dataRegister(reg) + ", " + dataRegister(reg2));
                else set(out, name, "-(" + addressRegister(reg) + "), -(" + addressRegister(reg2) + ")");
                return true;
            }
            if (isAnd && opmode == 5 && mode == 0) {
                set(out, "exg.l", dataRegister(reg2) + ", " + dataRegister(reg));
                return true;
            }
            if (isAnd && opmode == 5 && mode == 1) {
                set(out, "exg.l", addressRegister(reg2) + ", " + addressRegister(reg));
                return true;
            }
            if (isAnd && opmode == 6 && mode == 1) {
                set(out, "exg.l", dataRegister(reg2) + ", " + addressRegister(reg));
                return true;
            }
            const int size = sizeFromBits(opmode & 3);
            const char *name = isAnd ? "and" : "or";
            if (opmode < 4) {
                if (!ea(mode, reg, size, eaData, a)) return false;
                set(out, sized(name, size), a + ", " + dataRegister(reg2));
                return true;
            }
            if (!ea(mode, reg, size, eaMemoryAlterable, a)) return false;
            set(out, sized(name, size), dataRegister(reg2) + ", " + a);
            return true;
        }
        case 0x9:
        case 0xd: {
            const char *name = (op >> 12) == 0xd ? "add" : "sub";
            if (opmode == 3 || opmode == 7) {
                const int size = opmode == 3 ? 2 : 4;
                if (!ea(mode, reg, size, eaAll, a)) return false;
                set(out, sized((std::string(name) + "a").c_str(), size), a + ", " + addressRegister(reg2));
                return true;
            }
            const int size = sizeFromBits(opmode & 3);
            if (opmode >= 4 && mode <= 1) {
                const std::string mnemonic = sized((std::string(name) + "x").c_str(), size);
                if (mode == 0) set(out, mnemonic, dataRegister(reg) + ", " + dataRegister(reg2));
                else set(out, mnemonic, "-(" + addressRegister(reg) + "), -(" + addressRegister(reg2) + ")");
                return true;
            }
            if (opmode < 4) {
                if (!ea(mode, reg, size, size == 1 ? eaAll & ~eaAn : eaAll, a)) return false;
                set(out, sized(name, size), a + ", " + dataRegister(reg2));
                return true;
            }
            if (!ea(mode, reg, size, eaMemoryAlterable, a)) return false;
            set(out, sized(name, size), dataRegister(reg2) + ", " + a);
            return true;
        }
        case 0xb: {
            if (opmode == 3 || opmode == 7) {
                const int size = opmode == 3 ? 2 : 4;
                if (!ea(mode, reg, size, eaAll, a)) return false;
                set(out, sized("cmpa", size), a + ", " + addressRegister(reg2));
                return true;
            }
            const int size = sizeFromBits(opmode & 3);
            if (opmode < 4) {
                if (!ea(mode, reg, size, size == 1 ? eaAll & ~eaAn : eaAll, a)) return false;
                set(out, sized("cmp", size), a + ", " + dataRegister(reg2));
                return true;
            }
            if (mode == 1) {
                set(out, sized("cmpm", size), "(" + addressRegister(reg) + ")+, (" + addressRegister(reg2) + ")+");
                return true;
            }
            if (!ea(mode, reg, size, eaDataAlterable, a)) return false;
            set(out, sized("eor", size), dataRegister(reg2) + ", " + a);
            return true;
        }
        case 0xe: {
            static const char *const names[4][2] = {{"asr", "asl"}, {"lsr", "lsl"}, {"roxr", "roxl"}, {"ror", "rol"}};
            const bool left = op & 0x100;
            if ((op & 0xc0) == 0xc0) {
                if (op & 0x800) return false;
                if (!ea(mode, reg, 2, eaMemoryAlterable, a)) return false;
                set(out, std::string(names[(op >> 9) & 3][left]) + ".w", a);
                return true;
            }
            const int size = sizeFromBits((op >> 6) & 3);
            const std::string count =
                (op & 0x20) ? dataRegister(reg2) : "#" + hex(static_cast<uint32_t>(reg2 == 0 ? 8 : reg2));
            set(out, sized(names[(op >> 3) & 3][left], size), count + ", " + dataRegister(reg));
            return true;
        }
        default: // line A and line F
            return false;
        }
    }

    bool decodeGroup0(uint16_t op, DisassembledInstruction &out) {
        static const char *const bitNames[4] = {"btst", "bchg", "bclr", "bset"};
        const int mode = (op >> 3) & 7;
        const int reg = op & 7;
        const int reg2 = (op >> 9) & 7;
        const int type = (op >> 6) & 3;
        std::string a;
        if (op & 0x100) {
            if (mode == 1) { // MOVEP
                const std::string memory = signedHex(static_cast<int16_t>(fetch())) + "(" + addressRegister(reg) + ")";
                const char *name = (type & 1) ? "movep.l" : "movep.w";
                if (type < 2) set(out, name, memory + ", " + dataRegister(reg2));
                else set(out, name, dataRegister(reg2) + ", " + memory);
                return true;
            }
            if (!ea(mode, reg, 1, type == 0 ? eaData : eaDataAlterable, a)) return false;
            set(out, std::string(bitNames[type]) + (mode == 0 ? ".l" : ".b"), dataRegister(reg2) + ", " + a);
            return true;
        }
        if (reg2 == 4) { // static bit operation
            const uint16_t bit = fetch();
            if (!ea(mode, reg, 1, type == 0 ? eaData & ~eaImmediate : eaDataAlterable, a)) return false;
            set(out, std::string(bitNames[type]) + (mode == 0 ? ".l" : ".b"), "#" + hex(bit & 0xffu) + ", " + a);
            return true;
        }
        static const char *const names[8] = {"ori", "andi", "subi", "addi", nullptr, "eori", "cmpi", nullptr};
        if (!names[reg2] || type == 3) return false;
        if (mode == 7 && reg == 4 && (reg2 == 0 || reg2 == 1 || reg2 == 5)) {
            if (type == 2) return false;
            const int size = type == 0 ? 1 : 2;
            set(out, sized(names[reg2], size), "#" + hex(immediate(size)) + (size == 1 ? ", ccr" : ", sr"));
            return true;
        }
        const int size = sizeFromBits(type);
        const uint32_t value = immediate(size);
        if (!ea(mode, reg, size, eaDataAlterable, a)) return false;
        set(out, sized(names[reg2], size), "#" + hex(value) + ", " + a);
        return true;
    }

    bool decodeGroup4(uint16_t op, DisassembledInstruction &out) {
        const int mode = (op >> 3) & 7;
        const int reg = op & 7;
        const int reg2 = (op >> 9) & 7;
        const int sizeBits = (op >> 6) & 3;
        std::string a;
        if ((op & 0x1c0) == 0x1c0) { // LEA
            if (!ea(mode, reg, 4, eaControl, a)) return false;
            set(out, "lea.l", a + ", " + addressRegister(reg2));
            return true;
        }
        if ((op & 0x1c0) == 0x180) { // CHK.W
            if (!ea(mode, reg, 2, eaData, a)) return false;
            set(out, "chk.w", a + ", " + dataRegister(reg2));
            return true;
        }
        if (op & 0x100) return false;
        switch ((op >> 8) & 0xf) {
        case 0x0:
        case 0x2:
        case 0x4:
        case 0x6: {
            const int kind = (op >> 9) & 3;
            if (sizeBits == 3) {
                if (kind == 0) {
                    if (!ea(mode, reg, 2, eaDataAlterable, a)) return false;
                    set(out, "move.w", "sr, " + a);
                    return true;
                }
                if (kind == 1) return false; // MOVE from CCR is 68010+
                if (!ea(mode, reg, 2, eaData, a)) return false;
                set(out, "move.w", a + (kind == 2 ? ", ccr" : ", sr"));
                return true;
            }
            static const char *const names[4] = {"negx", "clr", "neg", "not"};
            const int size = sizeFromBits(sizeBits);
            if (!ea(mode, reg, size, eaDataAlterable, a)) return false;
            set(out, sized(names[kind], size), a);
            return true;
        }
        case 0x8:
            if (sizeBits == 0) {
                if (!ea(mode, reg, 1, eaDataAlterable, a)) return false;
                set(out, "nbcd.b", a);
                return true;
            }
            if (sizeBits == 1) {
                if (mode == 0) {
                    set(out, "swap", dataRegister(reg));
                    return true;
                }
                if (!ea(mode, reg, 4, eaControl, a)) return false;
                set(out, "pea.l", a);
                return true;
            }
            if (mode == 0) {
                set(out, sizeBits == 2 ? "ext.w" : "ext.l", dataRegister(reg));
                return true;
            }
            return decodeMovem(op, out);
        case 0xa:
            if (op == 0x4afc) {
                set(out, "illegal");
                return true;
            }
            if (sizeBits == 3) {
                if (!ea(mode, reg, 1, eaDataAlterable, a)) return false;
                set(out, "tas.b", a);
                return true;
            }
            {
                const int size = sizeFromBits(sizeBits);
                if (!ea(mode, reg, size, eaDataAlterable, a)) return false;
                set(out, sized("tst", size), a);
                return true;
            }
        case 0xc:
            if (sizeBits < 2) return false;
            return decodeMovem(op, out);
        case 0xe:
            break;
        default:
            return false;
        }
        if (sizeBits == 1) {
            switch (mode) {
            case 0:
            case 1:
                set(out, "trap", "#" + hex(op & 15u));
                return true;
            case 2:
                set(out, "link.w", addressRegister(reg) + ", #" + hex(fetch()));
                return true;
            case 3:
                set(out, "unlk", addressRegister(reg));
                return true;
            case 4:
                set(out, "move", addressRegister(reg) + ", usp");
                return true;
            case 5:
                set(out, "move", "usp, " + addressRegister(reg));
                return true;
            default:
                break;
            }
            switch (op) {
            case 0x4e70:
                set(out, "reset");
                return true;
            case 0x4e71:
                set(out, "nop");
                return true;
            case 0x4e72:
                set(out, "stop", "#" + hex(fetch()));
                return true;
            case 0x4e73:
                set(out, "rte");
                return true;
            case 0x4e75:
                set(out, "rts");
                return true;
            case 0x4e76:
                set(out, "trapv");
                return true;
            case 0x4e77:
                set(out, "rtr");
                return true;
            default:
                return false;
            }
        }
        if (sizeBits >= 2) {
            if (!ea(mode, reg, 4, eaControl, a)) return false;
            set(out, sizeBits == 2 ? "jsr" : "jmp", a);
            return true;
        }
        return false;
    }

    bool decodeMovem(uint16_t op, DisassembledInstruction &out) {
        const int mode = (op >> 3) & 7;
        const int reg = op & 7;
        const int size = (op & 0x40) ? 4 : 2;
        const bool toRegisters = op & 0x400;
        const uint16_t mask = fetch();
        std::string a;
        if (toRegisters) {
            if (!ea(mode, reg, size, eaControl | eaPostIncrement, a)) return false;
            set(out, sized("movem", size), a + ", " + registerList(mask, false));
            return true;
        }
        if (!ea(mode, reg, size, (eaControl & eaDataAlterable) | eaPreDecrement, a)) return false;
        set(out, sized("movem", size), registerList(mask, mode == 4) + ", " + a);
        return true;
    }

    const std::function<uint16_t(uint32_t)> &_read16;
    uint32_t _start;
    uint32_t _pc;
};

} // namespace

DisassembledInstruction disassemble(const std::function<uint16_t(uint32_t)> &read16, uint32_t address) {
    return Decoder(read16, address).run();
}

DisassembledInstruction disassemble(std::span<const uint8_t> bytes, uint32_t address) {
    const std::function<uint16_t(uint32_t)> read16 = [bytes, address](uint32_t at) -> uint16_t {
        const uint32_t offset = at - address;
        const auto byte = [&](uint32_t i) -> uint16_t { return i < bytes.size() ? bytes[i] : 0; };
        return static_cast<uint16_t>(byte(offset) << 8 | byte(offset + 1));
    };
    return disassemble(read16, address);
}

} // namespace matneo
