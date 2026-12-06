// matneo-check: runs the firmware headless and reports what happened.
//
//   matneo-check [--dump DIR] [--seconds S] [--trace N] [--log N] [--screen FILE.png]
//
// --dump     the backup directory with the firmware (default: the build's MATNEO_DUMP_DIR)
// --seconds  emulated seconds to run (default 2)
// --trace    print the last N instructions, disassembled, with the registers before each
// --log      print at most N log lines (unmapped accesses, unknown registers)
// --screen   write the LCD as a PNG (3x scale) at the end
// --expect-screen FILE.png  exit 1 unless the LCD at the end equals this PNG
// --break ADDR   stop in front of the instruction at ADDR (hex, may be repeated) and dump
//            registers, the last instructions (--trace, default 16) and the stack
// --syscalls log every A-line syscall with its name and the first stack arguments
// --messages log every call of an applet message handler (message, param, status*)
// --memory ADDR LEN  hex dump at the end (hex values, may be repeated)
// --dump-ram FILE    write the 512 KiB RAM to FILE at the end
// --files    list the OS's RAM file table at the end (docs/editor.md)
// --save-state FILE  save RAM and flash at the end (the frontend's state file)
// --load-state FILE  start from a saved state (RAM and flash) instead of fresh RAM
// --applet   FILE.os3kapp adds a SmartApplet to the flash image; may be repeated
// --port     T:PORT:VALUE sets the input level of port PORT (A..M) to VALUE (hex) at T s
// --press    T:KEY presses KEY (a name from keymap.cpp, e.g. Y, Enter, Space) at
//            T seconds for 0.1 s; may be repeated. --type T:TEXT types letters,
//            digits and spaces from T on, 0.25 s per key.

#include "debug_trace.h"
#include "emulator_session.h"
#include "firmware.h"
#include "keymap.h"
#include "png_writer.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <string>

#ifndef MATNEO_DUMP_DIR
#define MATNEO_DUMP_DIR "alphasmart-neo-backup"
#endif

using namespace matneo;

namespace {

// The OS's RAM file system (OS 3.14, docs/editor.md): a folder table at
// $0FD2 with 8 bytes per applet index (pointer to the folder's first file
// entry, number of files, last file), file entries of 0x48 bytes laid out as
// betawise's FileInfo_t (data address, length, ..., name at 0x34, id at 0x44,
// tag at 0x46), the applet headers' addresses at $0E0A. Prints every folder
// with its files and the start of their text.
std::string formatFileTable(Machine &machine) {
    const auto read32 = [&](uint32_t address) {
        return static_cast<uint32_t>(machine.peek8(address) << 24 | machine.peek8(address + 1) << 16 |
                                     machine.peek8(address + 2) << 8 | machine.peek8(address + 3));
    };
    const auto readString = [&](uint32_t address, uint32_t size) {
        std::string text;
        for (uint32_t i = 0; i < size && machine.peek8(address + i); ++i) text += static_cast<char>(machine.peek8(address + i));
        return text;
    };
    std::string out = "files:\n";
    for (uint32_t applet = 0; applet < 32; ++applet) {
        const uint32_t folder = 0x0fd2 + applet * 8;
        const uint32_t first = read32(folder);
        const unsigned count = machine.peek8(folder + 4);
        if (first == 0 || count == 0 || count == 0xff) continue;
        const uint32_t header = read32(0x0e0a + applet * 4);
        char line[240];
        std::snprintf(line, sizeof line, "  applet %u %s:\n", applet, header ? readString(header + 0x18, 36).c_str() : "?");
        out += line;
        for (unsigned index = 0; index < count; ++index) {
            const uint32_t entry = first + index * 0x48;
            const uint32_t data = read32(entry);
            const uint32_t length = read32(entry + 4);
            const unsigned id = machine.peek8(entry + 0x44) << 8 | machine.peek8(entry + 0x45);
            const unsigned tag = machine.peek8(entry + 0x46) << 8 | machine.peek8(entry + 0x47);
            std::string text;
            for (uint32_t i = 0; i < std::min<uint32_t>(length, 48); ++i) {
                const uint8_t c = machine.peek8(data + i);
                text += c == '\r' ? std::string("\\r") : c >= 0x20 && c < 0x7f ? std::string(1, static_cast<char>(c)) : "?";
            }
            std::snprintf(line, sizeof line, "    id $%04X tag $%02X %-15s %6u bytes \"%s\"\n", id, tag,
                          readString(entry + 0x34, 15).c_str(), length, text.c_str());
            out += line;
        }
    }
    return out;
}

} // namespace

