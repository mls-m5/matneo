#include "keymap.h"
#include "machine.h"
#include "mls-unit-test/unittest.h"

#include <cmath>
#include <initializer_list>
#include <vector>

namespace {
using namespace matneo;

// Flash image with vectors and a program at $400100 (flash offset $100).
std::vector<uint8_t> flashWithProgram(std::initializer_list<uint16_t> program) {
    std::vector<uint8_t> flash(0x400000, 0xff);
    const uint8_t vectors[] = {0x00, 0x07, 0xff, 0xf0, 0x00, 0x40, 0x01, 0x00};
    for (size_t i = 0; i < sizeof vectors; ++i) flash[i] = vectors[i];
    size_t offset = 0x100;
    for (auto word : program) {
        flash[offset++] = static_cast<uint8_t>(word >> 8);
        flash[offset++] = static_cast<uint8_t>(word);
    }
    return flash;
}

// The chip-select setup of the Small ROM: flash at $400000, RAM at 0.
const std::initializer_list<uint16_t> chipSelectSetup = {
    0x31fc, 0x0200, 0xf100, // move.w #$0200,$f100.w  CSGBA
    0x31fc, 0x0189, 0xf110, // move.w #$0189,$f110.w  CSA
    0x31fc, 0x0000, 0xf102, // move.w #$0000,$f102.w  CSGBB
    0x31fc, 0x0085, 0xf112, // move.w #$0085,$f112.w  CSB
    0x31fc, 0x0800, 0xf104, // move.w #$0800,$f104.w  CSGBC
    0x31fc, 0x0011, 0xf114, // move.w #$0011,$f114.w  CSC
};

} // namespace

TEST_SUIT_BEGIN(Machine)

TEST_CASE("reset reads the vectors from flash through the boot chip select") {
    Machine machine;
    machine.setFlash(flashWithProgram({0x4e71}));
    machine.reset();
    EXPECT_EQ(machine.cpu().pc(), 0x400100u);
    EXPECT_EQ(machine.cpu().a(7), 0x7fff0u);
    EXPECT_TRUE(machine.dragonBall().bootMode());
}

TEST_CASE("chip selects map RAM at 0 and flash at $400000") {
    Machine machine;
    std::vector<uint16_t> program{chipSelectSetup};
    program.insert(program.end(), {0x7042, 0x11c0, 0x0100}); // moveq #$42,d0; move.b d0,$100.w
    std::vector<uint8_t> flash(0x400000, 0xff);
    {
        auto image = flashWithProgram({});
        flash = image;
        size_t offset = 0x100;
        for (auto word : program) {
            flash[offset++] = static_cast<uint8_t>(word >> 8);
            flash[offset++] = static_cast<uint8_t>(word);
        }
    }
    machine.setFlash(flash);
    machine.reset();
    for (int i = 0; i < 8; ++i) machine.step();
    EXPECT_FALSE(machine.dragonBall().bootMode());
    EXPECT_EQ(machine.ram()[0x100], 0x42);
    uint32_t offset = 0;
    EXPECT_TRUE(machine.decode(0x400010, offset) == machine::Device::Flash);
    EXPECT_EQ(offset, 0x10u);
    EXPECT_TRUE(machine.decode(0x1008001, offset) == machine::Device::LcdLeft);
    EXPECT_EQ(offset, 1u);
}

TEST_CASE("port D reads the columns of the rows driven low") {
    Machine machine;
    machine.setFlash(flashWithProgram({0x4e71}));
    machine.reset();
    auto &db = machine.dragonBall();
    machine.setKey(12, 2, true); // A: row 12 = PK5
    EXPECT_EQ(db.read8(dragonball::PDDIR + 1), 0xff);
    db.write8(dragonball::PKDIR + 1, 0x00); // PKDATA low
    db.write8(dragonball::PKDIR, 0x20);     // drive PK5
    EXPECT_EQ(db.read8(dragonball::PDDIR + 1), 0xfb);
    db.write8(dragonball::PKDIR, 0x10); // another row
    EXPECT_EQ(db.read8(dragonball::PDDIR + 1), 0xff);
}

