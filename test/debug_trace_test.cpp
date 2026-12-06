#include "debug_trace.h"
#include "machine.h"
#include "mls-unit-test/unittest.h"
#include "syscall_names.h"

#include <initializer_list>
#include <string>
#include <vector>

namespace {
using namespace matneo;

void putWords(std::vector<uint8_t> &flash, size_t offset, std::initializer_list<uint16_t> words) {
    for (auto word : words) {
        flash[offset++] = static_cast<uint8_t>(word >> 8);
        flash[offset++] = static_cast<uint8_t>(word);
    }
}

void putLong(std::vector<uint8_t> &flash, size_t offset, uint32_t value) {
    putWords(flash, offset, {static_cast<uint16_t>(value >> 16), static_cast<uint16_t>(value)});
}

// Flash with vectors, a program at $400100, a syscall stub at $400200 and one
// applet ("Test", id $A123, entry offset $94: rts) at $470000.
std::vector<uint8_t> testFlash() {
    std::vector<uint8_t> flash(0x400000, 0xff);
    putWords(flash, 0, {0x0007, 0xfff0, 0x0040, 0x0100});
    putWords(flash, 0x100, {
        0x31fc, 0x0200, 0xf100, // move.w #$0200,$f100.w  CSGBA: flash at $400000
        0x31fc, 0x0189, 0xf110, // move.w #$0189,$f110.w  CSA
        0x31fc, 0x0000, 0xf102, // move.w #$0000,$f102.w  CSGBB: RAM at 0
        0x31fc, 0x0085, 0xf112, // move.w #$0085,$f112.w  CSB
        0x2f3c, 0x0000, 0x0200, // move.l #$200,-(sp)     status*
        0x2f3c, 0x0000, 0x0041, // move.l #$41,-(sp)      param
        0x2f3c, 0x0000, 0x0018, // move.l #$18,-(sp)      MSG_INIT
        0x4eb9, 0x0047, 0x0094, // jsr $470094            the applet's handler
        0x2f3c, 0x0000, 0x00ab, // move.l #$ab,-(sp)
        0x4eb9, 0x0040, 0x0200, // jsr $400200            syscall stub
    });
    putWords(flash, 0x200, {0xa088}); // WaitForKey (slot 34)
    const size_t applet = 0x70000;
    putLong(flash, applet, 0xc0ffeead);
    putLong(flash, applet + 4, 0x100); // rom_size
    putWords(flash, applet + 0x14, {0xa123});
    const std::string name = "Test";
    for (size_t i = 0; i < 36; ++i) flash[applet + 0x18 + i] = i < name.size() ? static_cast<uint8_t>(name[i]) : 0;
    putLong(flash, applet + 0x84, 0x94);
    putWords(flash, applet + 0x94, {0x4e75}); // rts
    return flash;
}

} // namespace

TEST_SUIT_BEGIN(DebugTrace)

TEST_CASE("syscall slots and names come from betawise's table") {
    EXPECT_EQ(syscallSlot(0xa000), 0);
    EXPECT_EQ(syscallSlot(0xa088), 34);
    EXPECT_EQ(syscallSlot(0xa002), -1);
    EXPECT_EQ(syscallSlot(0x4e75), -1);
    EXPECT_EQ(std::string{syscallName(0)}, "ClearScreen");
    EXPECT_EQ(std::string{syscallName(34)}, "WaitForKey");
    EXPECT_TRUE(syscallName(16) == nullptr); // empty slot
    EXPECT_TRUE(syscallName(kSyscallSlots) == nullptr);
}

TEST_CASE("message names") {
    EXPECT_EQ(messageName(0x18), "INIT");
    EXPECT_EQ(messageName(0x40002), "USB_DIRECT_RECEIVE");
    EXPECT_EQ(messageName(0x12345), "");
}

