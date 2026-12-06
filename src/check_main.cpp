// matneo-check: runs the firmware headless and reports what happened.
//
//   matneo-check [--dump DIR] [--seconds S] [--trace N] [--log N] [--screen FILE.png]
//
// --dump     the backup directory with the firmware (default: the build's MATNEO_DUMP_DIR)
// --seconds  emulated seconds to run (default 2)
// --trace    print the last N instructions (pc and opcode) at the end
// --log      print at most N log lines (unmapped accesses, unknown registers)
// --screen   write the LCD as a PNG (3x scale) at the end
// --expect-screen FILE.png  exit 1 unless the LCD at the end equals this PNG
// --applet   FILE.os3kapp adds a SmartApplet to the flash image; may be repeated
// --press    T:KEY presses KEY (a name from keymap.cpp, e.g. Y, Enter, Space) at
//            T seconds for 0.1 s; may be repeated. --type T:TEXT types letters,
//            digits and spaces from T on, 0.25 s per key.

#include "emulator_session.h"
#include "firmware.h"
#include "keymap.h"
#include "png_writer.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <string>

#ifndef MATNEO_DUMP_DIR
#define MATNEO_DUMP_DIR "alphasmart-neo-backup"
#endif

using namespace matneo;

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
        else if (arg == "--expect-screen" && hasValue) expectPath = argv[++i];
        else if (arg == "--applet" && hasValue) appletPaths.push_back(argv[++i]);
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
            std::fprintf(stderr, "usage: matneo-check [--dump DIR] [--seconds S] [--trace N] [--log N] [--screen FILE.png]\n");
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

    double now = 0; // emulated seconds (the system clock changes during boot)
    std::deque<std::pair<uint32_t, uint16_t>> trace;
    std::map<uint32_t, uint64_t> pcBlocks; // 256-byte blocks
    while (now < seconds) {
        const uint32_t pc = machine.cpu().pc();
        if (traceLength) {
            trace.emplace_back(pc, static_cast<uint16_t>(machine.peek8(pc) << 8 | machine.peek8(pc + 1)));
            if (trace.size() > traceLength) trace.pop_front();
        }
        ++pcBlocks[pc & ~0xffu];
        for (auto &event : keyEvents) {
            if (event.time >= 0 && now >= event.time) {
                machine.setKey(event.position.row, event.position.column, event.down);
                event.time = -1;
            }
        }
        now += static_cast<double>(machine.step()) / machine.dragonBall().systemClock();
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
    for (const auto &[pc, opcode] : trace) std::printf("  %06X  %04X\n", pc, opcode);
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