namespace {

} // namespace

int main(int argc, char **argv) {
    std::string dumpDir = MATNEO_DUMP_DIR;
    double seconds = 2;
    size_t traceLength = 0;
    int logLimit = 100;
    std::string screenPath;
    std::string expectPath;
    std::vector<std::string> appletPaths;
    struct KeyEvent {
        double time;
        KeyPosition position;
        bool down;
    };
    std::vector<KeyEvent> keyEvents;
    struct PortEvent {
        double time;
        int port;
        uint8_t value;
    };
    std::vector<PortEvent> portEvents;
    std::vector<uint32_t> breakpoints;
    std::vector<std::pair<uint32_t, uint32_t>> memoryDumps;
    std::string ramPath;
    std::string saveStatePath;
    std::string loadStatePath;
    bool listFiles = false;
    bool logSyscalls = false;
    bool logMessages = false;
    const auto parseHex = [](const char *text) {
        return static_cast<uint32_t>(std::strtoul(text[0] == '$' ? text + 1 : text, nullptr, 16));
    };
    const auto addPress = [&](double time, std::string_view name) {
        const auto position = keymap::positionForName(name);
        if (!position) {
            std::fprintf(stderr, "matneo-check: unknown key '%.*s'\n", static_cast<int>(name.size()), name.data());
            std::exit(2);
        }
        keyEvents.push_back({time, *position, true});
        keyEvents.push_back({time + 0.1, *position, false});
    };
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        const bool hasValue = i + 1 < argc;
        if (arg == "--dump" && hasValue) dumpDir = argv[++i];
        else if (arg == "--seconds" && hasValue) seconds = std::atof(argv[++i]);
        else if (arg == "--trace" && hasValue) traceLength = static_cast<size_t>(std::atoi(argv[++i]));
        else if (arg == "--log" && hasValue) logLimit = std::atoi(argv[++i]);
        else if (arg == "--screen" && hasValue) screenPath = argv[++i];
        else if (arg == "--break" && hasValue) breakpoints.push_back(parseHex(argv[++i]));
        else if (arg == "--syscalls") logSyscalls = true;
        else if (arg == "--messages") logMessages = true;
        else if (arg == "--dump-ram" && hasValue) ramPath = argv[++i];
        else if (arg == "--save-state" && hasValue) saveStatePath = argv[++i];
        else if (arg == "--load-state" && hasValue) loadStatePath = argv[++i];
        else if (arg == "--files") listFiles = true;
        else if (arg == "--memory" && i + 2 < argc) {
            const uint32_t address = parseHex(argv[++i]);
            memoryDumps.emplace_back(address, parseHex(argv[++i]));
        }
        else if (arg == "--expect-screen" && hasValue) expectPath = argv[++i];
        else if (arg == "--applet" && hasValue) appletPaths.push_back(argv[++i]);
        else if (arg == "--port" && hasValue) {
            const std::string value = argv[++i];
            const auto first = value.find(':');
            const auto second = value.find(':', first + 1);
            const std::string ports = "ABCDEFGJKM";
            const auto port = second == std::string::npos ? std::string::npos : ports.find(value[first + 1]);
            if (first == std::string::npos || port == std::string::npos) {
                std::fprintf(stderr, "matneo-check: --port needs T:PORT:VALUE\n");
                return 2;
            }
            portEvents.push_back({std::atof(value.substr(0, first).c_str()), static_cast<int>(port),
                                  static_cast<uint8_t>(std::strtoul(value.substr(second + 1).c_str(), nullptr, 16))});
        }
        else if ((arg == "--press" || arg == "--type") && hasValue) {
            const std::string value = argv[++i];
            const auto colon = value.find(':');
            if (colon == std::string::npos) {
                std::fprintf(stderr, "matneo-check: %s needs T:VALUE\n", arg.c_str());
                return 2;
            }
            double time = std::atof(value.substr(0, colon).c_str());
            const std::string text = value.substr(colon + 1);
            if (arg == "--press") {
                addPress(time, text);
            }
            else {
                for (char c : text) {
                    addPress(time, c == ' ' ? std::string_view{"Space"} : std::string_view{&c, 1});
                    time += 0.25;
                }
            }
        }
        else {
            std::fprintf(stderr, "usage: matneo-check [--dump DIR] [--seconds S] [--trace N] [--log N] [--screen FILE.png]\n"
                                 "  [--expect-screen FILE.png] [--press T:KEY] [--type T:TEXT] [--break ADDR]\n"
                                 "  [--syscalls] [--messages] [--memory ADDR LEN] [--dump-ram FILE]\n");
            return 2;
        }
    }

    EmulatorSession session;
    Machine &machine = session.machine();
    try {
        auto image = FlashImage::fromBackup(dumpDir);
        for (const auto &path : appletPaths) {
            try {
                image.addApplet(firmware::readFile(path));
            }
            catch (const std::exception &error) {
                std::fprintf(stderr, "matneo-check: %s: %s\n", path.c_str(), error.what());
                return 1;
            }
        }
        for (const auto &applet : image.applets()) {
            std::printf("applet $%06X %-24s id $%04X %d.%d\n", applet.address, applet.name.c_str(), applet.appletId,
                        applet.versionMajor, applet.versionMinor);
        }
        session.loadFlash(image.data());
        if (!loadStatePath.empty() && !session.loadState(loadStatePath)) {
            std::fprintf(stderr, "matneo-check: cannot load the state %s\n", loadStatePath.c_str());
            return 1;
        }
    }
    catch (const std::exception &error) {
        std::fprintf(stderr, "matneo-check: %s\n", error.what());
        return 77;
    }

    int logged = 0;
    session.onLog = [&](const std::string &line) {
        if (logged++ < logLimit) std::printf("log: %s\n", line.c_str());
    };
    session.onInfrared = [](uint8_t value) { std::printf("ir: %02X\n", value); };
    session.reset();

    DebugTracer tracer{machine};
    if (!breakpoints.empty() && traceLength == 0) traceLength = 16;
    tracer.setTraceLength(traceLength);
    tracer.setLogSyscalls(logSyscalls);
    tracer.setLogMessages(logMessages);
    tracer.refreshApplets();
    for (const auto address : breakpoints) tracer.addBreakpoint(address);
    tracer.onLine = [](const std::string &line) { std::printf("%s\n", line.c_str()); };
    if (logMessages) {
        for (const auto &applet : tracer.applets()) {
            std::printf("handler $%06X %-24s id $%04X\n", applet.entry, applet.name.c_str(), applet.id);
        }
    }
    bool stoppedAtBreak = false;

    double now = 0; // emulated seconds (the system clock changes during boot)
    std::map<uint32_t, uint64_t> pcBlocks; // 256-byte blocks
    while (now < seconds) {
        const uint32_t pc = machine.cpu().pc();
        if (tracer.isBreakpoint(pc) && machine.cpu().runState() == CpuRunState::Running) {
            std::printf("break at $%06X\n", pc);
            stoppedAtBreak = true;
            break;
        }
        ++pcBlocks[pc & ~0xffu];
        for (auto &event : portEvents) {
            if (event.time >= 0 && now >= event.time) {
                machine.setPortInput(event.port, event.value);
                event.time = -1;
            }
        }
        for (auto &event : keyEvents) {
            if (event.time >= 0 && now >= event.time) {
                machine.setKey(event.position.row, event.position.column, event.down);
                event.time = -1;
            }
        }
        now += static_cast<double>(machine.step()) / machine.dragonBall().systemClock();
        machine.takeBreak(); // the tracer's request; this loop stops in front of breakpoints itself
        if (machine.cpu().runState() == CpuRunState::Halted) {
            std::printf("CPU halted (double fault) at pc $%06X\n", machine.cpu().pc());
            break;
        }
    }

    const auto regs = machine.cpu().registers();
    std::printf("after %llu cycles (%.3f s), %llu instructions: pc $%06X sr $%04X state %d\n",
                static_cast<unsigned long long>(machine.cycles()),
                now,
                static_cast<unsigned long long>(machine.cpu().instructionCount()), regs.pc, regs.sr,
                static_cast<int>(machine.cpu().runState()));
    std::printf("d:");
    for (auto d : regs.d) std::printf(" %08X", d);
    std::printf("\na:");
    for (auto a : regs.a) std::printf(" %08X", a);
    std::printf("\nusp %08X ssp %08X\n", regs.usp, regs.ssp);

    std::vector<std::pair<uint64_t, uint32_t>> hot;
    for (const auto &[block, count] : pcBlocks) hot.emplace_back(count, block);
    std::sort(hot.rbegin(), hot.rend());
    std::printf("hot code (256-byte blocks):");
    for (size_t i = 0; i < std::min<size_t>(hot.size(), 12); ++i) {
        std::printf(" $%06X:%llu", hot[i].second, static_cast<unsigned long long>(hot[i].first));
    }
    std::printf("\n");
    if (!screenPath.empty()) {
        const auto pixels = session.lcd().pixels();
        writeGrayPng(screenPath, Lcd::kWidth * 3, Lcd::kHeight * 3,
                     lcdToGray(pixels.data(), Lcd::kWidth, Lcd::kHeight, 3));
        std::printf("screen written to %s\n", screenPath.c_str());
    }
    if (traceLength) std::printf("last instructions (registers before each):\n%s", tracer.formatTrace().c_str());
    if (stoppedAtBreak) {
        std::printf("next: %s\n", formatInstruction(machine, regs.pc).c_str());
        std::printf("stack:\n%s", formatStack(machine, regs.a[7], 16).c_str());
    }
    if (logSyscalls || logMessages) {
        std::printf("%llu syscalls, %llu messages\n", static_cast<unsigned long long>(tracer.syscallCount()),
                    static_cast<unsigned long long>(tracer.messageCount()));
    }
    for (const auto &[address, length] : memoryDumps) {
        std::printf("memory $%06X, %u bytes:\n%s", address, length, hexDump(machine, address, length).c_str());
    }
    if (listFiles) std::printf("%s", formatFileTable(machine).c_str());
    if (!saveStatePath.empty()) {
        std::printf(session.saveState(saveStatePath) ? "state saved to %s\n" : "could not save the state to %s\n",
                    saveStatePath.c_str());
    }
    if (!ramPath.empty()) {
        std::ofstream file{ramPath, std::ios::binary};
        file.write(reinterpret_cast<const char *>(machine.ram().data()), static_cast<std::streamsize>(machine.ram().size()));
        std::printf(file ? "RAM written to %s\n" : "could not write %s\n", ramPath.c_str());
    }
    if (!expectPath.empty()) {
        const auto pixels = session.lcd().pixels();
        const auto actual = encodeGrayPng(Lcd::kWidth * 3, Lcd::kHeight * 3,
                                          lcdToGray(pixels.data(), Lcd::kWidth, Lcd::kHeight, 3));
        const auto expected = firmware::readFile(expectPath);
        if (std::string(expected.begin(), expected.end()) != actual) {
            std::printf("screen differs from %s\n", expectPath.c_str());
            return 1;
        }
        std::printf("screen matches %s\n", expectPath.c_str());
    }
    return 0;
}
