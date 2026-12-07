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
//            registers, the last instructions (--trace, default 16) and the stack;
//            --break-skip N passes the first N hits
// --syscalls log every A-line syscall with its name and the first stack arguments
// --messages log every call of an applet message handler (message, param, status*)
// --memory ADDR LEN  hex dump at the end (hex values, may be repeated)
// --dump-ram FILE    write the 512 KiB RAM to FILE at the end
// --files    list the OS's RAM file table at the end (docs/editor.md)
// --save-state FILE  save RAM and flash at the end (the frontend's state file)
// --load-state FILE  start from a saved state (RAM and flash) instead of fresh RAM
// --hold T:SECONDS:KEY  hold KEY from T for SECONDS (e.g. Enter for Two-Button On)
// --power T  press the on/off key at T seconds (may be repeated)
// --battery MV   battery voltage in millivolts (default 4500); --battery-at T:MV changes it at T
// --applet   FILE.os3kapp adds a SmartApplet to the flash image; may be repeated
// --extra-fonts  adds the font applets from the backup's extra-fonts/ (docs/swedish.md)
// --printer FILE  plugs a virtual USB printer into the Neo's USB-A port; what the Neo
//            prints (Print key) is written to FILE, and its text to stdout;
//            --printer-id "MFG:...;CMD:...;" sets its IEEE 1284 device ID
// --ir-nec   records what UART 2 sends (instead of printing each byte) and prints the
//            NEC remote frames it forms (IR Terminal's remote mode, docs/ir-hardware.md)
// --flash-patch ADDR:HEX  overwrites flash bytes at ADDR (hex) after loading, e.g.
//            44F0DE:00000000 empties OS 3.14's RasterOp slot as in Neo OS 3.01 (docs/real-neo.md)
// --port     T:PORT:VALUE sets the input level of port PORT (A..M) to VALUE (hex) at T s
// --press    T:KEY presses KEY (a name from keymap.cpp, e.g. Y, Enter, Space) at
//            T seconds for 0.1 s; may be repeated. --type T:TEXT types letters,
//            digits and spaces from T on, 0.25 s per key.
// --usb-cable T  plug the USB cable into a PC at T seconds (docs/usb.md)
// --usb-log N    print up to N register accesses of the USB controller
// --usb-enumerate T  plug in and enumerate at T s; --usb-direct switches to direct mode
//            and reads the AlphaWord (and matneo Edit) files; --usb-export DIR writes them
//            as UTF-8 .txt; --usb-import N=FILE writes FILE into AlphaWord file N first;
//            --usb-keyboard S polls the HID endpoint for S s (Send); --usb-expect-file TEXT
// --ir-peer  run a second Neo (B) in lockstep, its IR port facing A's (docs/infrared.md);
//            --peer-press / --peer-type script B's keys, --peer-screen FILE.png writes its LCD
// --ir-log   print every IR byte (A>B / B>A, "lost" when the other side could not receive)
// --peer-expect-screen FILE.png  exit 1 unless B's LCD at the end equals this PNG
// --expect-ram TEXT / --peer-expect-ram TEXT  exit 1 unless the text is in A's / B's RAM