TEST_CASE("timer 1 on CLK32 raises a level 6 interrupt") {
    Machine machine;
    machine.setFlash(flashWithProgram({0x4e71}));
    machine.reset();
    auto &db = machine.dragonBall();
    db.write16(dragonball::IMR + 2, 0xfffd); // unmask timer 1
    db.write16(dragonball::TPRER1, 0);
    db.write16(dragonball::TCMP1, 3);
    db.write16(dragonball::TCTL1, 0x0019); // CLK32, IRQ enable, enable
    EXPECT_EQ(db.interruptLevel(), 0);
    db.tick(static_cast<int>(db.systemClock() / 32768 * 5));
    EXPECT_EQ(db.interruptLevel(), 6);
    db.write8(dragonball::IVR, 0x40);
    EXPECT_EQ(db.interruptVector(6), 0x46);
}

TEST_CASE("watchPc reports when an instruction at the address is about to run") {
    Machine machine;
    machine.setFlash(flashWithProgram({0x4e71, 0x4e71, 0x4e71, 0x4e71}));
    machine.reset();
    machine.watchPc(0x400104); // the third nop
    machine.step();
    machine.step();
    EXPECT_FALSE(machine.watchHit());
    machine.step();
    EXPECT_TRUE(machine.watchHit());
    machine.watchPc(0x400104); // watching again clears the hit
    EXPECT_FALSE(machine.watchHit());
    machine.unwatchPc();
    machine.step();
    EXPECT_FALSE(machine.watchHit());
}

TEST_CASE("the timer prescaler uses TPRER bits 7-0 only") {
    Machine machine;
    machine.setFlash(flashWithProgram({0x4e71}));
    machine.reset();
    auto &db = machine.dragonBall();
    db.write16(dragonball::IMR + 2, 0xfffd);
    db.write16(dragonball::TPRER1, 0x0100); // bits 15-8 are not used: divide by 1
    db.write16(dragonball::TCMP1, 9);
    db.write16(dragonball::TCTL1, 0x0013); // SYSCLK, IRQ enable, enable
    db.tick(11);
    EXPECT_EQ(db.interruptLevel(), 6);
}

TEST_CASE("an edge-mode IRQ1 is cleared by an ISR write even while the pin stays asserted") {
    Machine machine;
    machine.setFlash(flashWithProgram({0x4e71}));
    machine.reset();
    auto &db = machine.dragonBall();
    db.write16(dragonball::IMR, 0xfffe); // unmask IRQ1 (bit 16)
    db.write16(dragonball::ICR, 0x0800); // ET1: edge
    db.setInterruptInput(dragonball::irqIrq1, true);
    EXPECT_EQ(db.interruptLevel(), 1);
    db.write16(dragonball::ISR, 0x0001);
    EXPECT_EQ(db.interruptLevel(), 0); // no new edge
    // Level mode: the write has no effect while the pin is asserted.
    db.write16(dragonball::ICR, 0x0000);
    db.setInterruptInput(dragonball::irqIrq1, false);
    db.setInterruptInput(dragonball::irqIrq1, true);
    db.write16(dragonball::ISR, 0x0001);
    EXPECT_EQ(db.interruptLevel(), 1);
    db.setInterruptInput(dragonball::irqIrq1, false);
    EXPECT_EQ(db.interruptLevel(), 0);
}

