#include "dragonball.h"

#include <algorithm>
#include <cstdio>

namespace matneo {

using namespace dragonball;

namespace {

struct ResetValue {
    uint16_t offset;
    uint8_t value;
};

// Non-zero byte reset values from MC68VZ328UM table 3-1.
constexpr ResetValue resetValues[] = {
    {0x000, 0x1c}, // SCR
    {0x004, 0x56}, // IDR
    {0x008, 0x1f}, {0x009, 0xff}, // IODCR
    {0x110, 0x00}, {0x111, 0xb0}, // CSA
    {0x116, 0x02}, {0x117, 0x00}, // CSD
    {0x118, 0x00}, {0x119, 0x60}, // EMUCS
    {0x200, 0x24}, {0x201, 0xb3}, // PLLCR
    {0x202, 0x03}, {0x203, 0x47}, // PLLFSR
    {0x207, 0x1f},                // PCTLR
    {0x305, 0xff}, {0x306, 0xff}, {0x307, 0xff}, // IMR
    {0x314, 0x65}, {0x315, 0x33}, // ILCR
    {0x401, 0xff}, {0x402, 0xff}, // port A
    {0x409, 0xff}, {0x40a, 0xff}, {0x40b, 0xff}, // port B
    {0x412, 0xff}, {0x413, 0xff}, // port C
    {0x419, 0xff}, {0x41a, 0xff}, {0x41b, 0xf0}, // port D
    {0x421, 0xff}, {0x422, 0xff}, {0x423, 0xff}, // port E
    {0x429, 0xff}, {0x42a, 0xff}, {0x42b, 0x87}, // port F
    {0x431, 0x3f}, {0x432, 0x3d}, {0x433, 0x08}, // port G
    {0x439, 0xff}, {0x43a, 0xff}, {0x43b, 0xef}, // port J
    {0x441, 0x0f}, {0x442, 0xff}, {0x443, 0xff}, // port K
    {0x449, 0x20}, {0x44a, 0x3f}, {0x44b, 0x3f}, // port M
    {0x500, 0x00}, {0x501, 0x20}, {0x504, 0xfe}, // PWM1
    {0x604, 0xff}, {0x605, 0xff}, // TCMP1
    {0x614, 0xff}, {0x615, 0xff}, // TCMP2
    {0x903, 0x3f},                // UBAUD1
    {0x913, 0x3f},                // UBAUD2
    {0x91c, 0x01}, {0x91d, 0x02}, // HMARK
    {0xa05, 0xff},                // LVPW
    {0xa08, 0x03}, {0xa09, 0xf0}, // LXMAX
    {0xa0a, 0x01}, {0xa0b, 0xff}, // LYMAX
    {0xa1c, 0x01}, {0xa1d, 0x01}, // LCWCH
    {0xa1f, 0x7f}, {0xa29, 0xff}, {0xa33, 0x84}, {0xa39, 0x62},
    {0xb0a, 0x00}, {0xb0b, 0x01}, // WATCHDOG
    {0xb0c, 0x00}, {0xb0d, 0x80}, // RTCCTL (bit 7 = RTCEN)
    {0xb12, 0x00}, {0xb13, 0x3f}, // STPWCH
    {0xc04, 0x00}, {0xc05, 0x3c}, // SDCTRL
};

struct RegisterName {
    uint16_t offset;
    const char *name;
};

constexpr RegisterName registerNames[] = {
    {0x000, "SCR"},      {0x003, "PCR"},      {0x004, "IDR"},      {0x008, "IODCR"},    {0x100, "CSGBA"},
    {0x102, "CSGBB"},    {0x104, "CSGBC"},    {0x106, "CSGBD"},    {0x108, "CSUGBA"},   {0x10a, "CSCR"},
    {0x110, "CSA"},      {0x112, "CSB"},      {0x114, "CSC"},      {0x116, "CSD"},      {0x118, "EMUCS"},
    {0x200, "PLLCR"},    {0x202, "PLLFSR"},   {0x207, "PCTLR"},    {0x300, "IVR"},      {0x302, "ICR"},
    {0x304, "IMR"},      {0x30c, "ISR"},      {0x310, "IPR"},      {0x314, "ILCR"},     {0x400, "PADIR"},
    {0x401, "PADATA"},   {0x402, "PAPUEN"},   {0x408, "PBDIR"},    {0x409, "PBDATA"},   {0x40a, "PBPUEN"},
    {0x40b, "PBSEL"},    {0x410, "PCDIR"},    {0x411, "PCDATA"},   {0x412, "PCPDEN"},   {0x413, "PCSEL"},
    {0x418, "PDDIR"},    {0x419, "PDDATA"},   {0x41a, "PDPUEN"},   {0x41b, "PDSEL"},    {0x41c, "PDPOL"},
    {0x41d, "PDIRQEN"},  {0x41e, "PDKBEN"},   {0x41f, "PDIRQEG"},  {0x420, "PEDIR"},    {0x421, "PEDATA"},
    {0x422, "PEPUEN"},   {0x423, "PESEL"},    {0x428, "PFDIR"},    {0x429, "PFDATA"},   {0x42a, "PFPUEN"},
    {0x42b, "PFSEL"},    {0x430, "PGDIR"},    {0x431, "PGDATA"},   {0x432, "PGPUEN"},   {0x433, "PGSEL"},
    {0x438, "PJDIR"},    {0x439, "PJDATA"},   {0x43a, "PJPUEN"},   {0x43b, "PJSEL"},    {0x440, "PKDIR"},
    {0x441, "PKDATA"},   {0x442, "PKPUEN"},   {0x443, "PKSEL"},    {0x448, "PMDIR"},    {0x449, "PMDATA"},
    {0x44a, "PMPUEN"},   {0x44b, "PMSEL"},    {0x500, "PWMC1"},    {0x502, "PWMS1"},    {0x504, "PWMP1"},
    {0x505, "PWMCNT1"},  {0x510, "PWMC2"},    {0x512, "PWMP2"},    {0x514, "PWMW2"},    {0x516, "PWMCNT2"},
    {0x600, "TCTL1"},    {0x602, "TPRER1"},   {0x604, "TCMP1"},    {0x606, "TCR1"},     {0x608, "TCN1"},
    {0x60a, "TSTAT1"},   {0x610, "TCTL2"},    {0x612, "TPRER2"},   {0x614, "TCMP2"},    {0x616, "TCR2"},
    {0x618, "TCN2"},     {0x61a, "TSTAT2"},   {0x700, "SPIRXD"},   {0x702, "SPITXD"},   {0x704, "SPICONT1"},
    {0x706, "SPIINTCS"}, {0x708, "SPITEST"},  {0x70a, "SPISPC"},   {0x800, "SPIDATA2"}, {0x802, "SPICONT2"},
    {0x900, "USTCNT1"},  {0x902, "UBAUD1"},   {0x904, "URX1"},     {0x906, "UTX1"},     {0x908, "UMISC1"},
    {0x90a, "NIPR1"},    {0x910, "USTCNT2"},  {0x912, "UBAUD2"},   {0x914, "URX2"},     {0x916, "UTX2"},
    {0x918, "UMISC2"},   {0x91a, "NIPR2"},    {0x91c, "HMARK"},    {0xa00, "LSSA"},     {0xa05, "LVPW"},
    {0xa08, "LXMAX"},    {0xa0a, "LYMAX"},    {0xa18, "LCXP"},     {0xa1a, "LCYP"},     {0xa1c, "LCWCH"},
    {0xa1f, "LBLKC"},    {0xa20, "LPICF"},    {0xa21, "LPOLCF"},   {0xa23, "LACDRC"},   {0xa25, "LPXCD"},
    {0xa27, "LCKCON"},   {0xa29, "LRRA"},     {0xa2d, "LPOSR"},    {0xa31, "LFRCM"},    {0xa33, "LGPMR"},
    {0xa36, "PWMR"},     {0xa38, "RMCR"},     {0xa39, "DMACR"},    {0xb00, "RTCTIME"},  {0xb04, "RTCALRM"},
    {0xb0a, "WATCHDOG"}, {0xb0c, "RTCCTL"},   {0xb0e, "RTCISR"},   {0xb10, "RTCIENR"},  {0xb12, "STPWCH"},
    {0xb1a, "DAYR"},     {0xb1c, "DAYALARM"}, {0xc00, "DRAMMC"},   {0xc02, "DRAMC"},    {0xc04, "SDCTRL"},
    {0xc06, "SDPWDN"},   {0xd00, "ICEMACR"},  {0xd04, "ICEMAMR"},  {0xd08, "ICEMCCR"},  {0xd0a, "ICEMCMR"},
    {0xd0c, "ICEMCR"},   {0xd0e, "ICEMSR"},
};

constexpr uint32_t clock32 = 32768;

// Fixed interrupt levels per IMR bit (0 = configurable through ILCR or none).
constexpr int fixedLevel(int bit) {
    switch (bit) {
    case irqSpi2:
    case irqUart1:
    case irqWatchdog:
    case irqRtc:
    case irqKeyboard:
    case irqInt0:
    case irqInt1:
    case irqInt2:
    case irqInt3:
    case irqRealTime:
        return 4;
    case irqTimer1:
    case irqPwm1:
    case irqIrq6:
        return 6;
    case irqIrq1:
        return 1;
    case irqIrq2:
        return 2;
    case irqIrq3:
        return 3;
    case irqIrq5:
        return 5;
    case irqEmulator:
        return 7;
    default:
        return 0;
    }
}

} // namespace

std::string dragonball::registerName(uint16_t offset) {
    offset &= 0xfff;
    const RegisterName *best = nullptr;
    for (const auto &entry : registerNames) {
        if (entry.offset <= offset && (!best || entry.offset > best->offset)) best = &entry;
    }
    char text[32];
    if (!best || offset - best->offset > 3) {
        std::snprintf(text, sizeof text, "$%03X", offset);
    }
    else if (offset == best->offset) {
        std::snprintf(text, sizeof text, "%s", best->name);
    }
    else {
        std::snprintf(text, sizeof text, "%s+%d", best->name, offset - best->offset);
    }
    return text;
}

DragonBall::DragonBall() {
    reset();
}

void DragonBall::reset() {
    // RTCTIME and DAYR are not changed by a reset (MC68VZ328UM table 3-1:
    // 0xXXXX00XX, 0x0xxx); the RTC runs on CLK32 from the backup supply.
    // A new DragonBall (power applied for the first time) starts them at 0.
    std::array<uint8_t, 4> rtcTime{};
    std::array<uint8_t, 2> day{};
    std::copy_n(_registers.begin() + RTCTIME, 4, rtcTime.begin());
    std::copy_n(_registers.begin() + DAYR, 2, day.begin());
    _registers.fill(0);
    for (const auto &entry : resetValues) _registers[entry.offset] = entry.value;
    std::copy(rtcTime.begin(), rtcTime.end(), _registers.begin() + RTCTIME);
    std::copy(day.begin(), day.end(), _registers.begin() + DAYR);
    _intActive = 0;
    _pending = 0;
    _externalLevel = 0;
    _bootMode = true;
    ++_chipSelectGeneration;
    _clock32Accumulator = 0;
    _clock32Ticks = 0;
    _timerPrescale = {};
    _timerStatusRead = {};
    _rtcSubsecond = 0;
    for (auto &fifo : _uartReceive) fifo.clear();
    _uartTransmit = {}; // a byte being sent or queued does not survive a reset
    _uartIdleCycles = {};
    _uartOverrun = {};
    _uartLastReceived = {};
    updateClock();
}

uint16_t DragonBall::portOffset(int port) {
    return static_cast<uint16_t>(0x400 + 8 * port);
}

uint8_t DragonBall::portData(int port) const {
    return _registers[portOffset(port) + 1];
}

void DragonBall::updateClock() {
    const uint16_t pllcr = get16(PLLCR);
    const uint16_t pllfsr = get16(PLLFSR);
    const uint32_t pc = pllfsr & 0xffu;
    const uint32_t qc = (pllfsr >> 8) & 0x0fu;
    uint64_t clock = uint64_t{2} * clock32 * (14 * (pc + 1) + qc + 1);
    if (pllcr & 0x0080) clock /= 2; // PRESC1
    if (pllcr & 0x0020) clock /= 2; // PRESC2
    const int select = (pllcr >> 8) & 7;
    if (select < 4) clock >>= (select + 1);
    _systemClock = static_cast<uint32_t>(clock);
    if (_systemClock < clock32) _systemClock = clock32;
}

dragonball::ChipSelect DragonBall::chipSelect(int group, int signal) const {
    const uint16_t base = get16(static_cast<uint16_t>(CSGBA + 2 * group));
    const uint16_t control = get16(static_cast<uint16_t>(CSA + 2 * group));
    const int siz = (control >> 1) & 7;
    uint32_t size = 0;
    if (group < 2) size = 0x20000u << siz;
    else size = 0x8000u << siz;
    ChipSelect cs;
    cs.base = uint32_t{static_cast<uint16_t>(base & 0xfffe)} << 13;
    cs.size = size;
    cs.base += signal ? size : 0;
    cs.enabled = (control & 1) != 0;
    return cs;
}

// ------------------------------------------------------------------ reading

void DragonBall::readSpecial(uint16_t offset) {
    switch (offset & 0xffe) {
    case PLLFSR: {
        // CLK32 level in bit 15: high during the first half of each period.
        const uint32_t period = _systemClock / clock32;
        const bool high = period == 0 || _clock32Accumulator < static_cast<int64_t>(period / 2);
        _registers[PLLFSR] = static_cast<uint8_t>((_registers[PLLFSR] & 0x7f) | (high ? 0x80 : 0));
        break;
    }
    case ISR:
    case ISR + 2: {
        set32(ISR, _pending & ~get32(IMR));
        break;
    }
    case IPR:
    case IPR + 2:
        set32(IPR, _pending);
        break;
    case TSTAT1:
        _timerStatusRead[0] = true;
        break;
    case TSTAT2:
        _timerStatusRead[1] = true;
        break;
    case URX1:
    case URX2: {
        const int uart = (offset & 0xff0) == 0x900 ? 0 : 1;
        const uint16_t base = uart ? URX2 : URX1;
        auto &fifo = _uartReceive[uart];
        const size_t capacity = uart ? 64 : 12;
        uint8_t status = 0;
        if (fifo.size() >= capacity) status |= 0x80;  // FIFO FULL
        if (uartReceiveHalf(uart)) status |= 0x40;    // FIFO HALF
        if (!fifo.empty()) status |= 0x20;            // DATA READY
        if (uartOldData(uart)) status |= 0x10;        // OLD DATA
        if (_uartOverrun[uart]) status |= 0x08;       // OVRUN
        _registers[base] = status;
        _registers[base + 1] = fifo.empty() ? _uartLastReceived[uart] : fifo.front();
        if (offset == base + 1 && !fifo.empty()) {
            _uartLastReceived[uart] = fifo.front();
            fifo.pop_front();
            _uartOverrun[uart] = false;
            updateInterrupts();
        }
        break;
    }
    case UTX1:
    case UTX2: {
        const int uart = (offset & 0xff0) == 0x900 ? 0 : 1;
        const uint16_t base = uart ? UTX2 : UTX1;
        const auto &tx = _uartTransmit[uart];
        uint8_t status = _registers[base] & 0x18; // SEND BREAK, NOCTS as written
        if (tx.fifo.empty()) status |= 0x80;                                  // FIFO EMPTY
        if (uartTransmitHalf(uart)) status |= 0x40;                            // FIFO HALF
        if (tx.fifo.size() < uartTransmitCapacity(uart)) status |= 0x20;       // TX AVAIL
        if (tx.shifting || !tx.fifo.empty()) status |= 0x04;                   // BUSY
        status |= 0x02;                                                        // CTS STAT: asserted
        _registers[base] = status;
        break;
    }
    default:
        break;
    }
}

uint8_t DragonBall::readByte(uint16_t offset) const {
    if (offset >= 0x400 && offset < 0x450 && (offset & 7) == 1) {
        // Port data: output pins read the latch, input pins the pin level.
        const int port = (offset - 0x400) / 8;
        const uint8_t direction = _registers[portOffset(port)];
        const uint8_t input = portInput ? portInput(port) : 0xff;
        return static_cast<uint8_t>((_registers[offset] & direction) | (input & ~direction));
    }
    return _registers[offset];
}

uint8_t DragonBall::read8(uint16_t offset) {
    offset &= 0xfff;
    readSpecial(offset);
    const uint8_t value = readByte(offset);
    if (onUnhandled && !isKnown(offset)) onUnhandled(offset, false, value, 1);
    return value;
}

uint16_t DragonBall::read16(uint16_t offset) {
    offset &= 0xffe;
    readSpecial(offset);
    readSpecial(offset + 1);
    const uint16_t value = static_cast<uint16_t>(readByte(offset) << 8 | readByte(offset + 1));
    if (onUnhandled && !isKnown(offset)) onUnhandled(offset, false, value, 2);
    return value;
}

// ------------------------------------------------------------------ writing

bool DragonBall::writeSpecial8(uint16_t offset, uint8_t value) {
    switch (offset) {
    case IVR:
        _registers[IVR] = value & 0xf8;
        return true;
    case UTX1:
    case UTX2:
        _registers[offset] = value & 0x18; // SEND BREAK, NOCTS; the rest is status
        return true;
    case UTX1 + 1:
    case UTX2 + 1: {
        // Into the transmit FIFO; ignored while it is full or the transmitter is off.
        const int uart = offset == UTX1 + 1 ? 0 : 1;
        const uint16_t control = get16(uartBase(uart));
        auto &tx = _uartTransmit[uart];
        if ((control & 0xa000) == 0xa000 && tx.fifo.size() < uartTransmitCapacity(uart)) tx.fifo.push_back(value);
        _registers[offset] = value;
        updateInterrupts();
        return true;
    }
    default:
        return false;
    }
}

bool DragonBall::writeSpecial16(uint16_t offset, uint16_t value) {
    switch (offset) {
    case ISR:
    case ISR + 2: {
        // Write 1 to clear an external interrupt in edge mode (MC68VZ328UM
        // 9.6.4); level-mode ones follow their pin and are not affected.
        const uint32_t clear = offset == ISR ? uint32_t{value} << 16 : value;
        _pending &= ~(clear & edgeModeSources());
        return true;
    }
    case IPR:
    case IPR + 2:
        return true;
    case TSTAT1:
    case TSTAT2: {
        const int timer = offset == TSTAT1 ? 0 : 1;
        if (_timerStatusRead[timer]) set16(offset, get16(offset) & value);
        _timerStatusRead[timer] = false;
        updateInterrupts();
        return true;
    }
    case TCN1:
    case TCN2:
        return true; // read only
    case RTCISR:
        set16(RTCISR, get16(RTCISR) & ~value);
        updateInterrupts();
        return true;
    case UTX1:
    case UTX2:
        writeSpecial8(offset, static_cast<uint8_t>(value >> 8));
        writeSpecial8(static_cast<uint16_t>(offset + 1), static_cast<uint8_t>(value));
        return true;
    case PLLFSR:
        if (get16(PLLFSR) & 0x4000) return true; // PROT: frequency locked
        set16(PLLFSR, static_cast<uint16_t>((get16(PLLFSR) & 0x8000) | (value & 0x4fff)));
        updateClock();
        return true;
    case CSA:
        set16(CSA, value);
        if (value & 1) _bootMode = false;
        return true;
    default:
        return false;
    }
}

void DragonBall::write8(uint16_t offset, uint8_t value) {
    offset &= 0xfff;
    if (offset >= 0x100 && offset < 0x120) ++_chipSelectGeneration;
    if (onUnhandled && !isKnown(offset)) onUnhandled(offset, true, value, 1);
    if (writeSpecial8(offset, value)) return;
    const uint16_t aligned = offset & 0xffe;
    // Byte writes to word registers with side effects go through the word path.
    if (aligned == ISR || aligned == ISR + 2 || aligned == TSTAT1 || aligned == TSTAT2 || aligned == RTCISR ||
        aligned == PLLFSR || aligned == CSA) {
        uint16_t word = get16(aligned);
        if (offset & 1) word = static_cast<uint16_t>((word & 0xff00) | value);
        else word = static_cast<uint16_t>((word & 0x00ff) | value << 8);
        if (aligned == ISR || aligned == ISR + 2 || aligned == RTCISR) {
            word = (offset & 1) ? value : static_cast<uint16_t>(value << 8);
        }
        writeSpecial16(aligned, word);
        updateInterrupts();
        return;
    }
    _registers[offset] = value;
    if (aligned == PLLCR) updateClock();
    if (offset >= 0x400 && offset < 0x450) portWritten(offset);
    updateInterrupts();
}

void DragonBall::write16(uint16_t offset, uint16_t value) {
    offset &= 0xffe;
    if (offset >= 0x100 && offset < 0x120) ++_chipSelectGeneration;
    if (onUnhandled && !isKnown(offset)) onUnhandled(offset, true, value, 2);
    if (!writeSpecial16(offset, value)) {
        set16(offset, value);
        if (offset == PLLCR) updateClock();
        if (offset >= 0x400 && offset < 0x450) {
            portWritten(offset);
            portWritten(offset + 1);
        }
    }
    updateInterrupts();
}

void DragonBall::portWritten(uint16_t offset) {
    const int port = (offset - 0x400) / 8;
    const int reg = (offset - 0x400) % 8;
    if (port >= portCount || reg > 1) return;
    if (onPortOutput) {
        const uint16_t base = portOffset(port);
        const uint8_t direction = _registers[base];
        const uint8_t value = static_cast<uint8_t>((_registers[base + 1] & direction) | ~direction);
        onPortOutput(port, value, direction);
    }
}

bool DragonBall::isKnown(uint16_t offset) const {
    offset &= 0xfff;
    for (const auto &entry : registerNames) {
        if (offset >= entry.offset && offset < entry.offset + 4) return true;
    }
    return false;
}

// --------------------------------------------------------------- interrupts

uint32_t DragonBall::edgeModeSources() const {
    // ICR ET1/ET2/ET3/ET6 (bits 11..8) and PDIRQEG IQEG3..0 for INT3..0.
    const uint16_t icr = get16(ICR);
    uint32_t sources = 0;
    if (icr & 0x0800) sources |= 1u << irqIrq1;
    if (icr & 0x0400) sources |= 1u << irqIrq2;
    if (icr & 0x0200) sources |= 1u << irqIrq3;
    if (icr & 0x0100) sources |= 1u << irqIrq6;
    sources |= static_cast<uint32_t>(_registers[PDIRQEG] & 0x0f) << irqInt0;
    return sources;
}

void DragonBall::setInterruptInput(int bit, bool active) {
    // `active` is the asserted state (the caller applies the polarity). Edge
    // mode latches the assertion until the ISR bit is written; level mode
    // follows the input.
    const uint32_t mask = 1u << bit;
    if (active) {
        if (!(_externalLevel & mask)) _pending |= mask;
        _externalLevel |= mask;
    }
    else {
        _externalLevel &= ~mask;
        if (!(edgeModeSources() & mask)) _pending &= ~mask;
    }
    updateInterrupts();
}

void DragonBall::updateInterrupts() {
    // Timers: compare flag with IRQEN.
    const auto timerPending = [this](uint16_t control, uint16_t status) {
        return (get16(control) & 0x0010) && (get16(status) & 0x0001);
    };
    if (timerPending(TCTL1, TSTAT1)) _pending |= 1u << irqTimer1;
    else _pending &= ~(1u << irqTimer1);
    if (timerPending(TCTL2, TSTAT2)) _pending |= 1u << irqTimer2;
    else _pending &= ~(1u << irqTimer2);

    const uint16_t rtcStatus = get16(RTCISR) & get16(RTCIENR);
    if (rtcStatus & 0x003f) _pending |= 1u << irqRtc;
    else _pending &= ~(1u << irqRtc);
    if (rtcStatus & 0xff00) _pending |= 1u << irqRealTime;
    else _pending &= ~(1u << irqRealTime);

    // UARTs (USTCNT: UEN 15, RXEN 14, TXEN 13; interrupt enables ODEN 7,
    // RXFE 5, RXHE 4, RXRE 3, TXEE 2, TXHE 1, TXAE 0).
    for (int uart = 0; uart < 2; ++uart) {
        const uint16_t control = get16(uartBase(uart));
        auto &tx = _uartTransmit[uart];
        // Clearing TXEN (or UEN) flushes the FIFO; a character being sent is finished.
        if ((control & 0xa000) != 0xa000) tx.fifo.clear();
        const size_t pending = _uartReceive[uart].size();
        const size_t capacity = uart ? 64 : 12;
        bool active = false;
        if (control & 0x8000) {
            if ((control & 0x4000) && (((control & 0x0008) && pending) || ((control & 0x0010) && uartReceiveHalf(uart)) ||
                                       ((control & 0x0020) && pending >= capacity) ||
                                       ((control & 0x0080) && uartOldData(uart)))) {
                active = true;
            }
            if ((control & 0x2000) && (((control & 0x0004) && tx.fifo.empty()) ||
                                       ((control & 0x0002) && uartTransmitHalf(uart)) ||
                                       ((control & 0x0001) && tx.fifo.size() < uartTransmitCapacity(uart)))) {
                active = true;
            }
        }
        const uint32_t bit = 1u << (uart ? irqUart2 : irqUart1);
        if (active) _pending |= bit;
        else _pending &= ~bit;
    }

    // INT3..0 on PD3..0 (MC68VZ328UM 10.4.5.3): enabled by PDIRQEN, active
    // high when the PDPOL bit is 0 and low when it is 1; PDIRQEG selects edge
    // mode, where the assertion stays latched until the ISR bit is written.
    const uint8_t intEnable = _registers[PDIRQEN] & 0x0f;
    if (intEnable || _intActive) {
        const uint8_t pins = portInput ? portInput(portD) : 0xff;
        const uint8_t active = static_cast<uint8_t>((pins ^ _registers[PDPOL]) & intEnable);
        const uint8_t edge = _registers[PDIRQEG];
        for (int n = 0; n < 4; ++n) {
            const uint8_t bit = static_cast<uint8_t>(1u << n);
            const uint32_t source = 1u << (irqInt0 + n);
            if (edge & bit) {
                if ((active & bit) && !(_intActive & bit)) _pending |= source;
            } else if (active & bit) {
                _pending |= source;
            } else if (!(_externalLevel & source)) {
                _pending &= ~source;
            }
        }
        _intActive = active;
    }

    // Keyboard interrupt: a port D input pin enabled in PDKBEN is low.
    const uint8_t keyboardEnable = _registers[PDKBEN] & static_cast<uint8_t>(~_registers[PDDIR]);
    const uint8_t pins = keyboardEnable ? (portInput ? portInput(portD) : 0xff) : 0xff;
    if (keyboardEnable & static_cast<uint8_t>(~pins)) _pending |= 1u << irqKeyboard;
    else if (!(_externalLevel & (1u << irqKeyboard))) _pending &= ~(1u << irqKeyboard);

    set32(IPR, _pending);
    set32(ISR, _pending & ~get32(IMR));
}

void DragonBall::inputsChanged() {
    updateInterrupts();
}

int DragonBall::interruptLevel() const {
    const uint32_t active = _pending & ~get32(IMR) & 0x00ffffffu;
    if (!active) return 0;
    const uint16_t ilcr = get16(ILCR);
    int level = 0;
    for (int bit = 0; bit < 24; ++bit) {
        if (!(active & (1u << bit))) continue;
        int bitLevel = fixedLevel(bit);
        if (bit == irqSpi1) bitLevel = (ilcr >> 12) & 7;
        else if (bit == irqUart2) bitLevel = (ilcr >> 8) & 7;
        else if (bit == irqPwm2) bitLevel = (ilcr >> 4) & 7;
        else if (bit == irqTimer2) bitLevel = ilcr & 7;
        if (bitLevel > level) level = bitLevel;
    }
    return level;
}

uint8_t DragonBall::interruptVector(int level) const {
    const uint8_t ivr = _registers[IVR];
    if (ivr == 0) return 0x0f; // uninitialized interrupt
    return static_cast<uint8_t>(ivr | (level & 7));
}

// -------------------------------------------------------------------- timing

void DragonBall::tickTimer(int index, int cycles) {
    const uint16_t base = static_cast<uint16_t>(index ? TCTL2 : TCTL1);
    const uint16_t control = get16(base);
    if (!(control & 1)) return;
    const int source = (control >> 1) & 7;
    int64_t ticks = 0;
    if (source == 1) ticks = cycles;
    else if (source == 2) ticks = cycles; // divided by 16 below
    else return;                          // stopped, or CLK32 ticks (counted in tick())
    int64_t divider = int64_t{get16(base + 2) & 0xffu} + 1; // TPRER: PRESCALER is bits 7-0
    if (source == 2) divider *= 16;
    _timerPrescale[index] += ticks;
    while (_timerPrescale[index] >= divider) {
        _timerPrescale[index] -= divider;
        uint16_t counter = get16(base + 8);
        const uint16_t compare = get16(base + 4);
        if (counter == compare) {
            set16(base + 0xa, get16(base + 0xa) | 1);
            counter = (control & 0x0100) ? static_cast<uint16_t>(counter + 1) : 0;
        }
        else {
            ++counter;
        }
        set16(base + 8, counter);
    }
}

void DragonBall::tickRtc() {
    // One CLK32 tick: real-time interrupt taps and the 1 Hz counter.
    const uint16_t control = get16(RTCCTL);
    if (!(control & 0x0080)) return;
    ++_rtcSubsecond;
    uint16_t status = get16(RTCISR);
    // RIS0 = 4 Hz ... RIS7 = 512 Hz.
    for (int i = 0; i < 8; ++i) {
        const uint32_t period = clock32 / (4u << i);
        if (_rtcSubsecond % period == 0) status |= static_cast<uint16_t>(0x100 << i);
    }
    if (_rtcSubsecond >= clock32) {
        _rtcSubsecond = 0;
        status |= 0x0010; // 1 Hz
        uint32_t time = get32(RTCTIME);
        uint32_t seconds = time & 0x3f;
        uint32_t minutes = (time >> 16) & 0x3f;
        uint32_t hours = (time >> 24) & 0x1f;
        if (++seconds >= 60) {
            seconds = 0;
            status |= 0x0002; // MIN
            if (++minutes >= 60) {
                minutes = 0;
                status |= 0x0020; // HR
                if (++hours >= 24) {
                    hours = 0;
                    status |= 0x0008; // DAY
                    set16(DAYR, static_cast<uint16_t>((get16(DAYR) + 1) & 0x1ff));
                }
            }
        }
        set32(RTCTIME, (hours << 24) | (minutes << 16) | seconds);
        if (get32(RTCTIME) == get32(RTCALRM)) status |= 0x0004;
    }
    set16(RTCISR, status);
}

void DragonBall::tick(int cycles) {
    // Called after every instruction: the common idle cases are checked here.
    for (int uart = 0; uart < 2; ++uart) {
        const auto &tx = _uartTransmit[uart];
        if (!tx.shifting && tx.fifo.empty() && _uartReceive[uart].empty()) _uartIdleCycles[uart] += cycles;
        else tickUart(uart, cycles);
    }
    bool timerChanged = false;
    for (int index = 0; index < 2; ++index) {
        const uint16_t base = static_cast<uint16_t>(index ? TCTL2 : TCTL1);
        const uint16_t control = get16(base);
        const int source = (control >> 1) & 7;
        if (!(control & 1) || (source != 1 && source != 2)) continue; // stopped or counting CLK32 below
        const uint16_t status = get16(base + 0xa);
        tickTimer(index, cycles);
        timerChanged |= get16(base + 0xa) != status;
    }
    const int64_t period = _systemClock / clock32;
    _clock32Accumulator += cycles;
    bool changed = false;
    while (_clock32Accumulator >= period) {
        _clock32Accumulator -= period;
        ++_clock32Ticks;
        for (int index = 0; index < 2; ++index) {
            const uint16_t base = static_cast<uint16_t>(index ? TCTL2 : TCTL1);
            const uint16_t control = get16(base);
            if ((control & 1) && ((control >> 1) & 7) >= 4) {
                // Same counting as tickTimer with one prescaler input.
                ++_timerPrescale[index];
                const int64_t divider = int64_t{get16(base + 2) & 0xffu} + 1;
                if (_timerPrescale[index] >= divider) {
                    _timerPrescale[index] = 0;
                    uint16_t counter = get16(base + 8);
                    if (counter == get16(base + 4)) {
                        set16(base + 0xa, get16(base + 0xa) | 1);
                        counter = (control & 0x0100) ? static_cast<uint16_t>(counter + 1) : 0;
                    }
                    else {
                        ++counter;
                    }
                    set16(base + 8, counter);
                }
            }
        }
        tickRtc();
        changed = true;
    }
    if (changed || timerChanged) updateInterrupts();
}

void DragonBall::tickClock32Only(int cycles) {
    const int64_t period = _systemClock / clock32;
    _clock32Accumulator += cycles;
    while (_clock32Accumulator >= period) {
        _clock32Accumulator -= period;
        ++_clock32Ticks;
        tickRtc();
    }
}

void DragonBall::receiveUart(int uart, uint8_t value) {
    uart &= 1;
    if (!uartReceiverOn(uart)) return;
    auto &fifo = _uartReceive[uart];
    if (fifo.size() < (uart ? 64u : 12u)) fifo.push_back(value);
    else _uartOverrun[uart] = true;
    _uartIdleCycles[uart] = 0;
    updateInterrupts();
}

bool DragonBall::uartReceiverOn(int uart) const {
    return (get16(uartBase(uart & 1)) & 0xc000) == 0xc000;
}

size_t DragonBall::uartTransmitPending(int uart) const {
    const auto &tx = _uartTransmit[uart & 1];
    return tx.fifo.size() + (tx.shifting ? 1 : 0);
}

bool DragonBall::uartIrda(int uart) const {
    return get16(static_cast<uint16_t>(uart ? UMISC2 : UMISC1)) & 0x0020;
}

double DragonBall::uartBaudRate(int uart) const {
    // UBAUD: BAUD SRC 11 (UCLK pin, not modelled), DIVIDE 10..8 (2^n),
    // PRESCALER 7..0 (divide by 65 - PRESCALER). NIPR: PRESEL 15 selects the
    // non-integer prescaler instead: 2^(SELECT + 1) x (1 + STEP / 256).
    const uint16_t baud = get16(static_cast<uint16_t>(uart ? UBAUD2 : UBAUD1));
    const uint16_t nipr = get16(static_cast<uint16_t>(uart ? NIPR2 : NIPR1));
    double prescale;
    if (nipr & 0x8000) {
        const int select = (nipr >> 8) & 7;
        prescale = static_cast<double>(2 << select) * (1.0 + (nipr & 0xff) / 256.0);
    } else {
        prescale = 65.0 - (baud & 0xff);
        if (prescale < 1) prescale = 1;
    }
    const double divide = static_cast<double>(1 << ((baud >> 8) & 7));
    return static_cast<double>(_systemClock) / prescale / divide / 16.0;
}

int64_t DragonBall::uartCharacterCycles(int uart) const {
    const uint16_t control = get16(uartBase(uart));
    int bits = 1 + ((control & 0x0100) ? 8 : 7) + ((control & 0x0800) ? 1 : 0) + ((control & 0x0200) ? 2 : 1);
    const double bitCycles = static_cast<double>(_systemClock) / uartBaudRate(uart);
    return static_cast<int64_t>(bitCycles * bits + 0.5);
}

bool DragonBall::uartTransmitHalf(int uart) const {
    const size_t used = _uartTransmit[uart].fifo.size();
    if (uart == 0) return used < 4; // UART 1: fewer than 4 bytes left
    const int level = (get16(HMARK) >> 8) & 0xf;  // UART 2: empty slots >= 4 x level
    return level != 0 && uartTransmitCapacity(1) - used >= static_cast<size_t>(4 * level);
}

bool DragonBall::uartReceiveHalf(int uart) const {
    const size_t used = _uartReceive[uart].size();
    if (uart == 0) return used >= 8; // UART 1: no more than 4 empty slots
    const int level = get16(HMARK) & 0xf; // UART 2: bytes received >= 4 x level
    return level != 0 && used >= static_cast<size_t>(4 * level);
}

bool DragonBall::uartOldData(int uart) const {
    // Data waiting and the line idle for more than 30 bit times.
    if (_uartReceive[uart].empty()) return false;
    const double bitCycles = static_cast<double>(_systemClock) / uartBaudRate(uart);
    return static_cast<double>(_uartIdleCycles[uart]) > 30 * bitCycles;
}

void DragonBall::tickUart(int uart, int cycles) {
    auto &tx = _uartTransmit[uart];
    if (!tx.shifting && tx.fifo.empty() && _uartReceive[uart].empty()) {
        // Nothing to send and no data waiting (so OLD DATA cannot change).
        _uartIdleCycles[uart] += cycles;
        return;
    }
    const bool wasOld = uartOldData(uart);
    _uartIdleCycles[uart] += cycles;
    bool changed = wasOld != uartOldData(uart);
    int64_t left = cycles;
    while (left > 0 && (tx.shifting || !tx.fifo.empty())) {
        if (!tx.shifting) {
            tx.byte = tx.fifo.front();
            tx.fifo.pop_front();
            tx.shifting = true;
            tx.remaining = uartCharacterCycles(uart);
            changed = true;
        }
        const int64_t step = std::min(left, tx.remaining);
        tx.remaining -= step;
        left -= step;
        if (tx.remaining <= 0) {
            tx.shifting = false;
            if (onUartTransmit) onUartTransmit(uart, tx.byte);
        }
    }
    if (changed) updateInterrupts();
}

} // namespace matneo
