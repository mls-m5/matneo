#include "debug_trace.h"

#include "disassembler.h"
#include "syscall_names.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <utility>

namespace matneo {

namespace {

constexpr uint32_t appletChainStart = 0x00470000;
constexpr uint32_t flashEnd = 0x00800000;
constexpr uint32_t osPackage = 0x00410000;
constexpr uint32_t appletSignature = 0xc0ffeead;
constexpr uint32_t headerSize = 0x94;
constexpr int syscallArguments = 4;

// Message codes from betawise os3k/os3k_applet.h (MIT, Copyright (c) 2020 Alpaxo Software).
constexpr std::pair<uint32_t, const char *> messageNames[] = {
    {0x0, "IDLE"},
    {0xe, "PRINT_SETUP_FAILED"},
    {0x18, "INIT"},
    {0x19, "SETFOCUS"},
    {0x1a, "KILLFOCUS"},
    {0x1b, "REFRESH"},
    {0x1c, "SETTINGS_READ"},
    {0x1d, "SETTINGS_WRITE"},
    {0x20, "CHAR"},
    {0x21, "KEY"},
    {0x24, "REFRESH_LEGACY"},
    {0x25, "LOW_BATTERY"},
    {0x26, "GET_ID"},
    {0x10001, "ADB_OPEN"},
    {0x10002, "ADB_RECEIVE"},
    {0x10003, "ADB_UNK_03"},
    {0x10004, "ADB_UNK_04"},
    {0x10006, "ADB_SEND_POLL"},
    {0x10007, "ADB_TEXT_POLL"},
    {0x10008, "ADB_TEXT_DRAINED"},
    {0x1000c, "ADB_CLOSE"},
    {0x10016, "ADB_UNK_16"},
    {0x10017, "ADB_UNK_17"},
    {0x1001e, "ADB_KEY_DOWN"},
    {0x1001f, "ADB_KEY_UP"},
    {0x1011e, "ADB_KEY_DOWN_BUSY"},
    {0x1011f, "ADB_KEY_UP_BUSY"},
    {0x20001, "PS2_OPEN"},
    {0x20002, "PS2_RECEIVE"},
    {0x20006, "PS2_SEND_POLL"},
    {0x20007, "PS2_TEXT_POLL"},
    {0x20008, "PS2_TEXT_DRAINED"},
    {0x2000c, "PS2_CLOSE"},
    {0x20014, "PS2_UNK_14"},
    {0x20015, "PS2_UNK_15"},
    {0x2001e, "PS2_KEY_DOWN"},
    {0x2001f, "PS2_KEY_UP"},
    {0x2011e, "PS2_KEY_DOWN_BUSY"},
    {0x2011f, "PS2_KEY_UP_BUSY"},
    {0x30001, "USB_PLUG"},
    {0x30007, "USB_SEND_POLL"},
    {0x30008, "USB_SEND_DRAINED"},
    {0x3000c, "USB_UNPLUG"},
    {0x30012, "USB_SUSPEND"},
    {0x30013, "USB_RESUME"},
    {0x3001e, "USB_KEY_DOWN"},
    {0x3001f, "USB_KEY_UP"},
    {0x3011e, "USB_KEY_DOWN_BUSY"},
    {0x3011f, "USB_KEY_UP_BUSY"},
    {0x3021e, "USB_KEY_DOWN_SUSPENDED"},
    {0x3021f, "USB_KEY_UP_SUSPENDED"},
    {0x40001, "USB_DIRECT_OPEN"},
    {0x40002, "USB_DIRECT_RECEIVE"},
    {0x40006, "USB_DIRECT_SEND_POLL"},
    {0x4000c, "USB_DIRECT_CLOSE"},
    {0x40012, "USB_DIRECT_SUSPEND"},
    {0x40013, "USB_DIRECT_RESUME"},
    {0x50001, "HUB_OPEN"},
    {0x50002, "HUB_RECEIVE"},
    {0x50005, "HUB_RECEIVE_CONTINUATION"},
    {0x50006, "HUB_SEND_POLL"},
    {0x50009, "HUB_UNK_09"},
    {0x5000a, "HUB_UNK_0A"},
    {0x5000c, "HUB_CLOSE"},
    {0x60001, "TRANSFER_OPEN"},
    {0x6000c, "TRANSFER_CLOSE"},
    {0x6000d, "TRANSFER_READ"},
    {0x60010, "TRANSFER_WAIT"},
    {0x60011, "TRANSFER_CONTINUE"},
    {0x60020, "TRANSFER_CHAR"},
    {0x70001, "IRDA_OPEN"},
    {0x70002, "IRDA_RECEIVE"},
    {0x70006, "IRDA_SEND_POLL"},
    {0x7000c, "IRDA_CLOSE"},
    {0x70020, "IRDA_KEY"},
    {0x1000001, "FONT_GET_NAME"},
    {0x1000002, "FONT_GET_NORMAL"},
    {0x1000003, "FONT_GET_BOLD"},
    {0x1000004, "FONT_GET_ITALIC"},
    {0x1000005, "FONT_GET_BOLD_ITALIC"},
    {0x1000006, "FONT_GET_HEIGHT"},
    {0x1000007, "FONT_GET_PRIVATE"},
    {0x1000000, "COWRITER_REQUEST_0"},
    {0x1000001, "COWRITER_REQUEST_1"},
    {0x1000002, "COWRITER_REQUEST_2"},
    {0x1000003, "COWRITER_KEY"},
    {0x1000004, "COWRITER_REQUEST_4"},
    {0x1000005, "COWRITER_REQUEST_5"},
    {0x1000001, "DICTIONARY_GET_DATA"},
    {0x1000000, "THESAURUS_FIND_GROUPS"},
    {0x1000001, "THESAURUS_GET_GROUP"},
    {0x1000002, "THESAURUS_GET_GROUP_COUNT"},
    {0x1000003, "THESAURUS_GET_HEADWORD"},
    {0x1000004, "THESAURUS_GET_WORD_CLASS"},
    {0x1000005, "THESAURUS_GET_RELATED_WORDS"},
    {0x1000006, "THESAURUS_GET_ANTONYM_GROUP"},
    {0x1000001, "SPELLCHECK_CHECK"},
    {0x1000002, "SPELLCHECK_SUGGEST"},
    {0x1000003, "SPELLCHECK_ADD_USER_WORD"},
    {0x1000004, "SPELLCHECK_CLEAR_USER_DICTIONARY"},
    {0x1000005, "SPELLCHECK_ALLOW_ADDITIONS"},
    {0x1000006, "SPELLCHECK_DISALLOW_ADDITIONS"},
    {0x1000007, "SPELLCHECK_GET_ADDITIONS_ALLOWED"},
    {0x1a01000, "STYLEWRITER_QUERY"},
    {0x1000000, "MOD_SYNTHETIC"},
    {0x0, "REFRESH_REDRAW"},
    {0xfc, "REFRESH_FONTS"},
    {0xfe, "REFRESH_CURSOR_STYLE"},
};

std::string hex(uint32_t value, int digits) {
    char text[16];
    std::snprintf(text, sizeof text, "%0*X", digits, value);
    return text;
}

std::string readName(const Machine &machine, uint32_t address, size_t length) {
    std::string name;
    for (size_t i = 0; i < length; ++i) {
        const char c = static_cast<char>(machine.peek8(address + static_cast<uint32_t>(i)));
        if (c == 0) break;
        name += (c >= 0x20 && c < 0x7f) ? c : '?';
    }
    return name;
}

// " XXXXXXXX" for each register (appended piecewise: GCC 12 warns falsely
// about "literal" + std::string temporaries here).
void appendWords(std::string &text, const std::array<uint32_t, 8> &values) {
    for (auto value : values) {
        text += ' ';
        text += hex(value, 8);
    }
}

uint16_t peek16(const Machine &machine, uint32_t address) {
    return static_cast<uint16_t>(machine.peek8(address) << 8 | machine.peek8(address + 1));
}

AppletEntry readApplet(const Machine &machine, uint32_t header, bool absoluteEntry) {
    AppletEntry applet;
    applet.header = header;
    const uint32_t entry = machine.peek32(header + 0x84);
    applet.entry = absoluteEntry ? entry : header + entry;
    applet.id = peek16(machine, header + 0x14);
    applet.name = readName(machine, header + 0x18, 36);
    return applet;
}

} // namespace

std::vector<AppletEntry> findAppletEntries(const Machine &machine) {
    std::vector<AppletEntry> applets;
    // The System applet header inside the OS package (offset at package + $48).
    const uint32_t systemOffset = machine.peek32(osPackage + 0x48);
    if (systemOffset < 0x00100000 && machine.peek32(osPackage + systemOffset) == appletSignature) {
        applets.push_back(readApplet(machine, osPackage + systemOffset, true));
    }
    uint32_t address = appletChainStart;
    while (address + headerSize < flashEnd && machine.peek32(address) == appletSignature) {
        const uint32_t size = machine.peek32(address + 4);
        if (size < headerSize || size > flashEnd - address) break;
        applets.push_back(readApplet(machine, address, false));
        address += size;
    }
    return applets;
}

std::string messageName(uint32_t message) {
    for (const auto &[code, name] : messageNames) {
        if (code == message) return name;
    }
    return {};
}

std::string formatRegisters(const CpuRegisters &r) {
    std::string text = "d0-d7";
    appendWords(text, r.d);
    text += "\na0-a7";
    appendWords(text, r.a);
    char line[80];
    std::snprintf(line, sizeof line, "\npc %08X  sr %04X  usp %08X  ssp %08X", r.pc, r.sr, r.usp, r.ssp);
    return text + line;
}

std::string formatStack(const Machine &machine, uint32_t address, int count) {
    std::string text;
    for (int i = 0; i < count; ++i) {
        const uint32_t at = address + static_cast<uint32_t>(i) * 4;
        text += "  " + hex(at, 8) + ": " + hex(machine.peek32(at), 8) + (i == 0 ? "  <- sp" : "") + "\n";
    }
    return text;
}

std::string hexDump(const Machine &machine, uint32_t address, uint32_t length) {
    std::string text;
    for (uint32_t row = 0; row < length; row += 16) {
        text += hex(address + row, 8) + " ";
        std::string ascii;
        for (uint32_t i = 0; i < 16; ++i) {
            if (row + i >= length) {
                text += "   ";
                continue;
            }
            const uint8_t value = machine.peek8(address + row + i);
            text += ' ';
            text += hex(value, 2);
            ascii += (value >= 0x20 && value < 0x7f) ? static_cast<char>(value) : '.';
        }
        text += "  " + ascii + "\n";
    }
    return text;
}

std::string formatInstruction(const Machine &machine, uint32_t address) {
    const auto instruction = disassemble([&](uint32_t at) { return peek16(machine, at); }, address);
    std::string words;
    for (uint32_t i = 0; i < std::min<uint32_t>(instruction.length, 10); i += 2) {
        words += hex(peek16(machine, address + i), 4) + " ";
    }
    char text[160];
    std::snprintf(text, sizeof text, "$%08X  %-25s %s", address, words.c_str(), instruction.text().c_str());
    return text;
}

DebugTracer::DebugTracer(Machine &machine) : _machine(machine) {
    _machine.onInstruction = [this] { beforeInstruction(); };
}

DebugTracer::~DebugTracer() {
    _machine.onInstruction = nullptr;
}

void DebugTracer::setTraceLength(size_t length) {
    _traceLength = length;
    while (_trace.size() > _traceLength) _trace.pop_front();
}

void DebugTracer::line(const std::string &text) {
    if (onLine) onLine(text);
}

void DebugTracer::beforeInstruction() {
    Cpu &cpu = _machine.cpu();
    // A stopped CPU executes nothing; do not trace the same pc over and over.
    if (cpu.runState() != CpuRunState::Running) return;
    const uint32_t pc = cpu.pc();
    const bool wantRegisters = _traceLength || _logSyscalls || _logMessages;
    if (!wantRegisters && _breakpoints.empty()) return;
    const CpuRegisters registers = cpu.registers();
    if (_traceLength) {
        _trace.push_back({registers});
        if (_trace.size() > _traceLength) _trace.pop_front();
    }
    if (_logSyscalls) {
        const uint16_t opcode = peek16(_machine, pc);
        if ((opcode & 0xf000) == 0xa000) logSyscall(opcode, registers);
    }
    if (_logMessages) {
        for (const auto &applet : _applets) {
            if (applet.entry == pc) logMessage(applet, registers);
        }
    }
    if (isBreakpoint(pc)) _machine.requestBreak();
}

void DebugTracer::logSyscall(uint16_t opcode, const CpuRegisters &registers) {
    ++_syscallCount;
    const int slot = syscallSlot(opcode);
    const char *name = slot >= 0 ? syscallName(slot) : nullptr;
    const uint32_t sp = registers.a[7];
    // Applets reach the A-line word with jsr: (sp) is the caller's return
    // address and the C arguments follow it.
    std::string text = "syscall $" + hex(opcode, 4);
    if (slot >= 0) text += " #" + std::to_string(slot);
    text += std::string(" ") + (name ? name : "?") + " at $" + hex(registers.pc, 6) + " from $" +
            hex(_machine.peek32(sp), 6) + " args";
    for (int i = 1; i <= syscallArguments; ++i) {
        text += ' ';
        text += hex(_machine.peek32(sp + 4 * static_cast<uint32_t>(i)), 8);
    }
    line(text);
}

void DebugTracer::logMessage(const AppletEntry &applet, const CpuRegisters &registers) {
    ++_messageCount;
    const uint32_t sp = registers.a[7];
    const uint32_t message = _machine.peek32(sp + 4);
    const std::string name = messageName(message);
    line("message $" + hex(message, 5) + (name.empty() ? "" : " " + name) + " -> " + applet.name + " ($" +
         hex(applet.id, 4) + ") param $" + hex(_machine.peek32(sp + 8), 8) + " status* $" +
         hex(_machine.peek32(sp + 12), 8) + " from $" + hex(_machine.peek32(sp), 6));
}

std::string DebugTracer::formatTrace() const {
    std::string text;
    for (const auto &entry : _trace) {
        const auto &r = entry.registers;
        text += formatInstruction(_machine, r.pc);
        text += "\n      d";
        appendWords(text, r.d);
        text += "\n      a";
        appendWords(text, r.a);
        text += " sr ";
        text += hex(r.sr, 4);
        text += '\n';
    }
    return text;
}

} // namespace matneo