TEST_CASE("INT0 on PD0 follows PDIRQEN, PDPOL and PDIRQEG") {
    Machine machine;
    machine.setFlash(flashWithProgram({0x4e71}));
    machine.reset();
    auto &db = machine.dragonBall();
    machine.setPortInput(dragonball::portD, 0xfe); // PD0 low
    db.write16(dragonball::IMR + 2, 0xfeff);        // unmask INT0 (bit 8)
    db.write8(dragonball::PDIRQEN, 0x01);
    EXPECT_EQ(db.interruptLevel(), 0); // PDPOL 0: active high
    machine.setPortInput(dragonball::portD, 0xff);
    EXPECT_EQ(db.interruptLevel(), 4);
    machine.setPortInput(dragonball::portD, 0xfe);
    EXPECT_EQ(db.interruptLevel(), 0); // level mode follows the pin
    db.write8(dragonball::PDPOL, 0x01); // active low
    EXPECT_EQ(db.interruptLevel(), 4);
    // Edge mode, active high: the rising edge latches until the ISR write.
    db.write8(dragonball::PDPOL, 0x00);
    db.write8(dragonball::PDIRQEG, 0x01);
    machine.setPortInput(dragonball::portD, 0xff);
    EXPECT_EQ(db.interruptLevel(), 4);
    machine.setPortInput(dragonball::portD, 0xfe);
    EXPECT_EQ(db.interruptLevel(), 4); // still latched
    machine.setPortInput(dragonball::portD, 0xff);
    db.write16(dragonball::ISR + 2, 0x0100);
    EXPECT_EQ(db.interruptLevel(), 0); // cleared; the pin is high but there is no new edge
}

TEST_CASE("the RTC keeps counting while the Neo is off and survives power on") {
    Machine machine;
    machine.setFlash(flashWithProgram({0x4e71}));
    machine.reset();
    auto &db = machine.dragonBall();
    db.write16(dragonball::RTCTIME, 0x0102); // 01:02:05
    db.write16(dragonball::RTCTIME + 2, 0x0005);
    db.write16(dragonball::DAYR, 7);
    machine.powerOff();
    for (int i = 0; i < 2100; ++i) machine.step(); // about 1 ms each: a little over 2 s
    machine.powerOn();
    EXPECT_EQ(int{db.peek8(dragonball::RTCTIME + 3)}, 7);
    EXPECT_EQ(int{db.peek8(dragonball::RTCTIME + 1)}, 2);
    EXPECT_EQ(int{db.peek8(dragonball::DAYR + 1)}, 7);
}

TEST_CASE("with SCR DMAP set the registers also appear at $00FFF000") {
    Machine machine;
    machine.setFlash(flashWithProgram({0x4e71}));
    machine.reset();
    EXPECT_EQ(machine.read8(0x00fff000), 0x1c); // SCR at reset, DMAP = 1
    machine.write8(0x00fff431, 0x5a);           // PGDATA through the mirror
    EXPECT_EQ(machine.dragonBall().peek8(0x431), 0x5a); // PGDATA
    machine.write8(0xfffff000, 0x18); // DMAP off
    EXPECT_TRUE(machine.read8(0x00fff000) != 0x18);
}

TEST_CASE("UART 2 (IR) receive FIFO and transmit callback") {
    Machine machine;
    machine.setFlash(flashWithProgram({0x4e71}));
    machine.reset();
    auto &db = machine.dragonBall();
    std::vector<uint8_t> sent;
    db.onUartTransmit = [&](int uart, uint8_t value) {
        if (uart == 1) sent.push_back(value);
    };
    db.write16(dragonball::USTCNT2, 0xe008); // enable, RX, TX, RX ready interrupt
    db.write16(dragonball::IMR, 0x00ff);
    db.write16(dragonball::IMR + 2, 0xefff); // unmask UART 2
    db.write8(dragonball::UTX2 + 1, 0x55);
    EXPECT_EQ(sent.size(), 0u); // still being shifted out
    db.tick(static_cast<int>(db.uartCharacterCycles(1)));
    EXPECT_EQ(sent.size(), 1u);
    EXPECT_EQ(db.interruptLevel(), 0);
    db.receiveUart(1, 0xc0);
    db.receiveUart(1, 0x01);
    EXPECT_EQ(db.interruptLevel(), 5); // ILCR reset value: UART 2 at level 5
    EXPECT_EQ((db.read16(dragonball::URX2) & 0x20ff), 0x20c0);
    EXPECT_EQ((db.read16(dragonball::URX2) & 0x20ff), 0x2001);
    EXPECT_EQ((db.read16(dragonball::URX2) & 0x2000), 0);
    EXPECT_EQ(db.interruptLevel(), 0);
}