#include "consumer_ir.h"
#include "debug_trace.h"
#include "emulator_session.h"
#include "firmware.h"
#include "ir_link.h"
#include "keymap.h"
#include "png_writer.h"
#include "usb_host.h"
#include "usb_neo_transport.h"
#include "usb_transfer.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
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
// The LCD as grey levels at 3x for PNGs, shaded by its contrast.
std::vector<uint8_t> screenGray(const Lcd &lcd) {
    const auto pixels = lcd.pixels();
    return lcdToGray(pixels.data(), Lcd::width, Lcd::height, 3, Lcd::darkGray(lcd.volume()), Lcd::lightGray(lcd.volume()));
}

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
    bool extraFonts = false;
    bool irNec = false;
    std::string printerPath; // --printer FILE: a USB printer on the Neo's USB-A port
    std::string printerId;   // --printer-id ID: its IEEE 1284 device ID
    std::vector<IrUartByte> irBytes;
    std::vector<std::pair<uint32_t, std::vector<uint8_t>>> flashPatches;
    struct KeyEvent {
        double time;
        KeyPosition position;
        bool down;
        int target; // 0 = A, 1 = the IR peer B
    };
    double usbCableAt = -1; // --usb-cable T: plug the USB cable in at T seconds
    int usbLogLimit = 0;    // --usb-log N: print up to N USB register accesses
    double usbActionAt = -1; // --usb-enumerate T: plug in and enumerate at T seconds
    bool usbVerbose = false; // --usb-verbose: print the host's transactions
    bool usbDirect = false;  // --usb-direct: switch to direct mode and read the AlphaWord files
    double usbKeyboardFor = 0; // --usb-keyboard S: stay in keyboard mode and decode HID reports for S seconds
    std::string usbTyped;      // text decoded from the HID reports
    std::string usbExportDir;  // --usb-export DIR: write the files read in direct mode as .txt
    bool usbUnplug = false;    // --usb-unplug: pull the cable after the USB action
    std::vector<std::string> usbInstalls; // --usb-install FILE.os3kapp
    std::vector<int> usbRemoves;          // --usb-remove ID (command 0x05: the applet ID)
    std::vector<std::pair<int, bool>> usbExpectApplets; // --usb-expect-applet ID / --usb-expect-no-applet ID
    std::vector<int> usbAppletIds;        // applet IDs listed after an install or remove
    bool flashLog = false;                // --usb-install FILE.os3kapp  install a SmartApplet in direct mode (repeatable);
