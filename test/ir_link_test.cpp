#include "dragonball.h"
#include "ir_link.h"
#include "ir_receiver.h"
#include "ir_socket.h"
#include "machine.h"
#include "mls-unit-test/unittest.h"

#include <filesystem>
#include <string>
#include <unistd.h>
#include <vector>

namespace {
using namespace matneo;

// UART 2 as the Neo OS sets it up for IrDA at 9600 baud: 8N1, IrDA, RX and TX on.
void irdaSetup(DragonBall &db, uint16_t baud = 0x0326) {
    db.write16(dragonball::UBAUD2, baud);
    db.write16(dragonball::UMISC2, 0x00a8); // RTSCONT, IRDAEN, RXPOL
    db.write16(dragonball::USTCNT2, 0xe100);
}

std::vector<uint8_t> resetFlash() {
    std::vector<uint8_t> flash(0x400000, 0xff);
    const uint8_t vectors[] = {0x00, 0x07, 0xff, 0xf0, 0x00, 0x40, 0x01, 0x00};
    for (size_t i = 0; i < sizeof vectors; ++i) flash[i] = vectors[i];
    flash[0x100] = 0x4e; // nop
    flash[0x101] = 0x71;
    return flash;
}

std::string socketPath() {
    return (std::filesystem::temp_directory_path() / ("matneo-ir-test-" + std::to_string(getpid()))).string();
}

} // namespace

TEST_SUIT_BEGIN(IrLink)

TEST_CASE("a byte sent by A arrives in B's receive FIFO after one character time") {
    Machine a, b;
    a.setFlash(resetFlash());
    b.setFlash(resetFlash());
    a.reset();
    b.reset();
    irdaSetup(a.dragonBall());
    irdaSetup(b.dragonBall());
    IrLink link{a, b};
    std::vector<int> directions;
    link.onByte = [&](int from, uint8_t, bool delivered) {
        if (delivered) directions.push_back(from);
    };
    a.dragonBall().write8(dragonball::UTX2 + 1, 0xc0);
    EXPECT_EQ(b.dragonBall().uartReceivePending(1), 0u);
    a.dragonBall().tick(static_cast<int>(a.dragonBall().uartCharacterCycles(1)));
    EXPECT_EQ(b.dragonBall().uartReceivePending(1), 1u);
    EXPECT_EQ((b.dragonBall().read16(dragonball::URX2) & 0x20ff), 0x20c0);
    b.dragonBall().write8(dragonball::UTX2 + 1, 0xc1);
    b.dragonBall().tick(static_cast<int>(b.dragonBall().uartCharacterCycles(1)));
    EXPECT_EQ(a.dragonBall().uartReceivePending(1), 1u);
    ASSERT_EQ(directions.size(), 2u);
    EXPECT_EQ(directions[0], 0);
    EXPECT_EQ(directions[1], 1);
    EXPECT_EQ(link.delivered(), 2u);
}

TEST_CASE("bytes are lost when the baud rates differ or the receiver is off") {
    Machine a, b;
    a.setFlash(resetFlash());
    b.setFlash(resetFlash());
    a.reset();
    b.reset();
    irdaSetup(a.dragonBall(), 0x0326);  // 9600
    irdaSetup(b.dragonBall(), 0x0126);  // 38400
    IrLink link{a, b};
    a.dragonBall().write8(dragonball::UTX2 + 1, 0x55);
    a.dragonBall().tick(static_cast<int>(a.dragonBall().uartCharacterCycles(1)));
    EXPECT_EQ(b.dragonBall().uartReceivePending(1), 0u);
    EXPECT_EQ(link.lost(), 1u);
    irdaSetup(b.dragonBall(), 0x0326);
    b.dragonBall().write16(dragonball::USTCNT2, 0xa100); // receiver off
    a.dragonBall().write8(dragonball::UTX2 + 1, 0x55);
    a.dragonBall().tick(static_cast<int>(a.dragonBall().uartCharacterCycles(1)));
    EXPECT_EQ(link.lost(), 2u);
    EXPECT_FALSE(IrLink::compatible(a.dragonBall(), b.dragonBall()));
}

TEST_CASE("the link keeps the machines' own transmit handlers and restores them") {
    Machine a, b;
    int calls = 0;
    a.dragonBall().onUartTransmit = [&](int, uint8_t) { ++calls; };
    {
        IrLink link{a, b};
        a.setFlash(resetFlash());
        a.reset();
        irdaSetup(a.dragonBall());
        a.dragonBall().write8(dragonball::UTX2 + 1, 0x01);
        a.dragonBall().tick(static_cast<int>(a.dragonBall().uartCharacterCycles(1)));
        EXPECT_EQ(calls, 1);
    }
    a.dragonBall().onUartTransmit(1, 0); // the original handler is back
    EXPECT_EQ(calls, 2);
}

