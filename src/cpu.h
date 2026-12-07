#pragma once

// Motorola 68000 instruction set as used by the 68EC000 core in the DragonBall
// VZ (MC68VZ328). Instruction-level emulation: each step() runs one whole
// instruction or exception and returns the clock cycles it takes. Cycles are
// counted as 4 per bus word plus the internal cycles of each instruction (see
// docs/cpu.md). Verified against SingleStepTests/680x0 (test/cpu_singlestep).

#include <array>
#include <cstdint>

namespace matneo {

// The CPU's view of the bus. Word accesses are always even (the CPU raises an
// address error before calling the bus with an odd word address).
class ICpuBus {
public:
    virtual ~ICpuBus() = default;
    virtual uint8_t read8(uint32_t address) = 0;
    virtual uint16_t read16(uint32_t address) = 0;
    virtual void write8(uint32_t address, uint8_t value) = 0;
    virtual void write16(uint32_t address, uint16_t value) = 0;

    // Interrupt acknowledge for `level` (1-7): the vector number. The default
    // is the autovector; the DragonBall interrupt controller supplies its own.
    virtual uint8_t interruptVector(int level) { return static_cast<uint8_t>(24 + level); }

    // The RESET instruction pulses the reset line of the external devices.
    virtual void resetDevices() {}
};

namespace cpu {

enum Size : int {
    Byte = 1,
    Word = 2,
    Long = 4,
};

enum StatusBits : uint16_t {
    flagC = 0x0001,
    flagV = 0x0002,
    flagZ = 0x0004,
    flagN = 0x0008,
    flagX = 0x0010,
    srInterruptMask = 0x0700,
    srSupervisor = 0x2000,
    srTrace = 0x8000,
    srImplemented = 0xa71f,
};

enum Vector : int {
    vectorResetSsp = 0,
    vectorResetPc = 1,
    vectorBusError = 2,
    vectorAddressError = 3,
    vectorIllegal = 4,
    vectorZeroDivide = 5,
    vectorChk = 6,
    vectorTrapv = 7,
    vectorPrivilege = 8,
    vectorTrace = 9,
    vectorLineA = 10,
    vectorLineF = 11,
    vectorUninitialized = 15,
    vectorSpurious = 24,
    vectorTrap0 = 32,
};

constexpr uint32_t sizeMask(int size) {
    return size == Byte ? 0xffu : size == Word ? 0xffffu : 0xffffffffu;
}

constexpr uint32_t signBit(int size) {
    return size == Byte ? 0x80u : size == Word ? 0x8000u : 0x80000000u;
}

constexpr uint32_t signExtend(uint32_t value, int size) {
    if (size == Byte) return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(value & 0xffu)));
    if (size == Word) return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(value & 0xffffu)));
    return value;
}

// Condition codes 0-15 (T F HI LS CC CS NE EQ VC VS PL MI GE LT GT LE).
constexpr bool testCondition(int condition, uint16_t sr) {
    const bool c = sr & flagC;
    const bool v = sr & flagV;
    const bool z = sr & flagZ;
    const bool n = sr & flagN;
    switch (condition & 15) {
    case 0:
        return true;
    case 1:
        return false;
    case 2:
        return !c && !z;
    case 3:
        return c || z;
    case 4:
        return !c;
    case 5:
        return c;
    case 6:
        return !z;
    case 7:
        return z;
    case 8:
        return !v;
    case 9:
        return v;
    case 10:
        return !n;
    case 11:
        return n;
    case 12:
        return n == v;
    case 13:
        return n != v;
    case 14:
        return !z && n == v;
    default:
        return z || n != v;
    }
}

} // namespace cpu

// Programmer-visible state. `a[7]` is the active stack pointer; the inactive
// one is in usp or ssp (the active one's copy there is not used).
struct CpuRegisters {
    std::array<uint32_t, 8> d{};
    std::array<uint32_t, 8> a{};
    uint32_t usp = 0;
    uint32_t ssp = 0;
    uint32_t pc = 0;
    uint16_t sr = 0x2700;
};

enum class CpuRunState : uint8_t {
    Running,
    Stopped, // STOP: waits for an interrupt
    Halted,  // double bus/address fault
};

class Cpu {
public:
    explicit Cpu(ICpuBus &bus) : _bus(bus) {}
    Cpu(const Cpu &) = delete;
    Cpu &operator=(const Cpu &) = delete;

    // Reset exception: supervisor mode, mask 7, SSP and PC from vectors 0 and 1.
    void reset();

    // Run one instruction (or take a pending interrupt). Returns clock cycles.
    int step();

    // Level of the interrupt input (0 = none, 7 = non-maskable edge).
    void setInterruptLevel(int level);
    int interruptLevel() const { return _interruptLevel; }