TEST_CASE("UART baud rate from UBAUD and NIPR as the Neo OS programs them") {
    Machine machine;
    machine.setFlash(flashWithProgram({0x4e71}));
    machine.reset();
    auto &db = machine.dragonBall();
    db.write16(dragonball::USTCNT2, 0xe100); // 8 bits, 1 stop: 10 bits per character
    db.write16(dragonball::UBAUD2, 0x0326);  // divide 8, prescaler 65 - 38 = 27
    const double clock = db.systemClock();
    EXPECT_TRUE(std::abs(db.uartBaudRate(1) - clock / 8 / 27 / 16) <= 0.5); // 9596 at 33.16 MHz
    db.write16(dragonball::UBAUD2, 0x0126); // divide 2
    EXPECT_TRUE(std::abs(db.uartBaudRate(1) - clock / 2 / 27 / 16) <= 0.5); // 38382
    EXPECT_TRUE(std::abs(static_cast<double>(db.uartCharacterCycles(1)) - (clock / (clock / 2 / 27 / 16) * 10)) <= 2.0);
    db.write16(dragonball::NIPR2, 0x8420); // non-integer: 32 x (1 + 32/256) = 36
    EXPECT_TRUE(std::abs(db.uartBaudRate(1) - (clock / 36 / 2 / 16)) <= 1.0);
}

TEST_CASE("UART transmit FIFO drains at the baud rate with status bits and interrupts") {
    Machine machine;
    machine.setFlash(flashWithProgram({0x4e71}));
    machine.reset();
    auto &db = machine.dragonBall();
    std::vector<uint8_t> sent;
    db.onUartTransmit = [&](int uart, uint8_t value) {
        if (uart == 1) sent.push_back(value);
    };
    db.write16(dragonball::UBAUD2, 0x0126);
    db.write16(dragonball::IMR, 0x00ff);
    db.write16(dragonball::IMR + 2, 0xefff);
    db.write16(dragonball::USTCNT2, 0xe104); // TX empty interrupt
    EXPECT_EQ(db.interruptLevel(), 5);       // empty FIFO: interrupt at once
    EXPECT_EQ((db.read16(dragonball::UTX2) & 0xe400), 0xe000); // EMPTY, HALF, AVAIL, not BUSY
    for (uint8_t i = 0; i < 70; ++i) db.write8(dragonball::UTX2 + 1, i); // 6 too many: ignored
    EXPECT_EQ(db.uartTransmitPending(1), 64u);
    EXPECT_EQ(db.interruptLevel(), 0);
    EXPECT_EQ((db.read16(dragonball::UTX2) & 0xe400), 0x0400); // full and busy
    const auto character = static_cast<int>(db.uartCharacterCycles(1));
    db.tick(character * 3 + character / 2);
    EXPECT_EQ(sent.size(), 3u);
    EXPECT_EQ((db.read16(dragonball::UTX2) & 0x2000), 0x2000); // room again
    db.tick(character * 61);
    EXPECT_EQ(sent.size(), 64u);
    EXPECT_EQ(sent.back(), 63);
    EXPECT_EQ(db.interruptLevel(), 5);
    // Clearing TXEN flushes the FIFO.
    db.write8(dragonball::UTX2 + 1, 0xaa);
    db.write16(dragonball::USTCNT2, 0xc104);
    EXPECT_EQ(db.uartTransmitPending(1), 0u);
}

TEST_CASE("UART receive: off receiver ignores bytes, OLD DATA after 30 idle bit times") {
    Machine machine;
    machine.setFlash(flashWithProgram({0x4e71}));
    machine.reset();
    auto &db = machine.dragonBall();
    db.receiveUart(1, 0x11);
    EXPECT_EQ(db.uartReceivePending(1), 0u);
    db.write16(dragonball::UBAUD2, 0x0126);
    db.write16(dragonball::USTCNT2, 0xc100);
    db.receiveUart(1, 0x22);
    EXPECT_EQ(db.uartReceivePending(1), 1u);
    db.tick(static_cast<int>(db.uartCharacterCycles(1) * 4));
    EXPECT_EQ((db.read16(dragonball::URX2) & 0x30ff), 0x3022); // DATA READY + OLD DATA
}

