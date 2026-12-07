#pragma once

// On-chip peripherals of the Motorola MC68VZ328 (DragonBall VZ), registers at
// $FFFFF000-$FFFFFFFF. Implemented as far as the Neo firmware needs them; the
// rest is plain register storage with the reset values from the manual
// (MC68VZ328UM, table 3-1). See docs/dragonball.md.

#include <array>
#include <deque>
#include <cstdint>
#include <functional>
#include <string>

namespace matneo {

namespace dragonball {

constexpr uint32_t registerBase = 0xfffff000;

// Interrupt sources: bit numbers in IMR/ISR/IPR.
enum InterruptBit : int {
    irqSpi2 = 0,
    irqTimer1 = 1,
    irqUart1 = 2,
    irqWatchdog = 3,
    irqRtc = 4,
    irqTimer2 = 5,
    irqKeyboard = 6,
    irqPwm1 = 7,
    irqInt0 = 8,
    irqInt1 = 9,
    irqInt2 = 10,
    irqInt3 = 11,
    irqUart2 = 12,
    irqPwm2 = 13,
    irqIrq1 = 16,
    irqIrq2 = 17,
    irqIrq3 = 18,
    irqIrq6 = 19,
    irqIrq5 = 20,
    irqSpi1 = 21,
    irqRealTime = 22,
    irqEmulator = 23,
};

// Register offsets from $FFFFF000.
enum Register : uint16_t {
    SCR = 0x000,
    PCR = 0x003,
    IDR = 0x004,
    CSGBA = 0x100,
    CSGBB = 0x102,
    CSGBC = 0x104,
    CSGBD = 0x106,
    CSUGBA = 0x108,
    CSCR = 0x10a,
    CSA = 0x110,
    CSB = 0x112,
    CSC = 0x114,
    CSD = 0x116,
    PLLCR = 0x200,
    PLLFSR = 0x202,
    PCTLR = 0x207,
    IVR = 0x300,
    ICR = 0x302,
    IMR = 0x304,
    ISR = 0x30c,
    IPR = 0x310,
    ILCR = 0x314,
    PADIR = 0x400,
    PBDIR = 0x408,
    PCDIR = 0x410,
    PDDIR = 0x418,
    PDPOL = 0x41c,
    PDIRQEN = 0x41d,
    PDKBEN = 0x41e,
    PDIRQEG = 0x41f,
    PEDIR = 0x420,
    PFDIR = 0x428,
    PGDIR = 0x430,
    PJDIR = 0x438,
    PKDIR = 0x440,
    PMDIR = 0x448,
    TCTL1 = 0x600,
    TPRER1 = 0x602,
    TCMP1 = 0x604,
    TCR1 = 0x606,
    TCN1 = 0x608,
    TSTAT1 = 0x60a,
    TCTL2 = 0x610,
    TCN2 = 0x618,
    TSTAT2 = 0x61a,
    SPIRXD = 0x700,
    SPITXD = 0x702,
    SPICONT1 = 0x704,
    SPIINTCS = 0x706,
    SPIDATA2 = 0x800,
    SPICONT2 = 0x802,
    USTCNT1 = 0x900,
    UBAUD1 = 0x902,
    URX1 = 0x904,
    UTX1 = 0x906,
    UMISC1 = 0x908,
    USTCNT2 = 0x910,
    URX2 = 0x914,
    UTX2 = 0x916,
    UBAUD2 = 0x912,
    UMISC2 = 0x918,
    NIPR1 = 0x90a,
    NIPR2 = 0x91a,
    HMARK = 0x91c,
    RTCTIME = 0xb00,
    RTCALRM = 0xb04,
    WATCHDOG = 0xb0a,
    RTCCTL = 0xb0c,
    RTCISR = 0xb0e,
    RTCIENR = 0xb10,
    DAYR = 0xb1a,
};

// GPIO ports in register order (A at $400, B at $408 ... M at $448).
enum Port : int {
    portA,
    portB,
    portC,
    portD,
    portE,
    portF,
    portG,
    portJ,
    portK,
    portM,
    portCount,
};

std::string registerName(uint16_t offset);

// One programmed chip-select signal (group x, signal 0 or 1).
struct ChipSelect {
    uint32_t base = 0;
    uint32_t size = 0;
    bool enabled = false;
};

} // namespace dragonball

class DragonBall {
public:
    // Called when the CPU writes a port data or direction register; `value` is
    // what the port drives (outputs from the data register, inputs as 1).
    std::function<void(int port, uint8_t value, uint8_t direction)> onPortOutput;
    // Level of the input pins of a port (1 = high). Default: all high.
    std::function<uint8_t(int port)> portInput;
    // A byte has left UART 1 or 2 (0 or 1; UART 2 is the IR port): called when
    // its stop bit is done, so bytes come at the programmed baud rate.
    std::function<void(int uart, uint8_t value)> onUartTransmit;
    // Trace of register accesses that are not implemented (for the logs).
    std::function<void(uint16_t offset, bool write, uint32_t value, int size)> onUnhandled;

    DragonBall();
    void reset();

    uint8_t read8(uint16_t offset);
    uint16_t read16(uint16_t offset);
    void write8(uint16_t offset, uint8_t value);
    void write16(uint16_t offset, uint16_t value);
    uint8_t peek8(uint16_t offset) const { return _registers[offset & 0xfff]; }