    CpuRunState runState() const { return _runState; }

    // Registers with usp/ssp both filled in (the active one from a7).
    CpuRegisters registers() const;
    void setRegisters(const CpuRegisters &registers);

    uint32_t pc() const { return _pc; }
    uint16_t sr() const { return _sr; }
    uint32_t d(int index) const { return _d[index & 7]; }
    uint32_t a(int index) const { return _a[index & 7]; }
    uint64_t instructionCount() const { return _instructionCount; }

private:
    // Effective address resolved once (side effects of (An)+ and -(An) done).
    struct Operand {
        enum Kind : uint8_t { DataRegister, AddressRegister, Memory, Immediate } kind;
        uint32_t value; // register number, address or immediate data
    };

    struct AddressError {
        uint32_t address;
        bool write;
        bool instruction;
        int pcOffset = -2; // pushed PC relative to _pc (data accesses)
    };

    // Bus access with cycle counting and address error checks.
    uint8_t read8(uint32_t address);
    uint16_t read16(uint32_t address, bool instruction = false);
    uint32_t read32(uint32_t address);
    void write8(uint32_t address, uint8_t value);
    void write16(uint32_t address, uint16_t value);
    void write32(uint32_t address, uint32_t value);
    uint32_t read(uint32_t address, int size);
    void write(uint32_t address, int size, uint32_t value);

    uint16_t fetch16();
    uint32_t fetch32();
    void push16(uint16_t value);
    void push32(uint32_t value);
    uint16_t pop16();
    uint32_t pop32();

    Operand resolve(int mode, int reg, int size);
    uint32_t readOperand(const Operand &operand, int size);
    void writeOperand(const Operand &operand, int size, uint32_t value);
    uint32_t indexedAddress(uint32_t base);

    void setSr(uint16_t value);
    void setCcr(uint8_t value) { _sr = static_cast<uint16_t>((_sr & 0xff00u) | (value & 0x1fu)); }
    bool supervisor() const { return _sr & cpu::srSupervisor; }
    void setFlag(uint16_t flag, bool on) { _sr = on ? (_sr | flag) : (_sr & ~flag); }
    void setNz(uint32_t value, int size);
    void setLogicFlags(uint32_t value, int size);

    uint32_t add(uint32_t a, uint32_t b, int size, bool extend);
    uint32_t sub(uint32_t a, uint32_t b, int size, bool extend, bool setX = true);
    uint32_t shift(int type, bool left, uint32_t value, int count, int size);
    uint8_t addBcd(uint8_t a, uint8_t b);
    uint8_t subBcd(uint8_t a, uint8_t b);

    void exception(int vector, uint32_t returnPc);
    void addressErrorException(const AddressError &error);
    bool takeInterrupt();
    void execute(uint16_t opcode);

    void executeGroup0(uint16_t opcode);
    void executeMove(uint16_t opcode);
    void executeGroup4(uint16_t opcode);
    void executeGroup5(uint16_t opcode);
    void executeBranch(uint16_t opcode);
    void executeOrDiv(uint16_t opcode);
    void executeAddSub(uint16_t opcode, bool isAdd);
    void executeCmpEor(uint16_t opcode);
    void executeAndMul(uint16_t opcode);
    void executeShift(uint16_t opcode);
    void executeMovem(uint16_t opcode);
    void executeBitOperation(uint16_t opcode, int bitNumber);
    void divide(uint16_t opcode, bool isSigned);
    void multiply(uint16_t opcode, bool isSigned);
    // Exceptions for an instruction that is not executed; such an instruction
    // is not traced (MC68000 UM, trace exception), unlike TRAP, CHK or DIVx.
    void notExecuted(int vector) {
        _noTrace = true;
        exception(vector, _instructionPc);
    }
    void illegal() { notExecuted(cpu::vectorIllegal); }
    void privilegeViolation() { notExecuted(cpu::vectorPrivilege); }

    ICpuBus &_bus;
    std::array<uint32_t, 8> _d{};
    std::array<uint32_t, 8> _a{};
    uint32_t _otherStackPointer = 0; // usp in supervisor mode, ssp in user mode
    uint32_t _pc = 0;
    uint32_t _instructionPc = 0;
    uint16_t _sr = 0x2700;
    uint16_t _opcode = 0;
    int _cycles = 0;
    int _interruptLevel = 0;
    bool _nmiPending = false;
    bool _noTrace = false; // the current instruction was not executed (illegal, privileged, Line A/F)
    bool _processingGroup0 = false;
    CpuRunState _runState = CpuRunState::Running;
    uint64_t _instructionCount = 0;
};

} // namespace matneo
