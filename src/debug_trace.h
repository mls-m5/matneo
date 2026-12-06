#pragma once

// Debugging helpers for the firmware and our own applets: an instruction trace
// with registers, breakpoints, logging of OS syscalls (A-line traps) and of
// the messages the OS sends to applets, register/stack/memory dumps. Used by
// matneo-check; the same object can serve a debugger window later.
// See docs/debugging.md.

#include "cpu.h"
#include "machine.h"

#include <cstdint>
#include <deque>
#include <functional>
#include <set>
#include <string>
#include <vector>

namespace matneo {

// An applet's message handler as found in the flash.
struct AppletEntry {
    uint32_t header = 0; // address of the $C0FFEEAD header
    uint32_t entry = 0;  // address the OS calls: entry(message, param, status*)
    uint16_t id = 0;
    std::string name;
};

// Walks the applet chain from $470000 (header + rom_size) and adds the System
// applet whose header offset the OS package keeps at $410048. Entry points are
// header-relative, except the System's, which is absolute.
std::vector<AppletEntry> findAppletEntries(const Machine &machine);

// "INIT", "USB_DIRECT_RECEIVE"... (betawise os3k_applet.h), or empty.
std::string messageName(uint32_t message);

// d0-d7, a0-a7, usp/ssp, sr and pc on three lines.
std::string formatRegisters(const CpuRegisters &registers);
// `count` long words from `address` (the stack), one per line.
std::string formatStack(const Machine &machine, uint32_t address, int count);
// Classic hex dump with ASCII, 16 bytes per line; side-effect free reads.
std::string hexDump(const Machine &machine, uint32_t address, uint32_t length);
// One disassembled instruction at `address`: "$00412D78  48E7 033A  movem.l ...".
std::string formatInstruction(const Machine &machine, uint32_t address);

class DebugTracer {
public:
    // Every log line (syscalls, messages, breakpoint hits).
    std::function<void(const std::string &)> onLine;

    // Installs itself as machine.onInstruction; the destructor removes it.
    explicit DebugTracer(Machine &machine);
    ~DebugTracer();
    DebugTracer(const DebugTracer &) = delete;
    DebugTracer &operator=(const DebugTracer &) = delete;

    // Keep the last `length` instructions with the registers before each one.
    void setTraceLength(size_t length);
    void setLogSyscalls(bool on) { _logSyscalls = on; }
    // Needs the applet entries; call refreshApplets() after the flash is loaded.
    void setLogMessages(bool on) { _logMessages = on; }
    void refreshApplets() { _applets = findAppletEntries(_machine); }
    const std::vector<AppletEntry> &applets() const { return _applets; }

    // Breakpoints: when the hook sees one it requests a break, so Machine::run
    // returns after that instruction. A tool stepping itself can test
    // isBreakpoint(pc) before machine.step() to stop in front of it.
    void addBreakpoint(uint32_t address) { _breakpoints.insert(address); }
    bool isBreakpoint(uint32_t address) const { return _breakpoints.count(address) != 0; }

    // The trace, oldest first: instruction and the registers before it.
    std::string formatTrace() const;
    uint64_t syscallCount() const { return _syscallCount; }
    uint64_t messageCount() const { return _messageCount; }

private:
    struct TraceEntry {
        CpuRegisters registers;
    };

    void beforeInstruction();
    void logSyscall(uint16_t opcode, const CpuRegisters &registers);
    void logMessage(const AppletEntry &applet, const CpuRegisters &registers);
    void line(const std::string &text);

    Machine &_machine;
    std::deque<TraceEntry> _trace;
    size_t _traceLength = 0;
    bool _logSyscalls = false;
    bool _logMessages = false;
    std::set<uint32_t> _breakpoints;
    std::vector<AppletEntry> _applets;
    uint64_t _syscallCount = 0;
    uint64_t _messageCount = 0;
};

} // namespace matneo