//            --usb-remove ID removes one by applet ID (hex with 0x); then the applet list
//            is printed; --usb-expect-applet ID / --usb-expect-no-applet ID check it (hex)
// --flash-log    print the erase and program ranges the firmware applies to the flash
// --watch ADDR  log every change of the RAM byte at ADDR (hex) with the time and pc
// --ir-peer  run a second Neo: print the firmware's erase/program ranges
    std::vector<uint32_t> watches;        // --watch ADDR: log changes of a RAM byte
    std::vector<std::pair<int, std::string>> usbImports; // --usb-import N=FILE
    std::string usbExpectFile; // --usb-expect-file TEXT: a file read over USB must contain TEXT
    bool usbExpectFound = false;
    bool irPeer = false;
    bool irLog = false;
    std::string peerScreenPath;
    std::string peerExpectPath;
    std::string expectRam;
    std::string peerExpectRam;
    std::vector<KeyEvent> keyEvents;
    struct PortEvent {
        double time;
        int port;
        uint8_t value;
    };
    std::vector<PortEvent> portEvents;
    std::vector<double> powerEvents;
    std::vector<std::pair<double, int>> batteryEvents;
    std::vector<uint32_t> breakpoints;
    int breakSkip = 0; // --break-skip: breakpoint hits to pass before stopping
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
    const auto addPress = [&](double time, std::string_view name, int target, double duration = 0.1) {
        const auto position = keymap::positionForName(name);
        if (!position) {
            std::fprintf(stderr, "matneo-check: unknown key '%.*s'\n", static_cast<int>(name.size()), name.data());
            std::exit(2);
        }
        keyEvents.push_back({time, *position, true, target});
        keyEvents.push_back({time + duration, *position, false, target});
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
        else if (arg == "--break-skip" && hasValue) breakSkip = std::atoi(argv[++i]);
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
        else if (arg == "--extra-fonts") extraFonts = true;
        else if (arg == "--ir-nec") irNec = true;
        else if (arg == "--printer" && hasValue) printerPath = argv[++i];
        else if (arg == "--printer-id" && hasValue) printerId = argv[++i];
        else if (arg == "--flash-patch" && hasValue) {
            const std::string value = argv[++i];
            const auto colon = value.find(':');
            const std::string hex = colon == std::string::npos ? "" : value.substr(colon + 1);
            if (hex.empty() || hex.size() % 2) {
                std::fprintf(stderr, "matneo-check: --flash-patch needs ADDR:HEXBYTES\n");
                return 2;
            }
            std::vector<uint8_t> bytes;
            for (size_t k = 0; k < hex.size(); k += 2) {
                bytes.push_back(static_cast<uint8_t>(std::strtoul(hex.substr(k, 2).c_str(), nullptr, 16)));
            }
            flashPatches.emplace_back(parseHex(value.substr(0, colon).c_str()), bytes);
        }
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
        else if (arg == "--power" && hasValue) powerEvents.push_back(std::atof(argv[++i]));
        else if (arg == "--battery" && hasValue) batteryEvents.emplace_back(0.0, std::atoi(argv[++i]));
        else if (arg == "--battery-at" && hasValue) {
            const std::string value = argv[++i];
            const auto colon = value.find(':');
            if (colon == std::string::npos) {
                std::fprintf(stderr, "matneo-check: --battery-at needs T:MILLIVOLTS\n");
                return 2;
            }
            batteryEvents.emplace_back(std::atof(value.substr(0, colon).c_str()), std::atoi(value.substr(colon + 1).c_str()));
        }
        else if (arg == "--usb-cable" && hasValue) usbCableAt = std::atof(argv[++i]);
        else if (arg == "--usb-log" && hasValue) usbLogLimit = std::atoi(argv[++i]);
        else if (arg == "--usb-enumerate" && hasValue) usbActionAt = std::atof(argv[++i]);
        else if (arg == "--usb-verbose") usbVerbose = true;
        else if (arg == "--usb-direct") usbDirect = true;
        else if (arg == "--usb-keyboard" && hasValue) usbKeyboardFor = std::atof(argv[++i]);
        else if (arg == "--usb-unplug") usbUnplug = true;
        else if (arg == "--usb-install" && hasValue) {
            usbInstalls.push_back(argv[++i]);
            usbDirect = true;
        }
        else if (arg == "--usb-remove" && hasValue) {
            usbRemoves.push_back(static_cast<int>(std::strtol(argv[++i], nullptr, 0)));
            usbDirect = true;
        }
        else if (arg == "--flash-log") flashLog = true;
        else if ((arg == "--usb-expect-applet" || arg == "--usb-expect-no-applet") && hasValue)
            usbExpectApplets.emplace_back(static_cast<int>(std::strtol(argv[++i], nullptr, 16)), arg == "--usb-expect-applet");
        else if (arg == "--watch" && hasValue) watches.push_back(parseHex(argv[++i]));
        else if (arg == "--usb-export" && hasValue) {
            usbExportDir = argv[++i];
            usbDirect = true;
        }
        else if (arg == "--usb-import" && hasValue) {
            const std::string value = argv[++i];
            const auto equals = value.find('=');
            if (equals == std::string::npos) {
                std::fprintf(stderr, "matneo-check: --usb-import needs N=FILE\n");
                return 2;
            }
            usbImports.emplace_back(std::atoi(value.substr(0, equals).c_str()), value.substr(equals + 1));
            usbDirect = true;
        }
        else if (arg == "--usb-expect-file" && hasValue) usbExpectFile = argv[++i];
        else if (arg == "--ir-peer") irPeer = true;
        else if (arg == "--ir-log") irLog = true;
        else if (arg == "--peer-screen" && hasValue) peerScreenPath = argv[++i];
        else if (arg == "--peer-expect-screen" && hasValue) peerExpectPath = argv[++i];
        else if (arg == "--expect-ram" && hasValue) expectRam = argv[++i];
        else if (arg == "--peer-expect-ram" && hasValue) peerExpectRam = argv[++i];
        else if (arg == "--hold" && hasValue) {
            const std::string value = argv[++i];
            const auto first = value.find(':');
            const auto second = value.find(':', first + 1);
            if (first == std::string::npos || second == std::string::npos) {
                std::fprintf(stderr, "matneo-check: --hold needs T:SECONDS:KEY\n");
                return 2;
            }
            addPress(std::atof(value.substr(0, first).c_str()), value.substr(second + 1), 0,
                     std::atof(value.substr(first + 1, second - first - 1).c_str()));
        }
        else if ((arg == "--press" || arg == "--type" || arg == "--peer-press" || arg == "--peer-type") && hasValue) {
            const int target = arg.rfind("--peer", 0) == 0 ? 1 : 0;
            const std::string value = argv[++i];
            const auto colon = value.find(':');
            if (colon == std::string::npos) {
                std::fprintf(stderr, "matneo-check: %s needs T:VALUE\n", arg.c_str());
                return 2;
            }
            double time = std::atof(value.substr(0, colon).c_str());
            const std::string text = value.substr(colon + 1);
            if (arg == "--press" || arg == "--peer-press") {
                addPress(time, text, target);
            }
            else {
                for (char c : text) {
                    addPress(time, c == ' ' ? std::string_view{"Space"} : std::string_view{&c, 1}, target);
                    time += 0.25;
                }
            }
        }
        else {
            std::fprintf(stderr, "usage: matneo-check [--dump DIR] [--seconds S] [--trace N] [--log N] [--screen FILE.png]\n"
                                 "  [--expect-screen FILE.png] [--press T:KEY] [--type T:TEXT] [--break ADDR]\n"
                                 "  [--syscalls] [--messages] [--memory ADDR LEN] [--dump-ram FILE]\n"
                                 "  [--ir-peer] [--peer-press T:KEY] [--peer-type T:TEXT] [--peer-screen FILE.png]\n"
                                 "  [--ir-log] [--expect-ram TEXT] [--peer-expect-ram TEXT] [--peer-expect-screen FILE.png]\n");
            return 2;
        }
    }

    EmulatorSession session;
    Machine &machine = session.machine();
    std::unique_ptr<EmulatorSession> peer; // B, when --ir-peer
    if (irPeer) peer = std::make_unique<EmulatorSession>();
    try {
        auto image = FlashImage::fromBackup(dumpDir);
        if (extraFonts) {
            std::vector<std::string> skipped;
            const auto fonts = firmware::extraFontFiles(dumpDir, &skipped);
            for (const auto &line : skipped) std::printf("extra fonts: skipped %s\n", line.c_str());
            if (fonts.empty()) {
                std::fprintf(stderr, "matneo-check: no font applets in %s/extra-fonts\n", dumpDir.c_str());
                return 77;
            }
            for (const auto &path : fonts) appletPaths.push_back(path.string());
        }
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
        if (peer) peer->loadFlash(image.data());
        if (!loadStatePath.empty() && !session.loadState(loadStatePath)) {
            std::fprintf(stderr, "matneo-check: cannot load the state %s\n", loadStatePath.c_str());
            return 1;
        }
        for (const auto &[address, bytes] : flashPatches) {
            const uint32_t offset = address - firmware::flashBase;
            if (address < firmware::flashBase || offset + bytes.size() > session.flash().data().size()) {
                std::fprintf(stderr, "matneo-check: --flash-patch outside the flash\n");
                return 2;
            }
            session.flash().load(offset, bytes);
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
    std::unique_ptr<IrLink> irLink;
    if (peer) {
        peer->onLog = session.onLog;
        peer->reset();
        irLink = std::make_unique<IrLink>(machine, peer->machine());
        irLink->onByte = [irLog](int from, uint8_t value, bool delivered) {
            if (irLog) std::printf("ir %s %02X%s\n", from == 0 ? "A>B" : "B>A", value, delivered ? "" : " lost");
        };
    } else {
        session.onInfrared = [](uint8_t value) { std::printf("ir: %02X\n", value); };
    }
    session.reset();
    if (!printerPath.empty()) {
        session.setPrinter(true, printerId);
        if (usbVerbose) {
            session.usbChip().onHostTransfer = [](const std::string &line) { std::printf("%s\n", line.c_str()); };
            session.printer()->onRequest = [](const std::string &line) { std::printf("printer: %s\n", line.c_str()); };
            session.usbChip().internalHub().onRequest = [](const std::string &line) { std::printf("%s\n", line.c_str()); };
        }
    }

    // Flash programming by the firmware, merged into ranges (docs/usb.md).
    struct FlashRun {
        Flash::Operation operation;
        uint32_t start;
        uint32_t end;
        double time;
    };
    std::vector<FlashRun> flashRuns;
    int usbLogged = 0;
    if (usbLogLimit > 0) {
        session.usbChip().onAccess = [&](const std::string &line) {
            if (usbLogged++ < usbLogLimit) std::printf("%s pc %06X\n", line.c_str(), machine.cpu().pc());
        };
    }
    DebugTracer tracer{machine};
    if (!breakpoints.empty() && traceLength == 0) traceLength = 16;
    tracer.setTraceLength(traceLength);
    tracer.setLogSyscalls(logSyscalls);
    tracer.setLogMessages(logMessages);
    tracer.refreshApplets();
    for (const auto address : breakpoints) tracer.addBreakpoint(address);
    tracer.onLine = [](const std::string &line) { std::printf("%s\n", line.c_str()); };
    // The tracer's per-instruction hook costs time; leave it out when it has nothing to do.
    const bool tracing = traceLength || logSyscalls || logMessages || !breakpoints.empty();
    if (!tracing) machine.onInstruction = nullptr;
    if (logMessages) {
        for (const auto &applet : tracer.applets()) {
            std::printf("handler $%06X %-24s id $%04X\n", applet.entry, applet.name.c_str(), applet.id);
        }
    }
    bool stoppedAtBreak = false;

    double now = 0; // emulated seconds (the system clock changes during boot)
    if (irNec && !peer) {
        session.onInfrared = [&](uint8_t value) {
            const auto &db = machine.dragonBall();
            const double bit = static_cast<double>(db.uartCharacterCycles(1)) / 10 / db.systemClock();
            const uint8_t misc = db.peek8(dragonball::UMISC2 + 1);
            const bool irda = misc & 0x20;
            const bool inverted = misc & 0x04;
            irBytes.push_back({now, value, bit, irda ? !inverted : inverted});
        };
    }
    bool usbActive = false; // a USB action runs (its own step loop)
    std::vector<uint64_t> pcBlocks(1 << 16); // instructions per 256-byte block of the 24-bit address space
    double peerNow = 0;
    if (flashLog) {
        session.flash().onOperation = [&](Flash::Operation operation, uint32_t offset, uint32_t size) {
            if (!flashRuns.empty() && flashRuns.back().operation == operation && operation == Flash::Operation::Program &&
                flashRuns.back().end == offset) {
                flashRuns.back().end = offset + size;
                return;
            }
            flashRuns.push_back({operation, offset, offset + size, now});
        };
    }
    // One instruction of A (and B up to the same time), with the scripted events.
    // False when the CPU halted.
    std::vector<uint8_t> watchValues;
    for (const auto address : watches) watchValues.push_back(machine.peek8(address));
    int breakLogs = 0; // breakpoints hit during a USB action are logged, not stopped at
    // The scripted events are checked only when the earliest pending one is due
    // (times of handled events are -1). B's key events have their own time.
    constexpr double never = std::numeric_limits<double>::infinity();
    const auto nextEvent = [&](int target) {
        double next = never;
        const auto consider = [&](double time) {
            if (time >= 0) next = std::min(next, time);
        };
        for (const auto &event : keyEvents) {
            if (event.target == target) consider(event.time);
        }
        if (target == 0) {
            for (const auto &event : portEvents) consider(event.time);
            for (const auto time : powerEvents) consider(time);
            for (const auto &event : batteryEvents) consider(event.first);
            consider(usbCableAt);
        }
        return next;
    };
    double nextEventTime = nextEvent(0);
    double peerNextEventTime = nextEvent(1);
    const auto runEvents = [&] {
        for (auto &event : portEvents) {
            if (event.time >= 0 && now >= event.time) {
                machine.setPortInput(event.port, event.value);
                event.time = -1;
            }
        }
        if (usbCableAt >= 0 && now >= usbCableAt) {
            session.setUsbCable(true);
            std::printf("usb cable plugged in at %.3f s\n", now);
            usbCableAt = -1;
        }
        for (auto &event : keyEvents) {
            if (event.target == 0 && event.time >= 0 && now >= event.time) {
                machine.setKey(event.position.row, event.position.column, event.down);
                event.time = -1;
            }
        }
        for (auto &time : powerEvents) {
            if (time >= 0 && now >= time) {
                session.pressPowerKey();
                std::printf("%.3f s: on/off key, the Neo is now %s\n", now, session.poweredOff() ? "off" : "on");
                time = -1;
            }
        }
        for (auto &[time, millivolts] : batteryEvents) {
            if (time >= 0 && now >= time) {
                machine.setBatteryMillivolts(millivolts);
                time = -1;
            }
        }
        nextEventTime = nextEvent(0);
    };
    const auto stepAll = [&]() -> bool {
        ++pcBlocks[(machine.cpu().pc() >> 8) & 0xffff];
        for (size_t w = 0; w < watches.size(); ++w) {
            const uint8_t value = machine.peek8(watches[w]);
            if (value != watchValues[w]) {
                std::printf("watch %.4f: $%06X %02X -> %02X (pc $%06X)\n", now, watches[w], watchValues[w], value,
                            machine.cpu().pc());
                watchValues[w] = value;
            }
        }
        if (usbActive && !breakpoints.empty() && tracer.isBreakpoint(machine.cpu().pc()) && machine.cpu().runState() == CpuRunState::Running &&
            breakLogs++ < 5000) {
            const auto r = machine.cpu().registers();
            if (breakLogs <= 3) {
                std::printf("break-log at $%06X (%.4f s)\n%s\nstack:\n%s", r.pc, now, formatRegisters(r).c_str(),
                            formatStack(machine, r.a[7], 24).c_str());
                if (traceLength) std::printf("last instructions:\n%s", tracer.formatTrace().c_str());
            } else {
                // Later hits: one line with d0/a0 and the first stack words.
                std::printf("break-log at $%06X (%.4f s) #%llu d0 %08X a0 %08X sp:", r.pc, now,
                            static_cast<unsigned long long>(machine.cpu().instructionCount()), r.d[0], r.a[0]);
                for (uint32_t i = 0; i < 8; ++i) std::printf(" %08X", machine.peek32(r.a[7] + 4 * i));
                std::printf("\n");
            }
        }
        if (now >= nextEventTime) runEvents();
        const bool wasOff = machine.poweredOff();
        now += static_cast<double>(machine.step()) / machine.dragonBall().systemClock();
        if (!wasOff && machine.poweredOff()) std::printf("%.3f s: the OS switched the Neo off\n", now);
        // B follows A instruction by instruction, so IR bytes arrive within one instruction.
        while (peer && peerNow < now) {
            Machine &other = peer->machine();
            if (peerNow >= peerNextEventTime) {
                for (auto &event : keyEvents) {
                    if (event.target == 1 && event.time >= 0 && peerNow >= event.time) {
                        other.setKey(event.position.row, event.position.column, event.down);
                        event.time = -1;
                    }
                }
                peerNextEventTime = nextEvent(1);
            }
            peerNow += static_cast<double>(other.step()) / other.dragonBall().systemClock();
        }
        machine.takeBreak(); // the tracer's request; this loop stops in front of breakpoints itself
        if (machine.cpu().runState() == CpuRunState::Halted) {
            std::printf("CPU halted (double fault) at pc $%06X\n", machine.cpu().pc());
            return false;
        }
        return true;
    };
    // The PC side of the USB cable (docs/usb.md): advances the emulation itself.
    UsbHost usbHost{session.usbChip(), [&](double seconds) {
                        session.updateUsbInterrupt();
                        const double end = now + seconds;
                        while (now < end && stepAll()) {
                        }
                        session.updateUsbInterrupt();
                    }};
    usbHost.onLog = [&](const std::string &line) {
        if (usbVerbose) std::printf("usb host %.4f: %s\n", now, line.c_str());
    };
    const auto runUsbAction = [&]() {
        usbActive = true;
        session.setUsbCable(true);
        if (!usbHost.waitForFreshConnect(5)) {
            std::printf("usb: the Neo did not connect\n");
            return;
        }
        std::printf("usb: connected at %.3f s\n", now);
        const auto info = usbHost.enumerate();
        if (!info) {
            std::printf("usb: enumeration failed at %.3f s\n", now);
            return;
        }
        std::printf("usb: device %04X:%04X class %02X interface class %02X ep0 %u\n", info->vendor, info->product,
                    info->deviceClass, info->interfaceClass, info->maxPacket0);
        for (const auto &ep : info->endpoints) {
            std::printf("usb:   endpoint %02X attributes %02X max packet %u\n", ep.address, ep.attributes, ep.maxPacket);
        }
        if (usbKeyboardFor > 0) {
            // Poll the interrupt IN endpoint like a PC's HID driver and turn the
            // boot-protocol keyboard reports into text (US layout).
            const double end = now + usbKeyboardFor;
            usb::HidTextCapture capture;
            while (now < end) {
                const auto report = usbHost.inPacket(2, 0.01);
                if (!report) continue;
                capture.feed(*report);
                if (usbVerbose) {
                    std::printf("usb: report");
                    for (const auto byte : *report) std::printf(" %02X", byte);
                    std::printf("\n");
                }
            }
            usbTyped = capture.text();
            std::printf("usb: keyboard reports typed \"%s\"\n", usbTyped.c_str());
            if (!usbExpectFile.empty() && usbTyped.find(usbExpectFile) != std::string::npos) usbExpectFound = true;
            return;
        }
        if (!usbDirect) return;
        const auto direct = usb::switchToDirectMode(usbHost);
        if (!direct) {
            std::printf("usb: switching to direct mode failed at %.3f s\n", now);
            return;
        }
        std::printf("usb: direct mode %04X:%04X at %.3f s\n", direct->vendor, direct->product, now);
        try {
            UsbNeoTransport transport{usbHost, *direct};
            NeoProtocol neo{transport};
            std::printf("usb: protocol version %04X\n", neo.hello());
            for (const auto &path : usbInstalls) {
                const auto image = firmware::readFile(path);
                neo.reset();
                neo.switchApplet(neo::appletSystem);
                neo.installApplet(image);
                std::printf("usb: installed %s (%zu bytes) at %.3f s\n", path.c_str(), image.size(), now);
            }
            for (const int value : usbRemoves) {
                neo.reset();
                neo.switchApplet(neo::appletSystem);
                neo.removeApplet(static_cast<uint16_t>(value));
                std::printf("usb: removed applet slot %d\n", value);
            }
            if (!usbInstalls.empty() || !usbRemoves.empty()) {
                neo.reset();
                neo.switchApplet(neo::appletSystem);
                for (const auto &header : neo.listApplets()) {
                    const auto info = firmware::parseApplet(header);
                    if (!info) continue;
                    usbAppletIds.push_back(info->appletId);
                    std::printf("usb: applet %04X %s %d.%d\n", info->appletId, info->name.c_str(), info->versionMajor,
                                info->versionMinor);
                }
            }
            for (const auto &[index, path] : usbImports) {
                const auto bytes = firmware::readFile(path);
                usb::writeTextFile(neo, neo::appletAlphaWord, index, std::string(bytes.begin(), bytes.end()));
                std::printf("usb: imported %s into AlphaWord file %d\n", path.c_str(), index);
            }
            std::vector<usb::TextFile> files = usb::readTextFiles(neo, neo::appletAlphaWord);
            const auto edit = usb::readTextFiles(neo, usb::appletMatneoEdit);
            files.insert(files.end(), edit.begin(), edit.end());
            if (!usbExportDir.empty()) std::filesystem::create_directories(usbExportDir);
            for (const auto &file : files) {
                std::printf("usb: applet %04X file %d \"%s\" (%zu bytes): %s\n", file.applet, file.index,
                            file.name.c_str(), file.text.size(), file.text.c_str());
                if (!usbExpectFile.empty() && file.text.find(usbExpectFile) != std::string::npos) usbExpectFound = true;
                if (!usbExportDir.empty()) {
                    const auto path = std::filesystem::path{usbExportDir} / usb::exportFileName(file);
                    std::ofstream{path, std::ios::binary} << file.text;
                    std::printf("usb: exported %s\n", path.string().c_str());
                }
            }
            neo.restart(); // back to keyboard mode, as NEO Manager leaves it
        } catch (const std::exception &error) {
            std::printf("usb: protocol error at %.3f s: %s\n", now, error.what());
        }
        if (usbUnplug) {
            usbHost.waitForConnect(3); // the Neo comes back in keyboard mode after the restart
            session.setUsbCable(false);
            std::printf("usb: unplugged at %.3f s\n", now);
        }
    };
    while (now < seconds) {
        const uint32_t pc = machine.cpu().pc();
        if (!breakpoints.empty() && tracer.isBreakpoint(pc) && machine.cpu().runState() == CpuRunState::Running &&
            breakSkip-- <= 0) {
            std::printf("break at $%06X\n", pc);
            stoppedAtBreak = true;
            break;
        }
        if (usbActionAt >= 0 && now >= usbActionAt) {
            usbActionAt = -1;
            runUsbAction();
            continue;
        }
        if (!stepAll()) break;
    }

    if (!printerPath.empty() && session.printer()) {
        const auto &data = session.printer()->received();
        std::ofstream{printerPath, std::ios::binary}.write(reinterpret_cast<const char *>(data.data()),
                                                           static_cast<std::streamsize>(data.size()));
        std::printf("printer: %s, %zu bytes; text:\n%s\n", session.printer()->configured() ? "configured" : "not configured",
                    data.size(), printableText(data).c_str());
    }
    if (irNec) {
        const auto marks = irMarks(irBytes);
        std::printf("ir: %zu bytes, %zu marks\n", irBytes.size(), marks.size());
        if (!marks.empty() && marks.front().pulses > 1) {
            const double period = (marks.front().end - marks.front().start) / marks.front().pulses;
            std::printf("ir: carrier %.1f kHz\n", 1e-3 / period);
        }
        for (const auto &frame : decodeNec(marks)) std::printf("ir: %s\n", describe(frame).c_str());
    }
    if (machine.poweredOff()) std::printf("the Neo is off\n");
    std::printf("lcd: display %s, contrast (electronic volume) %d\n",
                session.lcd().controller(Lcd::Left).displayOn() ? "on" : "off",
                session.lcd().controller(Lcd::Left).volume());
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
    for (uint32_t block = 0; block < pcBlocks.size(); ++block) {
        if (pcBlocks[block]) hot.emplace_back(pcBlocks[block], block << 8);
    }
    std::sort(hot.rbegin(), hot.rend());
    std::printf("hot code (256-byte blocks):");
    for (size_t i = 0; i < std::min<size_t>(hot.size(), 12); ++i) {
        std::printf(" $%06X:%llu", hot[i].second, static_cast<unsigned long long>(hot[i].first));
    }
    std::printf("\n");
    if (!screenPath.empty()) {
        writeGrayPng(screenPath, Lcd::width * 3, Lcd::height * 3,
                     screenGray(session.lcd()));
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
        const auto actual = encodeGrayPng(Lcd::width * 3, Lcd::height * 3,
                                          screenGray(session.lcd()));
        const auto expected = firmware::readFile(expectPath);
        if (std::string(expected.begin(), expected.end()) != actual) {
            std::printf("screen differs from %s\n", expectPath.c_str());
            return 1;
        }
        std::printf("screen matches %s\n", expectPath.c_str());
    }
    if (peer) {
        std::printf("ir link: %llu bytes delivered, %llu lost\n", static_cast<unsigned long long>(irLink->delivered()),
                    static_cast<unsigned long long>(irLink->lost()));
        if (!peerScreenPath.empty()) {
            writeGrayPng(peerScreenPath, Lcd::width * 3, Lcd::height * 3,
                         screenGray(peer->lcd()));
            std::printf("peer screen written to %s\n", peerScreenPath.c_str());
        }
    }
    const auto ramContains = [](Machine &target, const std::string &text) {
        const auto &ram = target.ram();
        return std::search(ram.begin(), ram.end(), text.begin(), text.end()) != ram.end();
    };
    for (const auto &run : flashRuns) {
        const char *what = run.operation == Flash::Operation::Program      ? "program"
                           : run.operation == Flash::Operation::BlockErase ? "erase block"
                                                                           : "erase chip";
        std::printf("flash %.4f: %s $%06X..$%06X (%u bytes)\n", run.time, what, 0x400000 + run.start,
                    0x400000 + run.end - 1, run.end - run.start);
    }
    bool ok = true;
    for (const auto &[id, wanted] : usbExpectApplets) {
        const bool listed = std::find(usbAppletIds.begin(), usbAppletIds.end(), id) != usbAppletIds.end();
        std::printf("usb applet %04X %s\n", id, listed ? "is installed" : "is not installed");
        ok = ok && listed == wanted;
    }
    if (!usbExpectFile.empty()) {
        std::printf("usb file %s \"%s\"\n", usbExpectFound ? "contains" : "does not contain", usbExpectFile.c_str());
        ok = ok && usbExpectFound;
    }
    if (!peerExpectPath.empty()) {
        bool same = false;
        if (peer) {
            const auto actual = encodeGrayPng(Lcd::width * 3, Lcd::height * 3,
                                              screenGray(peer->lcd()));
            const auto expected = firmware::readFile(peerExpectPath);
            same = std::string(expected.begin(), expected.end()) == actual;
        }
        std::printf("peer screen %s %s\n", same ? "matches" : "differs from", peerExpectPath.c_str());
        ok = ok && same;
    }
    if (!expectRam.empty()) {
        const bool found = ramContains(machine, expectRam);
        std::printf("RAM %s \"%s\"\n", found ? "contains" : "does not contain", expectRam.c_str());
        ok = ok && found;
    }
    if (!peerExpectRam.empty()) {
        const bool found = peer && ramContains(peer->machine(), peerExpectRam);
        std::printf("peer RAM %s \"%s\"\n", found ? "contains" : "does not contain", peerExpectRam.c_str());
        ok = ok && found;
    }
    return ok ? 0 : 1;
}