    // Advance the timers, RTC and PLL status by `cycles` system clocks.
    void tick(int cycles);
    // While the Neo is off: only CLK32 runs (on the backup supply), so only
    // the RTC counts. No interrupts are raised.
    void tickClock32Only(int cycles);
    // System clocks until the next CLK32 edge (where the RTC and CLK32 timers
    // count): a stopped CPU can skip that far at once.
    int cyclesToNextClock32() const {
        const int64_t period = _systemClock / 32768;
        return static_cast<int>(period > _clock32Accumulator ? period - _clock32Accumulator : 1);
    }

    // Port input levels changed (a key went up or down).
    void inputsChanged();

    // External interrupt inputs (IRQ1-6, INT0-3) by interrupt bit.
    void setInterruptInput(int bit, bool active);

    // Highest pending unmasked level (0 = none) and its vector.
    int interruptLevel() const;
    uint8_t interruptVector(int level) const;

    // Chip-select decoding. `boot` is true until group A is programmed: then
    // CSA0 answers every address outside the register space.
    bool bootMode() const { return _bootMode; }
    dragonball::ChipSelect chipSelect(int group, int signal) const;
    // Changes whenever a chip-select register is written.
    uint32_t chipSelectGeneration() const { return _chipSelectGeneration; }

    uint32_t systemClock() const { return _systemClock; }
    uint8_t portData(int port) const;
    uint8_t portDirection(int port) const { return _registers[portOffset(port)]; }

    // Bytes received on a UART (from the IR side or a test). The FIFO holds
    // 12 bytes on UART 1 and 64 on UART 2; more is an overrun. Ignored while the
    // receiver is off (UEN or RXEN clear).
    void receiveUart(int uart, uint8_t value);
    size_t uartReceivePending(int uart) const { return _uartReceive[uart & 1].size(); }
    size_t uartTransmitPending(int uart) const;
    bool uartReceiverOn(int uart) const;
    // Bit rate from UBAUD/NIPR and the system clock (MC68VZ328UM 14.3.3).
    double uartBaudRate(int uart) const;
    // System clocks one character takes: start, 7/8 data, parity, 1/2 stop bits.
    int64_t uartCharacterCycles(int uart) const;
    // True when UMISC selects IrDA (IRDAEN).
    bool uartIrda(int uart) const;

private:
    static uint16_t portOffset(int port);
    uint16_t get16(uint16_t offset) const {
        return static_cast<uint16_t>(_registers[offset] << 8 | _registers[offset + 1]);
    }
    uint32_t get32(uint16_t offset) const { return uint32_t{get16(offset)} << 16 | get16(offset + 2); }
    void set16(uint16_t offset, uint16_t value) {
        _registers[offset] = static_cast<uint8_t>(value >> 8);
        _registers[offset + 1] = static_cast<uint8_t>(value);
    }
    void set32(uint16_t offset, uint32_t value) {
        set16(offset, static_cast<uint16_t>(value >> 16));
        set16(offset + 2, static_cast<uint16_t>(value));
    }

    bool writeSpecial16(uint16_t offset, uint16_t value);
    bool writeSpecial8(uint16_t offset, uint8_t value);
    void readSpecial(uint16_t offset);
    uint8_t readByte(uint16_t offset) const;
    void portWritten(uint16_t offset);
    void updateInterrupts();
    void updateClock();
    void tickTimer(int index, int cycles);
    void tickRtc();
    void tickUart(int uart, int cycles);
    uint16_t uartBase(int uart) const { return static_cast<uint16_t>(uart ? dragonball::USTCNT2 : dragonball::USTCNT1); }
    size_t uartTransmitCapacity(int uart) const { return uart ? 64 : 8; }
    bool uartTransmitHalf(int uart) const;
    bool uartReceiveHalf(int uart) const;
    bool uartOldData(int uart) const;
    bool isKnown(uint16_t offset) const;
    uint32_t edgeModeSources() const;

    std::array<uint8_t, 0x1000> _registers{};
    uint32_t _pending = 0;      // IPR: raw pending sources
    uint32_t _externalLevel = 0; // asserted external inputs (setInterruptInput)
    uint8_t _intActive = 0;      // INT3..0 asserted at the last update (edge detection)
    bool _bootMode = true;
    uint32_t _chipSelectGeneration = 0;
    uint32_t _systemClock = 33161216;
    int64_t _clock32Accumulator = 0; // system clocks towards the next CLK32 tick
    uint32_t _clock32Ticks = 0;
    std::array<int64_t, 2> _timerPrescale{};
    std::array<bool, 2> _timerStatusRead{};
    uint32_t _rtcSubsecond = 0; // CLK32 ticks within the current second
    std::array<std::deque<uint8_t>, 2> _uartReceive{};
    std::array<uint8_t, 2> _uartLastReceived{};
    struct UartTransmitter {
        std::deque<uint8_t> fifo;
        bool shifting = false;  // a character is in the shift register
        uint8_t byte = 0;
        int64_t remaining = 0;  // system clocks until its stop bit is done
    };
    std::array<UartTransmitter, 2> _uartTransmit{};
    std::array<int64_t, 2> _uartIdleCycles{}; // since the last received character
    std::array<bool, 2> _uartOverrun{};
};

} // namespace matneo