TEST_CASE("IR receiver: queued bytes go into UART 2 one character time apart") {
    Machine machine;
    machine.setFlash(resetFlash());
    machine.reset();
    DragonBall &uart = machine.dragonBall();
    irdaSetup(uart);
    IrReceiver receiver;
    const double baud = uart.uartBaudRate(1);
    const double character = 10 / baud;
    for (uint8_t value : {0xc0, 0x01, 0xc1}) receiver.push(value, baud, true);
    receiver.deliver(uart, 0.5 * character);
    EXPECT_EQ(uart.uartReceivePending(1), 0u);
    receiver.deliver(uart, 1.0 * character);
    EXPECT_EQ(uart.uartReceivePending(1), 1u);
    receiver.deliver(uart, 1.6 * character);
    EXPECT_EQ(uart.uartReceivePending(1), 3u);
    EXPECT_TRUE(receiver.empty());
    EXPECT_EQ(receiver.received(), 3u);
    receiver.deliver(uart, 1.0); // idle: no line time saved up
    receiver.push(0x55, baud, true);
    receiver.deliver(uart, 0.5 * character);
    EXPECT_EQ(uart.uartReceivePending(1), 3u);
    receiver.push(0x56, baud, false); // not IrDA: lost
    receiver.push(0x57, baud * 2, true); // other baud rate: lost
    receiver.deliver(uart, 0.01);
    EXPECT_EQ(receiver.received(), 4u);
    EXPECT_EQ(receiver.lost(), 2u);
}

TEST_CASE("IR socket: two endpoints on one path pass bytes at the baud rate") {
    const std::string path = socketPath();
    Machine machine;
    machine.setFlash(resetFlash());
    machine.reset();
    DragonBall &uart = machine.dragonBall();
    irdaSetup(uart);
    IrSocket first{path};
    EXPECT_TRUE(first.listening());
    IrSocket second{path};
    EXPECT_TRUE(second.connected());
    first.poll(uart, 0); // accepts
    EXPECT_TRUE(first.connected());
    const double baud = uart.uartBaudRate(1);
    for (uint8_t value : {0xc0, 0x01, 0xc1}) second.send(value, baud, true);
    const double character = 10 / baud; // seconds per 8N1 character
    first.poll(uart, 0.5 * character); // half a character: nothing yet
    EXPECT_EQ(uart.uartReceivePending(1), 0u);
    first.poll(uart, 1.0 * character);
    EXPECT_EQ(uart.uartReceivePending(1), 1u);
    first.poll(uart, 1.6 * character); // three character times in total
    EXPECT_EQ(uart.uartReceivePending(1), 3u);
    EXPECT_EQ(first.received(), 3u);
    second.send(0x55, baud * 4, true); // wrong baud rate: dropped
    first.poll(uart, 0.01);
    EXPECT_EQ(first.lost(), 1u);
}

TEST_CASE("IR socket: a full socket buffer delays records but never splits or loses them") {
    const std::string path = socketPath();
    Machine machine;
    machine.setFlash(resetFlash());
    machine.reset();
    DragonBall &uart = machine.dragonBall();
    irdaSetup(uart, 0x002f); // 115200 baud
    IrSocket first{path};
    IrSocket second{path};
    first.poll(uart, 0); // accepts
    ASSERT_TRUE(first.connected());
    const double baud = uart.uartBaudRate(1);
    constexpr uint64_t count = 100000; // 600 KB of records: more than the socket buffer
    for (uint64_t i = 0; i < count; ++i) second.send(static_cast<uint8_t>(i), baud, true);
    EXPECT_EQ(second.lost(), 0u);
    for (int i = 0; i < 20000 && first.received() + first.lost() < count; ++i) {
        second.poll(uart, 0); // sends what is buffered
        first.poll(uart, 0.001);
    }
    EXPECT_EQ(first.received(), count);
    EXPECT_EQ(first.lost(), 0u);
}

TEST_CASE("IR socket: two programs that both listen end up connected") {
    const std::string path = socketPath();
    Machine machine;
    machine.setFlash(resetFlash());
    machine.reset();
    DragonBall &uart = machine.dragonBall();
    IrSocket first{path};
    ASSERT_TRUE(first.listening());
    unlink(path.c_str()); // as if a second program started at the same moment
    IrSocket second{path};
    ASSERT_TRUE(second.listening());
    for (int i = 0; i < 300 && !(first.connected() && second.connected()); ++i) {
        first.poll(uart, 0.001);
        second.poll(uart, 0.001);
    }
    EXPECT_TRUE(first.connected());
    EXPECT_TRUE(second.connected());
}

TEST_SUIT_END
