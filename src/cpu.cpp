#include "cpu.h"

#include <bit>

namespace matneo {

using namespace cpu;

namespace {

int countBits(uint32_t value) {
    return std::popcount(value);
}

} // namespace

// ---------------------------------------------------------------- bus access

uint8_t Cpu::read8(uint32_t address) {
    _cycles += 4;
    return _bus.read8(address);
}

uint16_t Cpu::read16(uint32_t address, bool instruction) {
    if (address & 1) throw AddressError{address, false, instruction};
    _cycles += 4;
    return _bus.read16(address);
}

uint32_t Cpu::read32(uint32_t address) {
    if (address & 1) throw AddressError{address, false, false};
    const uint32_t high = read16(address);
    return (high << 16) | read16(address + 2);
}

void Cpu::write8(uint32_t address, uint8_t value) {
    _cycles += 4;
    _bus.write8(address, value);
}

void Cpu::write16(uint32_t address, uint16_t value) {
    if (address & 1) throw AddressError{address, true, false};
    _cycles += 4;
    _bus.write16(address, value);
}

void Cpu::write32(uint32_t address, uint32_t value) {
    if (address & 1) throw AddressError{address, true, false};
    write16(address, static_cast<uint16_t>(value >> 16));
    write16(address + 2, static_cast<uint16_t>(value));
}

uint32_t Cpu::read(uint32_t address, int size) {
    if (size == Byte) return read8(address);
    if (size == Word) return read16(address);
    return read32(address);
}

void Cpu::write(uint32_t address, int size, uint32_t value) {
    if (size == Byte) write8(address, static_cast<uint8_t>(value));
    else if (size == Word) write16(address, static_cast<uint16_t>(value));
    else write32(address, value);
}

uint16_t Cpu::fetch16() {
    const uint16_t value = read16(_pc, true);
    _pc += 2;
    return value;
}

uint32_t Cpu::fetch32() {
    const uint32_t high = fetch16();
    return (high << 16) | fetch16();
}

void Cpu::push16(uint16_t value) {
    _a[7] -= 2;
    write16(_a[7], value);
}

void Cpu::push32(uint32_t value) {
    _a[7] -= 4;
    write32(_a[7], value);
}

uint16_t Cpu::pop16() {
    const uint16_t value = read16(_a[7]);
    _a[7] += 2;
    return value;
}

uint32_t Cpu::pop32() {
    const uint32_t value = read32(_a[7]);
    _a[7] += 4;
    return value;
}

// ---------------------------------------------------------- addressing modes

uint32_t Cpu::indexedAddress(uint32_t base) {
    const uint16_t extension = fetch16();
    const int reg = (extension >> 12) & 7;
    uint32_t index = (extension & 0x8000) ? _a[reg] : _d[reg];
    if (!(extension & 0x0800)) index = signExtend(index, Word);
    _cycles += 2;
    return base + index + signExtend(extension & 0xffu, Byte);
}

Cpu::Operand Cpu::resolve(int mode, int reg, int size) {
    switch (mode) {
    case 0:
        return {Operand::DataRegister, static_cast<uint32_t>(reg)};
    case 1:
        return {Operand::AddressRegister, static_cast<uint32_t>(reg)};
    case 2:
        return {Operand::Memory, _a[reg]};
    case 3: {
        const uint32_t address = _a[reg];
        _a[reg] += (size == Byte && reg == 7) ? 2 : static_cast<uint32_t>(size);
        return {Operand::Memory, address};
    }
    case 4:
        _a[reg] -= (size == Byte && reg == 7) ? 2 : static_cast<uint32_t>(size);
        _cycles += 2;
        return {Operand::Memory, _a[reg]};
    case 5:
        return {Operand::Memory, _a[reg] + signExtend(fetch16(), Word)};
    case 6:
        return {Operand::Memory, indexedAddress(_a[reg])};
    default:
        switch (reg) {
        case 0:
            return {Operand::Memory, signExtend(fetch16(), Word)};
        case 1:
            return {Operand::Memory, fetch32()};
        case 2: {
            const uint32_t base = _pc;
            return {Operand::Memory, base + signExtend(fetch16(), Word)};
        }
        case 3:
            return {Operand::Memory, indexedAddress(_pc)};
        case 4:
            if (size == Long) return {Operand::Immediate, fetch32()};
            return {Operand::Immediate, fetch16() & sizeMask(size)};
        default:
            illegal();
            throw AddressError{0, false, false}; // unreachable in practice, see execute()
        }
    }
}

uint32_t Cpu::readOperand(const Operand &operand, int size) {
    switch (operand.kind) {
    case Operand::DataRegister:
        return _d[operand.value] & sizeMask(size);
    case Operand::AddressRegister:
        return _a[operand.value] & sizeMask(size);
    case Operand::Immediate:
        return operand.value;
    default:
        return read(operand.value, size);
    }
}

void Cpu::writeOperand(const Operand &operand, int size, uint32_t value) {
    const uint32_t mask = sizeMask(size);
    switch (operand.kind) {
    case Operand::DataRegister:
        _d[operand.value] = (_d[operand.value] & ~mask) | (value & mask);
        break;
    case Operand::AddressRegister:
        _a[operand.value] = signExtend(value, size);
        break;
    case Operand::Memory:
        write(operand.value, size, value);
        break;
    default:
        break;
    }
}

// --------------------------------------------------------------------- flags

void Cpu::setSr(uint16_t value) {
    value &= srImplemented;
    const bool wasSupervisor = supervisor();
    const bool isSupervisor = value & srSupervisor;
    if (wasSupervisor != isSupervisor) {
        const uint32_t sp = _a[7];
        _a[7] = _otherStackPointer;
        _otherStackPointer = sp;
    }
    _sr = value;
}

void Cpu::setNz(uint32_t value, int size) {
    value &= sizeMask(size);
    setFlag(flagZ, value == 0);
    setFlag(flagN, value & signBit(size));
}

void Cpu::setLogicFlags(uint32_t value, int size) {
    setNz(value, size);
    _sr &= ~(flagV | flagC);
}

uint32_t Cpu::add(uint32_t a, uint32_t b, int size, bool extend) {
    const uint32_t mask = sizeMask(size);
    const uint32_t msb = signBit(size);
    a &= mask;
    b &= mask;
    const uint64_t wide = uint64_t{a} + b + ((extend && (_sr & flagX)) ? 1u : 0u);
    const uint32_t result = static_cast<uint32_t>(wide) & mask;
    const bool carry = wide > mask;
    setFlag(flagC, carry);
    setFlag(flagX, carry);
    setFlag(flagV, ((a ^ result) & (b ^ result) & msb) != 0);
    setFlag(flagN, result & msb);
    if (extend) {
        if (result) _sr &= ~flagZ;
    }
    else {
        setFlag(flagZ, result == 0);
    }
    return result;
}

uint32_t Cpu::sub(uint32_t a, uint32_t b, int size, bool extend, bool setX) {
    // a - b
    const uint32_t mask = sizeMask(size);
    const uint32_t msb = signBit(size);
    a &= mask;
    b &= mask;
    const uint64_t subtrahend = uint64_t{b} + ((extend && (_sr & flagX)) ? 1u : 0u);
    const uint32_t result = static_cast<uint32_t>(uint64_t{a} - subtrahend) & mask;
    const bool borrow = subtrahend > a;
    setFlag(flagC, borrow);
    if (setX) setFlag(flagX, borrow);
    setFlag(flagV, ((a ^ b) & (a ^ result) & msb) != 0);
    setFlag(flagN, result & msb);
    if (extend) {
        if (result) _sr &= ~flagZ;
    }
    else {
        setFlag(flagZ, result == 0);
    }
    return result;
}

// BCD arithmetic including the undocumented V and N flags, after Flamewing's
// "68000 undocumented behaviour" notes (also used by the test generator).
uint8_t Cpu::addBcd(uint8_t a, uint8_t b) {
    const unsigned sum = unsigned{a} + b + ((_sr & flagX) ? 1u : 0u);
    const unsigned binaryCarries = ((a & b) | (~sum & a) | (~sum & b)) & 0x88u;
    const unsigned decimalCarries = (((sum + 0x66u) ^ sum) & 0x110u) >> 1;
    const unsigned carries = binaryCarries | decimalCarries;
    const unsigned correction = carries - (carries >> 2);
    const unsigned result = sum + correction;
    const bool carry = ((binaryCarries | (sum & ~result)) >> 7) & 1u;
    setFlag(flagC, carry);
    setFlag(flagX, carry);
    setFlag(flagV, ((~sum & result) >> 7) & 1u);
    if (result & 0xffu) _sr &= ~flagZ;
    setFlag(flagN, result & 0x80u);
    return static_cast<uint8_t>(result);
}

uint8_t Cpu::subBcd(uint8_t a, uint8_t b) {
    // a - b - X
    const unsigned difference = unsigned{a} - b - ((_sr & flagX) ? 1u : 0u);
    const unsigned borrows = ((~unsigned{a} & b) | (difference & ~unsigned{a}) | (difference & b)) & 0x88u;
    const unsigned correction = borrows - (borrows >> 2);
    const unsigned result = difference - correction;
    const bool carry = ((borrows | (~difference & result)) >> 7) & 1u;
    setFlag(flagC, carry);
    setFlag(flagX, carry);
    setFlag(flagV, ((difference & ~result) >> 7) & 1u);
    if (result & 0xffu) _sr &= ~flagZ;
    setFlag(flagN, result & 0x80u);
    return static_cast<uint8_t>(result);
}

// type: 0 AS, 1 LS, 2 ROX, 3 RO
uint32_t Cpu::shift(int type, bool left, uint32_t value, int count, int size) {
    const uint32_t mask = sizeMask(size);
    const uint32_t msb = signBit(size);
    const int bits = size * 8;
    value &= mask;
    bool carry = false;
    bool overflow = false;
    switch (type) {
    case 0: // ASL / ASR
        if (left) {
            for (int i = 0; i < count; ++i) {
                carry = value & msb;
                const uint32_t next = (value << 1) & mask;
                if ((next ^ value) & msb) overflow = true;
                value = next;
            }
        }
        else {
            for (int i = 0; i < count; ++i) {
                carry = value & 1;
                value = (value >> 1) | (value & msb);
            }
            // SingleStepTests: C and X are clear when the count exceeds the
            // operand size (the last bit shifted out is the sign otherwise).
            if (count > bits) carry = false;
        }
        if (count) setFlag(flagX, carry);
        break;
    case 1: // LSL / LSR
        for (int i = 0; i < count; ++i) {
            if (left) {
                carry = value & msb;
                value = (value << 1) & mask;
            }
            else {
                carry = value & 1;
                value >>= 1;
            }
        }
        if (count) setFlag(flagX, carry);
        break;
    case 2: { // ROXL / ROXR
        bool x = _sr & flagX;
        for (int i = 0; i < count; ++i) {
            if (left) {
                const bool out = value & msb;
                value = ((value << 1) | (x ? 1u : 0u)) & mask;
                x = out;
            }
            else {
                const bool out = value & 1;
                value = (value >> 1) | (x ? msb : 0u);
                x = out;
            }
        }
        setFlag(flagX, x);
        carry = x;
        break;
    }
    default: // ROL / ROR
        for (int i = 0; i < count; ++i) {
            if (left) {
                carry = value & msb;
                value = ((value << 1) | (carry ? 1u : 0u)) & mask;
            }
            else {
                carry = value & 1;
                value = (value >> 1) | (carry ? msb : 0u);
            }
        }
        break;
    }
    setFlag(flagC, carry);
    setFlag(flagV, overflow);
    setNz(value, size);
    _cycles += 2 * count;
    return value;
}

// --------------------------------------------------------------- exceptions

void Cpu::exception(int vector, uint32_t returnPc) {
    const uint16_t oldSr = _sr;
    setSr(static_cast<uint16_t>((_sr | srSupervisor) & ~srTrace));
    _traceAfter = false;
    push32(returnPc);
    push16(oldSr);
    _pc = read32(static_cast<uint32_t>(vector) * 4);
    _cycles += 10; // internal time and the two prefetch words at the handler
}

void Cpu::addressErrorException(const AddressError &error) {
    if (_processingGroup0) {
        _runState = CpuRunState::Halted;
        return;
    }
    _processingGroup0 = true;
    const uint16_t oldSr = _sr;
    setSr(static_cast<uint16_t>((_sr | srSupervisor) & ~srTrace));
    _traceAfter = false;
    const uint16_t functionCode = static_cast<uint16_t>((oldSr & srSupervisor ? 4 : 0) | (error.instruction ? 2 : 1));
    const uint16_t accessInfo =
        static_cast<uint16_t>((_opcode & 0xffe0u) | (error.write ? 0 : 0x10) | (error.instruction ? 0x08 : 0) |
                              functionCode);
    // The pushed PC follows the prefetch queue: two bytes before the next
    // word to fetch for a data access; for a jump to an odd address the
    // queue was being refilled from target - 4.
    const uint32_t pushedPc = error.instruction ? error.address - 4 : _pc + static_cast<uint32_t>(error.pcOffset);
    try {
        push32(pushedPc);
        push16(oldSr);
        push16(_opcode);
        push32(error.address);
        push16(accessInfo);
        _pc = read32(vectorAddressError * 4);
    }
    catch (const AddressError &) {
        _runState = CpuRunState::Halted;
    }
    _processingGroup0 = false;
    _cycles += 10;
}

bool Cpu::takeInterrupt() {
    const int mask = (_sr >> 8) & 7;
    const bool nmi = _nmiPending;
    if (!nmi && (_interruptLevel <= mask || _interruptLevel == 0)) return false;
    const int level = nmi ? 7 : _interruptLevel;
    _nmiPending = false;
    _runState = CpuRunState::Running;
    const uint16_t oldSr = _sr;
    setSr(static_cast<uint16_t>(((_sr | srSupervisor) & ~srTrace & ~srInterruptMask) | (level << 8)));
    push32(_pc);
    push16(oldSr);
    const int vector = _bus.interruptVector(level);
    _pc = read32(static_cast<uint32_t>(vector) * 4);
    _cycles += 44 - 7 * 4; // 44 cycles in total, the bus accesses counted above
    return true;
}

void Cpu::setInterruptLevel(int level) {
    level &= 7;
    if (level == 7 && _interruptLevel != 7) _nmiPending = true;
    _interruptLevel = level;
}

// ------------------------------------------------------------------- control

void Cpu::reset() {
    _sr = 0x2700;
    _runState = CpuRunState::Running;
    _nmiPending = false;
    _traceAfter = false;
    _cycles = 0;
    _a[7] = _bus.read16(0) << 16 | _bus.read16(2);
    _pc = _bus.read16(4) << 16 | _bus.read16(6);
}

CpuRegisters Cpu::registers() const {
    CpuRegisters registers;
    registers.d = _d;
    registers.a = _a;
    registers.pc = _pc;
    registers.sr = _sr;
    if (supervisor()) {
        registers.ssp = _a[7];
        registers.usp = _otherStackPointer;
    }
    else {
        registers.usp = _a[7];
        registers.ssp = _otherStackPointer;
    }
    return registers;
}

void Cpu::setRegisters(const CpuRegisters &registers) {
    _d = registers.d;
    _a = registers.a;
    _pc = registers.pc;
    _sr = registers.sr & srImplemented;
    if (supervisor()) {
        _a[7] = registers.ssp;
        _otherStackPointer = registers.usp;
    }
    else {
        _a[7] = registers.usp;
        _otherStackPointer = registers.ssp;
    }
    _runState = CpuRunState::Running;
}

int Cpu::step() {
    _cycles = 0;
    if (_runState == CpuRunState::Halted) return 4;
    try {
        if (takeInterrupt()) return _cycles;
        if (_runState == CpuRunState::Stopped) return 4;
        const bool trace = _sr & srTrace;
        _instructionPc = _pc;
        _opcode = fetch16();
        execute(_opcode);
        ++_instructionCount;
        if (trace && _runState == CpuRunState::Running) exception(vectorTrace, _pc);
    }
    catch (const AddressError &error) {
        addressErrorException(error);
    }
    return _cycles;
}

// --------------------------------------------------------------- instructions

void Cpu::execute(uint16_t opcode) {
    switch (opcode >> 12) {
    case 0x0:
        executeGroup0(opcode);
        break;
    case 0x1:
    case 0x2:
    case 0x3:
        executeMove(opcode);
        break;
    case 0x4:
        executeGroup4(opcode);
        break;
    case 0x5:
        executeGroup5(opcode);
        break;
    case 0x6:
        executeBranch(opcode);
        break;
    case 0x7:
        if (opcode & 0x0100) {
            illegal();
            break;
        }
        _d[(opcode >> 9) & 7] = signExtend(opcode & 0xffu, Byte);
        setLogicFlags(opcode & 0xffu, Byte);
        break;
    case 0x8:
        executeOrDiv(opcode);
        break;
    case 0x9:
        executeAddSub(opcode, false);
        break;
    case 0xa:
        exception(vectorLineA, _instructionPc);
        break;
    case 0xb:
        executeCmpEor(opcode);
        break;
    case 0xc:
        executeAndMul(opcode);
        break;
    case 0xd:
        executeAddSub(opcode, true);
        break;
    case 0xe:
        executeShift(opcode);
        break;
    default:
        exception(vectorLineF, _instructionPc);
        break;
    }
}

namespace {

// Valid effective address classes (mode 7 split by register).
bool isDataAlterable(int mode, int reg) {
    return mode != 1 && (mode != 7 || reg < 2);
}

bool isMemoryAlterable(int mode, int reg) {
    return mode >= 2 && (mode != 7 || reg < 2);
}

bool isData(int mode, int reg) {
    return mode != 1 && (mode != 7 || reg <= 4);
}

bool isAny(int mode, int reg) {
    return mode != 7 || reg <= 4;
}

bool isControl(int mode, int reg) {
    return mode == 2 || mode == 5 || mode == 6 || (mode == 7 && reg <= 3);
}

constexpr int sizeFromBits(int bits) {
    return bits == 0 ? Byte : bits == 1 ? Word : Long;
}

} // namespace

void Cpu::executeBitOperation(uint16_t opcode, int bitNumber) {
    const int mode = (opcode >> 3) & 7;
    const int reg = opcode & 7;
    const int type = (opcode >> 6) & 3; // BTST BCHG BCLR BSET
    if (mode == 1 || (type != 0 && !isDataAlterable(mode, reg)) || !isAny(mode, reg)) {
        illegal();
        return;
    }
    // Static BTST does not allow an immediate destination.
    if (type == 0 && mode == 7 && reg == 4 && !(opcode & 0x0100)) {
        illegal();
        return;
    }
    if (mode == 0) {
        const uint32_t bit = 1u << (bitNumber & 31);
        uint32_t &value = _d[reg];
        setFlag(flagZ, !(value & bit));
        if (type == 1) value ^= bit;
        else if (type == 2) value &= ~bit;
        else if (type == 3) value |= bit;
        _cycles += type == 0 ? 2 : ((bitNumber & 31) >= 16 ? 4 : 2) + (type == 2 ? 2 : 0);
        return;
    }
    const Operand operand = resolve(mode, reg, Byte);
    const uint8_t bit = static_cast<uint8_t>(1u << (bitNumber & 7));
    uint8_t value = static_cast<uint8_t>(readOperand(operand, Byte));
    setFlag(flagZ, !(value & bit));
    if (type == 0) {
        if (operand.kind == Operand::Immediate) _cycles += 2; // BTST Dn,#imm takes 10
        return;
    }
    if (type == 1) value ^= bit;
    else if (type == 2) value &= static_cast<uint8_t>(~bit);
    else value |= bit;
    writeOperand(operand, Byte, value);
}

void Cpu::executeGroup0(uint16_t opcode) {
    const int mode = (opcode >> 3) & 7;
    const int reg = opcode & 7;
    if (opcode & 0x0100) {
        if (mode == 1) { // MOVEP
            const int dataReg = (opcode >> 9) & 7;
            const uint32_t address = _a[reg] + signExtend(fetch16(), Word);
            const int opmode = (opcode >> 6) & 3;
            if (opmode == 0 || opmode == 1) {
                const int bytes = opmode == 0 ? 2 : 4;
                uint32_t value = 0;
                for (int i = 0; i < bytes; ++i) value = (value << 8) | read8(address + 2 * i);
                if (bytes == 2) _d[dataReg] = (_d[dataReg] & 0xffff0000u) | value;
                else _d[dataReg] = value;
            }
            else {
                const int bytes = opmode == 2 ? 2 : 4;
                const uint32_t value = _d[dataReg];
                for (int i = 0; i < bytes; ++i) {
                    write8(address + 2 * i, static_cast<uint8_t>(value >> (8 * (bytes - 1 - i))));
                }
            }
            return;
        }
        executeBitOperation(opcode, static_cast<int>(_d[(opcode >> 9) & 7]));
        return;
    }
    const int kind = (opcode >> 9) & 7;
    if (kind == 4) { // static bit operation
        const int bitNumber = fetch16() & 0xff;
        executeBitOperation(opcode, bitNumber);
        return;
    }
    const int sizeBits = (opcode >> 6) & 3;
    // ORI/ANDI/EORI to CCR and SR
    if ((kind == 0 || kind == 1 || kind == 5) && mode == 7 && reg == 4 && sizeBits < 2) {
        const uint16_t immediate = fetch16();
        if (sizeBits == 1 && !supervisor()) {
            privilegeViolation();
            return;
        }
        uint16_t current = sizeBits == 0 ? (_sr & 0xffu) : _sr;
        if (kind == 0) current |= immediate;
        else if (kind == 1) current &= immediate;
        else current ^= immediate;
        if (sizeBits == 0) setCcr(static_cast<uint8_t>(current));
        else setSr(current);
        _cycles += 12;
        return;
    }
    if (sizeBits == 3 || kind == 7 || !isDataAlterable(mode, reg) || !isAny(mode, reg)) {
        // CMPI allows PC relative on later CPUs, not on the 68000.
        illegal();
        return;
    }
    const int size = sizeFromBits(sizeBits);
    const uint32_t immediate = size == Long ? fetch32() : (fetch16() & sizeMask(size));
    const Operand operand = resolve(mode, reg, size);
    const uint32_t value = readOperand(operand, size);
    uint32_t result = 0;
    switch (kind) {
    case 0:
        result = value | immediate;
        setLogicFlags(result, size);
        break;
    case 1:
        result = value & immediate;
        setLogicFlags(result, size);
        break;
    case 2:
        result = sub(value, immediate, size, false);
        break;
    case 3:
        result = add(value, immediate, size, false);
        break;
    case 5:
        result = value ^ immediate;
        setLogicFlags(result, size);
        break;
    default: // 6: CMPI
        sub(value, immediate, size, false, false);
        if (size == Long && mode == 0) _cycles += 2;
        return;
    }
    if (size == Long && mode == 0) _cycles += 4;
    writeOperand(operand, size, result);
}

void Cpu::executeMove(uint16_t opcode) {
    const int size = (opcode >> 12) == 1 ? Byte : (opcode >> 12) == 3 ? Word : Long;
    const int sourceMode = (opcode >> 3) & 7;
    const int sourceReg = opcode & 7;
    const int destMode = (opcode >> 6) & 7;
    const int destReg = (opcode >> 9) & 7;
    if (!isAny(sourceMode, sourceReg) || (size == Byte && (sourceMode == 1 || destMode == 1))) {
        illegal();
        return;
    }
    if (destMode == 1) { // MOVEA
        const Operand source = resolve(sourceMode, sourceReg, size);
        _a[destReg] = signExtend(readOperand(source, size), size);
        return;
    }
    if (!isDataAlterable(destMode, destReg)) {
        illegal();
        return;
    }
    const Operand source = resolve(sourceMode, sourceReg, size);
    const uint32_t value = readOperand(source, size);
    if (destMode == 4) _cycles -= 2; // -(An) destination has no extra time
    const Operand dest = resolve(destMode, destReg, size);
    setLogicFlags(value, size);
    if (dest.kind == Operand::Memory && (dest.value & 1) && size != Byte) {
        // Address error on the write. The 68000 has not yet incremented
        // (An)+; for -(An) it has already prefetched the next word, and a
        // long write starts with the low word at An - 2.
        AddressError error{dest.value, true, false};
        if (destMode == 3) _a[destReg] -= static_cast<uint32_t>(size);
        else if (destMode == 4) {
            error.pcOffset = 0;
            _cycles += 4; // the prefetch before the write
            if (size == Long) {
                _a[destReg] += 2;
                error.address += 2;
            }
        }
        else if (destMode == 7 && destReg == 1 && source.kind == Operand::Memory) {
            error.pcOffset = -4;
            _cycles -= 4; // the second address word is not fetched yet
        }
        throw error;
    }
    writeOperand(dest, size, value);
}

void Cpu::executeMovem(uint16_t opcode) {
    const int mode = (opcode >> 3) & 7;
    const int reg = opcode & 7;
    const int size = (opcode & 0x40) ? Long : Word;
    const bool toRegisters = opcode & 0x0400;
    if (toRegisters ? !(isControl(mode, reg) || mode == 3) : !(mode == 4 || (isControl(mode, reg) && mode != 7) ||
                                                              (mode == 7 && reg < 2))) {
        illegal();
        return;
    }
    const uint16_t mask = fetch16();
    if (toRegisters) {
        uint32_t address = 0;
        if (mode == 3) {
            address = _a[reg];
        }
        else {
            address = resolve(mode, reg, size).value;
        }
        if ((address & 1) && mode == 3) _a[reg] = address + 2; // as seen at the address error
        for (int i = 0; i < 16; ++i) {
            if (!(mask & (1 << i))) continue;
            const uint32_t value = signExtend(read(address, size), size);
            if (i < 8) _d[i] = value;
            else _a[i - 8] = value;
            address += static_cast<uint32_t>(size);
        }
        read16(address); // the 68000 reads one extra word
        if (mode == 3) _a[reg] = address;
        _cycles += 4 - 4;
        return;
    }
    if (mode == 4) {
        uint32_t address = _a[reg];
        // A long predecrement store writes the low word first.
        if ((address & 1) && mask) throw AddressError{address - 2, true, false};
        for (int i = 0; i < 16; ++i) {
            if (!(mask & (1 << i))) continue;
            const int r = 15 - i;
            address -= static_cast<uint32_t>(size);
            const uint32_t value = r < 8 ? _d[r] : _a[r - 8];
            write(address, size, value);
        }
        _a[reg] = address;
        return;
    }
    uint32_t address = resolve(mode, reg, size).value;
    for (int i = 0; i < 16; ++i) {
        if (!(mask & (1 << i))) continue;
        const uint32_t value = i < 8 ? _d[i] : _a[i - 8];
        write(address, size, value);
        address += static_cast<uint32_t>(size);
    }
}

void Cpu::executeGroup4(uint16_t opcode) {
    const int mode = (opcode >> 3) & 7;
    const int reg = opcode & 7;
    const int sizeBits = (opcode >> 6) & 3;

    if ((opcode & 0xf1c0) == 0x41c0) { // LEA
        if (!isControl(mode, reg)) {
            illegal();
            return;
        }
        _a[(opcode >> 9) & 7] = resolve(mode, reg, Long).value;
        if (mode == 6 || (mode == 7 && reg == 3)) _cycles += 2; // index modes take 12
        return;
    }
    if ((opcode & 0xf1c0) == 0x4180) { // CHK.W
        if (!isData(mode, reg)) {
            illegal();
            return;
        }
        const Operand operand = resolve(mode, reg, Word);
        const int16_t bound = static_cast<int16_t>(readOperand(operand, Word));
        const int16_t value = static_cast<int16_t>(_d[(opcode >> 9) & 7]);
        _sr &= ~(flagZ | flagV | flagC);
        setFlag(flagZ, value == 0);
        _cycles += 6;
        // The upper bound is checked first (38 + ea cycles), then the sign
        // (40 + ea). N follows the sign of Dn either way.
        if (value > bound) {
            _cycles -= 2;
            setFlag(flagN, value < 0);
            exception(vectorChk, _pc);
        }
        else if (value < 0) {
            _sr |= flagN;
            exception(vectorChk, _pc);
        }
        return;
    }
    if ((opcode & 0x0100) != 0) {
        illegal();
        return;
    }

    switch ((opcode >> 8) & 0xf) {
    case 0x0: // NEGX, MOVE from SR
        if (sizeBits == 3) {
            if (!isDataAlterable(mode, reg)) {
                illegal();
                return;
            }
            const Operand operand = resolve(mode, reg, Word);
            if (operand.kind == Operand::Memory) readOperand(operand, Word);
            else _cycles += 2;
            writeOperand(operand, Word, _sr);
            return;
        }
        [[fallthrough]];
    case 0x2: // CLR
    case 0x4: // NEG, MOVE to CCR
    case 0x6: // NOT, MOVE to SR
    {
        const int kind = (opcode >> 9) & 3;
        if (sizeBits == 3) {
            if (kind == 1) {
                illegal(); // MOVE from CCR is 68010+
                return;
            }
            if (!isData(mode, reg)) {
                illegal();
                return;
            }
            if (kind == 3 && !supervisor()) {
                privilegeViolation();
                return;
            }
            const Operand operand = resolve(mode, reg, Word);
            const uint16_t value = static_cast<uint16_t>(readOperand(operand, Word));
            if (kind == 2) setCcr(static_cast<uint8_t>(value));
            else setSr(value);
            _cycles += 8;
            return;
        }
        if (!isDataAlterable(mode, reg)) {
            illegal();
            return;
        }
        const int size = sizeFromBits(sizeBits);
        const Operand operand = resolve(mode, reg, size);
        const uint32_t value = readOperand(operand, size);
        uint32_t result = 0;
        if (kind == 0) result = sub(0, value, size, true);
        else if (kind == 1) {
            result = 0;
            _sr = static_cast<uint16_t>((_sr & ~(flagN | flagV | flagC)) | flagZ);
        }
        else if (kind == 2) result = sub(0, value, size, false);
        else {
            result = ~value;
            setLogicFlags(result, size);
        }
        if (size == Long && mode == 0) _cycles += 2;
        writeOperand(operand, size, result);
        return;
    }
    case 0x8:
        switch (sizeBits) {
        case 0: { // NBCD
            if (!isDataAlterable(mode, reg)) {
                illegal();
                return;
            }
            const Operand operand = resolve(mode, reg, Byte);
            const uint8_t value = static_cast<uint8_t>(readOperand(operand, Byte));
            if (mode == 0) _cycles += 2;
            writeOperand(operand, Byte, subBcd(0, value));
            return;
        }
        case 1:
            if (mode == 0) { // SWAP
                const uint32_t value = (_d[reg] >> 16) | (_d[reg] << 16);
                _d[reg] = value;
                setLogicFlags(value, Long);
                return;
            }
            if (!isControl(mode, reg)) { // PEA
                illegal();
                return;
            }
            {
                const uint32_t address = resolve(mode, reg, Long).value;
                if (mode == 6 || (mode == 7 && reg == 3)) _cycles += 2; // index modes take 20
                push32(address);
            }
            return;
        default:
            if (mode == 0) { // EXT
                if (sizeBits == 2) {
                    _d[reg] = (_d[reg] & 0xffff0000u) | (signExtend(_d[reg], Byte) & 0xffffu);
                    setLogicFlags(_d[reg], Word);
                }
                else {
                    _d[reg] = signExtend(_d[reg], Word);
                    setLogicFlags(_d[reg], Long);
                }
                return;
            }
            executeMovem(opcode);
            return;
        }
    case 0xa:
        if (opcode == 0x4afc) {
            illegal();
            return;
        }
        if (sizeBits == 3) { // TAS
            if (!isDataAlterable(mode, reg)) {
                illegal();
                return;
            }
            const Operand operand = resolve(mode, reg, Byte);
            const uint32_t value = readOperand(operand, Byte);
            setLogicFlags(value, Byte);
            if (operand.kind == Operand::Memory) _cycles += 2;
            writeOperand(operand, Byte, value | 0x80u);
            return;
        }
        { // TST
            if (!isDataAlterable(mode, reg)) {
                illegal();
                return;
            }
            const int size = sizeFromBits(sizeBits);
            const Operand operand = resolve(mode, reg, size);
            setLogicFlags(readOperand(operand, size), size);
        }
        return;
    case 0xc:
        if (sizeBits >= 2) {
            executeMovem(opcode);
            return;
        }
        illegal();
        return;
    case 0xe:
        break;
    default:
        illegal();
        return;
    }

    // 0x4exx
    if (sizeBits == 1) {
        switch ((opcode >> 3) & 7) {
        case 0:
        case 1: // TRAP
            exception(vectorTrap0 + (opcode & 15), _pc);
            return;
        case 2: { // LINK
            const int16_t displacement = static_cast<int16_t>(fetch16());
            push32(reg == 7 ? _a[7] - 4 : _a[reg]); // LINK A7 stores the decremented A7
            _a[reg] = _a[7];
            _a[7] += static_cast<uint32_t>(static_cast<int32_t>(displacement));
            return;
        }
        case 3: // UNLK
            _a[7] = _a[reg];
            _a[reg] = pop32();
            return;
        case 4: // MOVE An,USP
            if (!supervisor()) {
                privilegeViolation();
                return;
            }
            _otherStackPointer = _a[reg];
            return;
        case 5: // MOVE USP,An
            if (!supervisor()) {
                privilegeViolation();
                return;
            }
            _a[reg] = _otherStackPointer;
            return;
        default:
            break;
        }
        switch (opcode) {
        case 0x4e70: // RESET
            if (!supervisor()) {
                privilegeViolation();
                return;
            }
            _bus.resetDevices();
            _cycles += 128;
            return;
        case 0x4e71: // NOP
            return;
        case 0x4e72: { // STOP
            if (!supervisor()) {
                privilegeViolation();
                return;
            }
            const uint16_t value = fetch16();
            setSr(value);
            _runState = CpuRunState::Stopped;
            return;
        }
        case 0x4e73: { // RTE
            if (!supervisor()) {
                privilegeViolation();
                return;
            }
            const uint16_t newSr = pop16();
            const uint32_t newPc = pop32();
            setSr(newSr);
            _pc = newPc;
            if (_pc & 1) throw AddressError{_pc, false, true};
            _cycles += 4;
            return;
        }
        case 0x4e75: // RTS
            _pc = pop32();
            if (_pc & 1) throw AddressError{_pc, false, true};
            _cycles += 4;
            return;
        case 0x4e76: // TRAPV
            if (_sr & flagV) exception(vectorTrapv, _pc);
            return;
        case 0x4e77: { // RTR
            const uint16_t ccr = pop16();
            setCcr(static_cast<uint8_t>(ccr));
            _pc = pop32();
            if (_pc & 1) throw AddressError{_pc, false, true};
            _cycles += 4;
            return;
        }
        default:
            illegal();
            return;
        }
    }
    if (sizeBits >= 2) { // JSR / JMP
        if (!isControl(mode, reg)) {
            illegal();
            return;
        }
        const int start = _cycles;
        const uint32_t target = resolve(mode, reg, Long).value;
        // Total times from the 68000 manual (JMP; JSR is 8 more).
        static constexpr int jmpCycles[] = {8, 10, 14, 10, 12, 10, 14};
        const int index = mode == 7 ? 3 + reg : mode - 2 - (mode > 2 ? 2 : 0);
        if (target & 1) {
            _cycles = start + jmpCycles[index] - 8;
            throw AddressError{target, false, true};
        }
        if (sizeBits == 2) push32(_pc);
        _pc = target;
        _cycles = start - 4 + jmpCycles[index] + (sizeBits == 2 ? 8 : 0);
        return;
    }
    illegal();
}

void Cpu::executeGroup5(uint16_t opcode) {
    const int mode = (opcode >> 3) & 7;
    const int reg = opcode & 7;
    const int sizeBits = (opcode >> 6) & 3;
    if (sizeBits == 3) {
        const int condition = (opcode >> 8) & 15;
        if (mode == 1) { // DBcc
            const uint32_t base = _pc;
            const int16_t displacement = static_cast<int16_t>(fetch16());
            if (testCondition(condition, _sr)) {
                _cycles += 4;
                return;
            }
            const uint16_t counter = static_cast<uint16_t>(_d[reg] - 1);
            _d[reg] = (_d[reg] & 0xffff0000u) | counter;
            if (counter == 0xffff) {
                _cycles += 6;
                return;
            }
            const uint32_t target = base + static_cast<uint32_t>(static_cast<int32_t>(displacement));
            if (target & 1) {
                _cycles -= 2;
                throw AddressError{target, false, true};
            }
            _pc = target;
            _cycles += 2;
            return;
        }
        if (!isDataAlterable(mode, reg)) {
            illegal();
            return;
        }
        const Operand operand = resolve(mode, reg, Byte);
        const bool result = testCondition(condition, _sr);
        if (operand.kind == Operand::Memory) readOperand(operand, Byte);
        else if (result) _cycles += 2;
        writeOperand(operand, Byte, result ? 0xffu : 0u);
        return;
    }
    if (!isAny(mode, reg) || (mode == 7 && reg > 1) || (mode == 1 && sizeBits == 0)) {
        illegal();
        return;
    }
    int quick = (opcode >> 9) & 7;
    if (quick == 0) quick = 8;
    const bool isSub = opcode & 0x0100;
    if (mode == 1) { // ADDQ/SUBQ to An: whole register, no flags
        _a[reg] += isSub ? static_cast<uint32_t>(-quick) : static_cast<uint32_t>(quick);
        _cycles += sizeBits == 2 ? 2 : 4; // SingleStepTests: .l 6, .w 8
        return;
    }
    const int size = sizeFromBits(sizeBits);
    const Operand operand = resolve(mode, reg, size);
    const uint32_t value = readOperand(operand, size);
    const uint32_t result = isSub ? sub(value, static_cast<uint32_t>(quick), size, false)
                                  : add(value, static_cast<uint32_t>(quick), size, false);
    if (size == Long && mode == 0) _cycles += 4;
    writeOperand(operand, size, result);
}

void Cpu::executeBranch(uint16_t opcode) {
    const int condition = (opcode >> 8) & 15;
    const uint32_t base = _pc;
    int32_t displacement = static_cast<int8_t>(opcode & 0xff);
    if (displacement == 0) displacement = static_cast<int16_t>(fetch16());
    const uint32_t target = base + static_cast<uint32_t>(displacement);
    if (condition == 1) { // BSR
        push32(_pc);
        if ((target & 1) && (opcode & 0xff)) _cycles += 2;
    }
    else if (!testCondition(condition, _sr)) {
        _cycles += 4; // 8 (.b) or 12 (.w) in total
        return;
    }
    if (target & 1) {
        if (condition != 1 || (opcode & 0xff) == 0) _cycles += (opcode & 0xff) ? 2 : -2;
        throw AddressError{target, false, true};
    }
    _pc = target;
    // Taken: 10 cycles (BSR 18) for both displacement sizes.
    _cycles += (opcode & 0xff) ? 6 : 2;
}

namespace {

// Exact DIVU/DIVS times (internal cycles after the operand is read), from
// Jorge Cwik's analysis of the 68000 division microcode.
int divuCycles(uint32_t dividend, uint16_t divisor) {
    if ((dividend >> 16) >= divisor) return 10;
    int cycles = 38;
    const uint32_t shiftedDivisor = uint32_t{divisor} << 16;
    for (int i = 0; i < 15; ++i) {
        const bool topBit = dividend & 0x80000000u;
        dividend <<= 1;
        if (topBit) {
            dividend -= shiftedDivisor;
        }
        else {
            cycles += 2;
            if (dividend >= shiftedDivisor) {
                dividend -= shiftedDivisor;
                --cycles;
            }
        }
    }
    return cycles * 2;
}

int divsCycles(int32_t dividend, int16_t divisor) {
    int cycles = 6;
    if (dividend < 0) ++cycles;
    const uint32_t absDividend = dividend < 0 ? 0u - static_cast<uint32_t>(dividend) : static_cast<uint32_t>(dividend);
    const uint32_t absDivisor = divisor < 0 ? static_cast<uint32_t>(-int32_t{divisor}) : static_cast<uint32_t>(divisor);
    // SingleStepTests: a quotient that does not fit 16 signed bits takes the
    // short overflow time too, not only the early (|dividend| >> 16) check.
    const int64_t quotient64 = int64_t{dividend} / divisor;
    if ((absDividend >> 16) >= absDivisor || quotient64 < -32768 || quotient64 > 32767) return (cycles + 2) * 2;
    cycles += 55;
    if (divisor >= 0) cycles += dividend >= 0 ? -1 : 1;
    uint32_t quotient = absDividend / absDivisor;
    for (int i = 0; i < 15; ++i) {
        if (!(quotient & 0x8000u)) ++cycles;
        quotient <<= 1;
    }
    return cycles * 2;
}

} // namespace

void Cpu::divide(uint16_t opcode, bool isSigned) {
    const int mode = (opcode >> 3) & 7;
    const int reg = opcode & 7;
    if (!isData(mode, reg)) {
        illegal();
        return;
    }
    const int dataReg = (opcode >> 9) & 7;
    const Operand operand = resolve(mode, reg, Word);
    const uint32_t divisor = readOperand(operand, Word);
    if (divisor == 0) {
        _sr &= ~(flagN | flagZ | flagV | flagC);
        _cycles += 4;
        exception(vectorZeroDivide, _pc);
        return;
    }
    const uint32_t dividend = _d[dataReg];
    if (isSigned) {
        const int64_t quotient = int64_t{static_cast<int32_t>(dividend)} / static_cast<int16_t>(divisor);
        const int64_t remainder = int64_t{static_cast<int32_t>(dividend)} % static_cast<int16_t>(divisor);
        _cycles += divsCycles(static_cast<int32_t>(dividend), static_cast<int16_t>(divisor)) - 4; // the count includes the opcode fetch
        if (quotient < -32768 || quotient > 32767) {
            _sr = static_cast<uint16_t>((_sr & ~flagC) | flagV);
            return;
        }
        _d[dataReg] = (static_cast<uint32_t>(remainder) << 16) | (static_cast<uint32_t>(quotient) & 0xffffu);
        setLogicFlags(static_cast<uint32_t>(quotient), Word);
        return;
    }
    const uint32_t quotient = dividend / divisor;
    const uint32_t remainder = dividend % divisor;
    _cycles += divuCycles(dividend, static_cast<uint16_t>(divisor)) - 4;
    if (quotient > 0xffff) {
        _sr = static_cast<uint16_t>((_sr & ~flagC) | flagV);
        return;
    }
    _d[dataReg] = (remainder << 16) | quotient;
    setLogicFlags(quotient, Word);
}

void Cpu::multiply(uint16_t opcode, bool isSigned) {
    const int mode = (opcode >> 3) & 7;
    const int reg = opcode & 7;
    if (!isData(mode, reg)) {
        illegal();
        return;
    }
    const int dataReg = (opcode >> 9) & 7;
    const Operand operand = resolve(mode, reg, Word);
    const uint32_t source = readOperand(operand, Word);
    uint32_t result = 0;
    if (isSigned) {
        result = static_cast<uint32_t>(int32_t{static_cast<int16_t>(source)} *
                                       int32_t{static_cast<int16_t>(_d[dataReg])});
        _cycles += 34 + 2 * countBits((source ^ (source << 1)) & 0xffffu);
    }
    else {
        result = source * (_d[dataReg] & 0xffffu);
        _cycles += 34 + 2 * countBits(source);
    }
    _d[dataReg] = result;
    setLogicFlags(result, Long);
}

void Cpu::executeOrDiv(uint16_t opcode) {
    const int opmode = (opcode >> 6) & 7;
    if (opmode == 3) {
        divide(opcode, false);
        return;
    }
    if (opmode == 7) {
        divide(opcode, true);
        return;
    }
    const int mode = (opcode >> 3) & 7;
    const int reg = opcode & 7;
    const int dataReg = (opcode >> 9) & 7;
    if (opmode == 4 && mode <= 1) { // SBCD
        if (mode == 0) {
            const uint8_t result = subBcd(static_cast<uint8_t>(_d[dataReg]), static_cast<uint8_t>(_d[reg]));
            _d[dataReg] = (_d[dataReg] & 0xffffff00u) | result;
            _cycles += 2;
        }
        else {
            const Operand source = resolve(4, reg, Byte);
            const uint8_t sourceValue = static_cast<uint8_t>(readOperand(source, Byte));
            const Operand dest = resolve(4, dataReg, Byte);
            _cycles -= 2;
            const uint8_t destValue = static_cast<uint8_t>(readOperand(dest, Byte));
            writeOperand(dest, Byte, subBcd(destValue, sourceValue));
        }
        return;
    }
    const int size = sizeFromBits(opmode & 3);
    if (opmode < 4) {
        if (!isData(mode, reg)) {
            illegal();
            return;
        }
        const Operand operand = resolve(mode, reg, size);
        const uint32_t result = readOperand(operand, size) | _d[dataReg];
        setLogicFlags(result, size);
        if (size == Long) _cycles += (mode == 0 || (mode == 7 && reg == 4)) ? 4 : 2;
        writeOperand({Operand::DataRegister, static_cast<uint32_t>(dataReg)}, size, result);
        return;
    }
    if (!isMemoryAlterable(mode, reg)) {
        illegal();
        return;
    }
    const Operand operand = resolve(mode, reg, size);
    const uint32_t result = readOperand(operand, size) | _d[dataReg];
    setLogicFlags(result, size);
    writeOperand(operand, size, result);
}

void Cpu::executeAndMul(uint16_t opcode) {
    const int opmode = (opcode >> 6) & 7;
    if (opmode == 3) {
        multiply(opcode, false);
        return;
    }
    if (opmode == 7) {
        multiply(opcode, true);
        return;
    }
    const int mode = (opcode >> 3) & 7;
    const int reg = opcode & 7;
    const int dataReg = (opcode >> 9) & 7;
    if (opmode == 4 && mode <= 1) { // ABCD
        if (mode == 0) {
            const uint8_t result = addBcd(static_cast<uint8_t>(_d[dataReg]), static_cast<uint8_t>(_d[reg]));
            _d[dataReg] = (_d[dataReg] & 0xffffff00u) | result;
            _cycles += 2;
        }
        else {
            const Operand source = resolve(4, reg, Byte);
            const uint8_t sourceValue = static_cast<uint8_t>(readOperand(source, Byte));
            const Operand dest = resolve(4, dataReg, Byte);
            _cycles -= 2;
            const uint8_t destValue = static_cast<uint8_t>(readOperand(dest, Byte));
            writeOperand(dest, Byte, addBcd(destValue, sourceValue));
        }
        return;
    }
    if (opmode == 5 && mode <= 1) { // EXG Dx,Dy / Ax,Ay
        if (mode == 0) std::swap(_d[dataReg], _d[reg]);
        else std::swap(_a[dataReg], _a[reg]);
        _cycles += 2;
        return;
    }
    if (opmode == 6 && mode == 1) { // EXG Dx,Ay
        std::swap(_d[dataReg], _a[reg]);
        _cycles += 2;
        return;
    }
    if (opmode == 5 || opmode == 6) {
        if (opmode == 5 && mode > 1) {
            // AND Dn,<ea>.w handled below
        }
    }
    const int size = sizeFromBits(opmode & 3);
    if (opmode < 4) {
        if (!isData(mode, reg)) {
            illegal();
            return;
        }
        const Operand operand = resolve(mode, reg, size);
        const uint32_t result = readOperand(operand, size) & _d[dataReg];
        setLogicFlags(result, size);
        if (size == Long) _cycles += (mode == 0 || (mode == 7 && reg == 4)) ? 4 : 2;
        writeOperand({Operand::DataRegister, static_cast<uint32_t>(dataReg)}, size, result);
        return;
    }
    if (!isMemoryAlterable(mode, reg)) {
        illegal();
        return;
    }
    const Operand operand = resolve(mode, reg, size);
    const uint32_t result = readOperand(operand, size) & _d[dataReg];
    setLogicFlags(result, size);
    writeOperand(operand, size, result);
}

void Cpu::executeAddSub(uint16_t opcode, bool isAdd) {
    const int opmode = (opcode >> 6) & 7;
    const int mode = (opcode >> 3) & 7;
    const int reg = opcode & 7;
    const int reg2 = (opcode >> 9) & 7;
    if (opmode == 3 || opmode == 7) { // ADDA / SUBA
        const int size = opmode == 3 ? Word : Long;
        if (!isAny(mode, reg)) {
            illegal();
            return;
        }
        const Operand operand = resolve(mode, reg, size);
        const uint32_t value = signExtend(readOperand(operand, size), size);
        _a[reg2] = isAdd ? _a[reg2] + value : _a[reg2] - value;
        _cycles += (size == Word || mode == 0 || mode == 1 || (mode == 7 && reg == 4)) ? 4 : 2;
        return;
    }
    const int size = sizeFromBits(opmode & 3);
    if (opmode >= 4 && mode <= 1) { // ADDX / SUBX
        if (mode == 0) {
            const uint32_t result = isAdd ? add(_d[reg2], _d[reg], size, true) : sub(_d[reg2], _d[reg], size, true);
            writeOperand({Operand::DataRegister, static_cast<uint32_t>(reg2)}, size, result);
            if (size == Long) _cycles += 4;
        }
        else {
            // A long -(An) operand is read low word first: an odd An faults
            // at An - 2 with An decremented by 2 only.
            if (size == Long) {
                if (_a[reg] & 1) {
                    _a[reg] -= 2;
                    _cycles += 2;
                    throw AddressError{_a[reg], false, false};
                }
                if (_a[reg2] & 1) {
                    _a[reg] -= 4;
                    _a[reg2] -= 2;
                    _cycles += 10; // the predecrement and the two source reads
                    throw AddressError{_a[reg2], false, false};
                }
            }
            const Operand source = resolve(4, reg, size);
            const uint32_t sourceValue = readOperand(source, size);
            const Operand dest = resolve(4, reg2, size);
            _cycles -= 2;
            const uint32_t destValue = readOperand(dest, size);
            const uint32_t result = isAdd ? add(destValue, sourceValue, size, true)
                                          : sub(destValue, sourceValue, size, true);
            writeOperand(dest, size, result);
        }
        return;
    }
    if (opmode < 4) { // <ea> op Dn -> Dn
        if (!isAny(mode, reg) || (size == Byte && mode == 1)) {
            illegal();
            return;
        }
        const Operand operand = resolve(mode, reg, size);
        const uint32_t value = readOperand(operand, size);
        const uint32_t result = isAdd ? add(_d[reg2], value, size, false) : sub(_d[reg2], value, size, false);
        if (size == Long) _cycles += (mode <= 1 || (mode == 7 && reg == 4)) ? 4 : 2;
        writeOperand({Operand::DataRegister, static_cast<uint32_t>(reg2)}, size, result);
        return;
    }
    if (!isMemoryAlterable(mode, reg)) {
        illegal();
        return;
    }
    const Operand operand = resolve(mode, reg, size);
    const uint32_t value = readOperand(operand, size);
    const uint32_t result = isAdd ? add(value, _d[reg2], size, false) : sub(value, _d[reg2], size, false);
    writeOperand(operand, size, result);
}

void Cpu::executeCmpEor(uint16_t opcode) {
    const int opmode = (opcode >> 6) & 7;
    const int mode = (opcode >> 3) & 7;
    const int reg = opcode & 7;
    const int reg2 = (opcode >> 9) & 7;
    if (opmode == 3 || opmode == 7) { // CMPA
        const int size = opmode == 3 ? Word : Long;
        if (!isAny(mode, reg)) {
            illegal();
            return;
        }
        const Operand operand = resolve(mode, reg, size);
        const uint32_t value = signExtend(readOperand(operand, size), size);
        sub(_a[reg2], value, Long, false, false);
        _cycles += 2;
        return;
    }
    const int size = sizeFromBits(opmode & 3);
    if (opmode < 3) { // CMP
        if (!isAny(mode, reg) || (size == Byte && mode == 1)) {
            illegal();
            return;
        }
        const Operand operand = resolve(mode, reg, size);
        const uint32_t value = readOperand(operand, size);
        sub(_d[reg2], value, size, false, false);
        if (size == Long) _cycles += 2;
        return;
    }
    if (mode == 1) { // CMPM (Ay)+,(Ax)+
        const Operand source = resolve(3, reg, size);
        const uint32_t sourceValue = readOperand(source, size);
        const Operand dest = resolve(3, reg2, size);
        const uint32_t destValue = readOperand(dest, size);
        sub(destValue, sourceValue, size, false, false);
        return;
    }
    if (!isDataAlterable(mode, reg)) { // EOR
        illegal();
        return;
    }
    const Operand operand = resolve(mode, reg, size);
    const uint32_t result = readOperand(operand, size) ^ _d[reg2];
    setLogicFlags(result, size);
    if (size == Long && mode == 0) _cycles += 4;
    writeOperand(operand, size, result);
}

void Cpu::executeShift(uint16_t opcode) {
    const int sizeBits = (opcode >> 6) & 3;
    const bool left = opcode & 0x0100;
    if (sizeBits == 3) { // memory, one bit, word
        const int mode = (opcode >> 3) & 7;
        const int reg = opcode & 7;
        if ((opcode & 0x0800) || !isMemoryAlterable(mode, reg)) {
            illegal();
            return;
        }
        const int type = (opcode >> 9) & 3;
        const Operand operand = resolve(mode, reg, Word);
        const uint32_t value = readOperand(operand, Word);
        const uint32_t result = shift(type, left, value, 1, Word);
        _cycles -= 2;
        writeOperand(operand, Word, result);
        return;
    }
    const int size = sizeFromBits(sizeBits);
    const int reg = opcode & 7;
    const int type = (opcode >> 3) & 3;
    int count = (opcode >> 9) & 7;
    if (opcode & 0x20) count = static_cast<int>(_d[count] & 63);
    else if (count == 0) count = 8;
    const uint32_t result = shift(type, left, _d[reg], count, size);
    if (count == 0) {
        _sr &= ~flagC;
        if (type == 2) setFlag(flagC, _sr & flagX);
    }
    _cycles += size == Long ? 4 : 2;
    writeOperand({Operand::DataRegister, static_cast<uint32_t>(reg)}, size, result);
}

int Cpu::eaCycles(int, int, int) {
    return 0;
}

} // namespace matneo
