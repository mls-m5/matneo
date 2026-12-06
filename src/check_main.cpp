// matneo-check: runs the firmware headless and reports what happened.
//
//   matneo-check [--dump DIR] [--seconds S] [--trace N] [--log N]
//
// --dump     the backup directory with the firmware (default: the build's MATNEO_DUMP_DIR)
// --seconds  emulated seconds to run (default 2)
// --trace    print the last N instructions (pc and opcode) at the end
// --log      print at most N log lines (unmapped accesses, unknown registers)

#include "firmware.h"
#include "machine.h"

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

// Counts accesses to a device that is not emulated yet.
class AccessCounter final : public IDevice {
public:
    explicit AccessCounter(const char *name) : _name(name) {}
    uint8_t read8(uint32_t offset) override {
        ++reads[offset];
        return 0xff;
    }
    void write8(uint32_t offset, uint8_t value) override {
        ++writes[offset];
        if (writeLog.size() < 64) writeLog.push_back(static_cast<uint16_t>((offset & 0xff) << 8 | value));
    }
    void print() const {
        if (reads.empty() && writes.empty()) return;
        std::printf("%s:", _name);
        for (const auto &[offset, count] : reads) std::printf(" r[%X]=%d", offset, count);
        for (const auto &[offset, count] : writes) std::printf(" w[%X]=%d", offset, count);
        std::printf("\n  first writes (offset:value):");
        for (auto entry : writeLog) std::printf(" %X:%02X", entry >> 8, entry & 0xff);
        std::printf("\n");
    }
    std::map<uint32_t, int> reads;
    std::map<uint32_t, int> writes;
    std::vector<uint16_t> writeLog;

private:
    const char *_name;
};

} // namespace

int main(int argc, char **argv) {
    std::string dumpDir = MATNEO_DUMP_DIR;
    double seconds = 2;
    size_t traceLength = 0;
    int logLimit = 100;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        const bool hasValue = i + 1 < argc;
        if (arg == "--dump" && hasValue) dumpDir = argv[++i];
        else if (arg == "--seconds" && hasValue) seconds = std::atof(argv[++i]);
        else if (arg == "--trace" && hasValue) traceLength = static_cast<size_t>(std::atoi(argv[++i]));
        else if (arg == "--log" && hasValue) logLimit = std::atoi(argv[++i]);
        else {
            std::fprintf(stderr, "usage: matneo-check [--dump DIR] [--seconds S] [--trace N] [--log N]\n");
            return 2;
        }
    }

    Machine machine;
    try {
        const auto image = FlashImage::fromBackup(dumpDir);
        for (const auto &applet : image.applets()) {
            std::printf("applet $%06X %-24s id $%04X %d.%d\n", applet.address, applet.name.c_str(), applet.appletId,
                        applet.versionMajor, applet.versionMinor);
        }
        machine.setFlash(image.data());
    }
    catch (const std::exception &error) {
        std::fprintf(stderr, "matneo-check: %s\n", error.what());
        return 77;
    }

    int logged = 0;
    machine.onLog = [&](const std::string &line) {
        if (logged++ < logLimit) std::printf("log: %s\n", line.c_str());
    };
    AccessCounter lcdLeft{"LCD left"}, lcdRight{"LCD right"}, usb{"USB"};
    machine.attach(machine::Device::LcdLeft, &lcdLeft);
    machine.attach(machine::Device::LcdRight, &lcdRight);
    machine.attach(machine::Device::Usb, &usb);
    machine.reset();

    const auto cycles = static_cast<uint64_t>(seconds * machine.dragonBall().systemClock());
    std::deque<std::pair<uint32_t, uint16_t>> trace;
    std::map<uint32_t, uint64_t> pcBlocks; // 256-byte blocks
    while (machine.cycles() < cycles) {
        const uint32_t pc = machine.cpu().pc();
        if (traceLength) {
            trace.emplace_back(pc, static_cast<uint16_t>(machine.peek8(pc) << 8 | machine.peek8(pc + 1)));
            if (trace.size() > traceLength) trace.pop_front();
        }
        ++pcBlocks[pc & ~0xffu];
        machine.step();
        if (machine.cpu().runState() == CpuRunState::Halted) {
            std::printf("CPU halted (double fault) at pc $%06X\n", machine.cpu().pc());
            break;
        }
    }

    const auto regs = machine.cpu().registers();
    std::printf("after %llu cycles (%.3f s), %llu instructions: pc $%06X sr $%04X state %d\n",
                static_cast<unsigned long long>(machine.cycles()),
                static_cast<double>(machine.cycles()) / machine.dragonBall().systemClock(),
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
    lcdLeft.print();
    lcdRight.print();
    usb.print();
    for (const auto &[pc, opcode] : trace) std::printf("  %06X  %04X\n", pc, opcode);
    return 0;
}