TEST_CASE("hex dump: 16 bytes per line with ASCII") {
    Machine machine;
    machine.setFlash(testFlash());
    machine.reset();
    for (int i = 0; i < 4; ++i) machine.step();
    machine.ram()[0x1000] = 'H';
    machine.ram()[0x1001] = 'i';
    const std::string dump = hexDump(machine, 0x1000, 18);
    EXPECT_EQ(dump.substr(0, 17), "00001000  48 69 0");
    EXPECT_TRUE(dump.find("Hi..............") != std::string::npos);
    EXPECT_TRUE(dump.find("\n00001010  00 00") != std::string::npos);
}

TEST_CASE("applet entries, message and syscall logging, trace with disassembly") {
    Machine machine;
    machine.setFlash(testFlash());
    machine.reset();
    DebugTracer tracer{machine};
    std::vector<std::string> lines;
    tracer.onLine = [&](const std::string &line) { lines.push_back(line); };
    tracer.setTraceLength(3);
    tracer.setLogSyscalls(true);
    tracer.setLogMessages(true);
    for (int i = 0; i < 4; ++i) machine.step(); // chip selects
    tracer.refreshApplets();
    ASSERT_EQ(tracer.applets().size(), static_cast<size_t>(1));
    EXPECT_EQ(tracer.applets()[0].entry, 0x470094u);
    EXPECT_EQ(tracer.applets()[0].name, "Test");
    EXPECT_EQ(tracer.applets()[0].id, 0xa123);

    for (int i = 0; i < 7; ++i) machine.step(); // pushes, jsr, rts, push, jsr
    EXPECT_EQ(machine.cpu().pc(), 0x400200u);
    machine.step(); // the hook sees the A-line word before it runs
    ASSERT_EQ(lines.size(), static_cast<size_t>(2));
    EXPECT_EQ(lines[0], "message $00018 INIT -> Test ($A123) param $00000041 status* $00000200 from $400130");
    EXPECT_EQ(lines[1].substr(0, 50), "syscall $A088 #34 WaitForKey at $400200 from $4001");
    EXPECT_TRUE(lines[1].find("args 000000AB") != std::string::npos);
    EXPECT_EQ(tracer.syscallCount(), 1u);
    EXPECT_EQ(tracer.messageCount(), 1u);

    const std::string trace = tracer.formatTrace();
    EXPECT_TRUE(trace.find("move.l #$ab, -(a7)") != std::string::npos);
    EXPECT_TRUE(trace.find("jsr $400200") != std::string::npos);
    EXPECT_TRUE(trace.find("$00400200") != std::string::npos);
    EXPECT_TRUE(trace.find("      a ") != std::string::npos);
}

TEST_CASE("a breakpoint makes Machine::run return after that instruction") {
    Machine machine;
    machine.setFlash(testFlash());
    machine.reset();
    DebugTracer tracer{machine};
    tracer.addBreakpoint(0x470094);
    EXPECT_TRUE(tracer.isBreakpoint(0x470094));
    machine.run(1000000);
    EXPECT_TRUE(machine.takeBreak());
    EXPECT_FALSE(machine.takeBreak());
    EXPECT_EQ(machine.cpu().pc(), 0x400130u); // the rts at the breakpoint has run
}

TEST_CASE("the tracer removes its hook when destroyed") {
    Machine machine;
    {
        DebugTracer tracer{machine};
        EXPECT_TRUE(static_cast<bool>(machine.onInstruction));
    }
    EXPECT_FALSE(static_cast<bool>(machine.onInstruction));
}

TEST_CASE("register and stack formatting") {
    CpuRegisters registers;
    registers.d[0] = 0x12345678;
    registers.pc = 0x400100;
    const std::string text = formatRegisters(registers);
    EXPECT_EQ(text.substr(0, 14), "d0-d7 12345678");
    EXPECT_TRUE(text.find("pc 00400100  sr 2700") != std::string::npos);
    Machine machine;
    const std::string stack = formatStack(machine, 0x100, 2);
    EXPECT_TRUE(stack.find("00000100: ") != std::string::npos);
    EXPECT_TRUE(stack.find("<- sp") != std::string::npos);
}

TEST_SUIT_END