TEST_CASE("UART: a reset drops the byte being sent and the queued ones") {
    DragonBall uart;
    uart.reset();
    int sent = 0;
    uart.onUartTransmit = [&](int, uint8_t) { ++sent; };
    uart.write16(dragonball::USTCNT2, 0xe100); // UART, RX, TX, 8 bits
    uart.write8(dragonball::UTX2 + 1, 'A');
    uart.write8(dragonball::UTX2 + 1, 'B');
    uart.tick(100); // 'A' is being shifted out, 'B' waits
    EXPECT_EQ(sent, 0);
    uart.reset();
    uart.tick(1000000);
    EXPECT_EQ(sent, 0);
    EXPECT_EQ(uart.uartTransmitPending(1), 0u);
}

TEST_CASE("a falling edge on PG2 switches the power off; power on is a reset") {
    Machine machine;
    // move.b #4,$f431.w (PGDATA); move.b #4,$f430.w (PGDIR); move.b #0,$f431.w
    machine.setFlash(flashWithProgram({0x11fc, 0x0004, 0xf431, 0x11fc, 0x0004, 0xf430, 0x11fc, 0x0000, 0xf431}));
    machine.reset();
    int offCalls = 0;
    machine.onPowerOff = [&] { ++offCalls; };
    machine.step();
    machine.step();
    EXPECT_FALSE(machine.poweredOff()); // PG2 high as an output: on
    machine.step();
    EXPECT_TRUE(machine.poweredOff());
    EXPECT_EQ(offCalls, 1);
    const uint64_t instructions = machine.cpu().instructionCount();
    EXPECT_TRUE(machine.step() > 0); // time passes, nothing runs
    EXPECT_EQ(machine.cpu().instructionCount(), instructions);
    machine.powerOn();
    EXPECT_FALSE(machine.poweredOff());
    EXPECT_EQ(machine.cpu().pc(), 0x400100u);
}

TEST_CASE("battery sense: PM5 rises 26 cycles per count after PM4 falls") {
    Machine machine;
    machine.setFlash(flashWithProgram({0x60fe})); // bra.s * (the CPU just spins)
    machine.reset();
    const auto pm5 = [&] { return (machine.read8(0xfffff449) & 0x20) != 0; };
    EXPECT_TRUE(pm5()); // idle: high
    // 4500 mV: the OS computes 7881064 / n + 997, so n = 2249 passes of 26 cycles.
    machine.write8(0xfffff449, 0x10); // PM4 high: the capacitor charges
    EXPECT_FALSE(pm5());
    machine.write8(0xfffff449, 0x00); // PM4 low: the count starts
    EXPECT_FALSE(pm5());
    machine.run(2249 * 26 - 40);
    EXPECT_FALSE(pm5());
    machine.run(60);
    EXPECT_TRUE(pm5());
    // A lower voltage takes longer: 3400 mV, n = 3279.
    machine.setBatteryMillivolts(3400);
    machine.write8(0xfffff449, 0x10);
    pm5();
    machine.write8(0xfffff449, 0x00);
    pm5();
    machine.run(2249 * 26 + 60);
    EXPECT_FALSE(pm5());
    machine.run((3279 - 2249) * 26);
    EXPECT_TRUE(pm5());
}

TEST_CASE("PC keys map to Neo matrix positions") {
    const auto a = keymap::positionForUsage(0x04);
    EXPECT_TRUE(a.has_value());
    EXPECT_EQ(a->row, 12);
    EXPECT_EQ(a->column, 2);
    EXPECT_EQ(keymap::keyName({9, 2}), "Enter");
    EXPECT_FALSE(keymap::positionForUsage(0x68).has_value());
    // The printed labels name the same positions as the HID names.
    const auto print = keymap::positionForName("print");
    const auto f9 = keymap::positionForName("F9");
    EXPECT_TRUE(print && f9 && print->row == f9->row && print->column == f9->column);
    const auto file1 = keymap::positionForName("File 1");
    EXPECT_TRUE(file1 && file1->row == 11 && file1->column == 4);
    EXPECT_EQ(keymap::keyName(*file1), "F1");
}

TEST_SUIT_END
