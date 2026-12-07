#pragma once

// The AlphaSmart Neo: DragonBall VZ, 512 KiB SRAM on CSB0, NOR flash on CSA0,
// two LCD controllers on CSC0/CSC1, USB controller on CSD0, keyboard matrix
// on ports B/C/D/K. See docs/hardware.md.

#include "cpu.h"
#include "dragonball.h"

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace matneo {

namespace machine {

constexpr uint32_t ramSize = 0x80000;
constexpr int keyRows = 16;
constexpr int keyColumns = 8;

// Devices on the chip selects, for logging and decoding.
enum class Device : uint8_t {
    None,
    Ram,
    Flash,
    LcdRight, // CSC0
    LcdLeft,  // CSC1
    Usb,      // CSD0
    Registers,
};

const char *deviceName(Device device);

} // namespace machine

// Memory-mapped device on a chip select. Offsets are relative to its base.
class IDevice {
public:
    virtual ~IDevice() = default;
    virtual uint8_t read8(uint32_t offset) = 0;
    virtual uint16_t read16(uint32_t offset) {
        return static_cast<uint16_t>(read8(offset) << 8 | read8(offset + 1));
    }
    virtual void write8(uint32_t offset, uint8_t value) = 0;
    // Side-effect free read for debuggers.
    virtual uint8_t peek8(uint32_t) const { return 0xff; }
    virtual void write16(uint32_t offset, uint16_t value) {
        write8(offset, static_cast<uint8_t>(value >> 8));
        write8(offset + 1, static_cast<uint8_t>(value));
    }
};

class Machine final : public ICpuBus {
public:
    // Log lines about unmapped or unimplemented accesses.
    std::function<void(const std::string &)> onLog;
    // Debug hook, called before every instruction when set (tracers, debuggers).
    // It may call requestBreak() to make run() return after that instruction.
    std::function<void()> onInstruction;

    Machine();
    Machine(const Machine &) = delete;
    Machine &operator=(const Machine &) = delete;

    // The flash contents (4 MiB at $400000). Takes effect immediately.
    void setFlash(std::vector<uint8_t> image);
    // Attach the devices on CSA (flash), CSC (LCD halves) and CSD (USB).
    void attach(machine::Device device, IDevice *implementation);

    // Hardware reset: peripherals to reset values, CPU reset exception.
    void reset();

    // Run one CPU instruction and advance the peripherals. Returns cycles.
    int step();
    // Run at least `cycles` system clock cycles, or until a break is requested.
    void run(int64_t cycles);
    void requestBreak() { _breakRequested = true; }
    // True once after requestBreak(); clears the request.
    bool takeBreak() {
        const bool requested = _breakRequested;
        _breakRequested = false;
        return requested;
    }

    // A cheap watch on one address (one compare per instruction, unlike onInstruction):
    // watchHit() turns true when an instruction at `address` is about to run. The frontend
    // uses it to see the OS deliver its first IDLE message after a restart.
    void watchPc(uint32_t address) {
        _watchPc = address;
        _watchHit = false;
    }
    void unwatchPc() { _watchPc = noWatch; }
    bool watchHit() const { return _watchHit; }

    // Level of a port's input pins that are not driven by anything else
    // (default: high, port C low through its pull-downs). For experiments and
    // for wiring like battery sense or the USB cable detection.
    void setPortInput(int port, uint8_t value);
    uint8_t portInput(int port) const { return _portInputs[static_cast<size_t>(port)]; }

    // Power (docs/hardware.md, Power). The OS switches the Neo off by pulsing
    // PG2 low (auto power-off, the power-on check); the on/off key is not in
    // the matrix but drives the power circuit directly. While off the CPU does
    // not run (step() only lets time pass); RAM is kept. powerOn() is a reset.
    bool poweredOff() const { return _poweredOff; }
    void powerOff();
    void powerOn();
    // Called when the power goes off (by the OS or powerOff()).
    std::function<void()> onPowerOff;

    // Battery voltage in millivolts as the OS measures it (an RC timing loop
    // on PM4/PM5, docs/hardware.md). Default 4500 (three fresh AA cells).
    void setBatteryMillivolts(int millivolts) { _batteryMillivolts = millivolts; }
    int batteryMillivolts() const { return _batteryMillivolts; }

    // Key matrix: row 0-15, column 0-7.
    void setKey(int row, int column, bool down);
    bool keyDown(int row, int column) const;

    Cpu &cpu() { return _cpu; }
    DragonBall &dragonBall() { return _dragonBall; }
    std::vector<uint8_t> &ram() { return _ram; }
    std::vector<uint8_t> &flash() { return _flash; }
    uint64_t cycles() const { return _cycles; }

    // Side-effect free read for debuggers and tests.
    uint8_t peek8(uint32_t address) const;
    uint32_t peek32(uint32_t address) const;

    machine::Device decode(uint32_t address, uint32_t &offset) const;

    // ICpuBus
    uint8_t read8(uint32_t address) override;
    uint16_t read16(uint32_t address) override;
    void write8(uint32_t address, uint8_t value) override;
    void write16(uint32_t address, uint16_t value) override;
    uint8_t interruptVector(int level) override { return _dragonBall.interruptVector(level); }
    void resetDevices() override {}

private:
    struct Window {
        uint32_t base = 0;
        uint32_t size = 0;
        machine::Device device = machine::Device::None;
    };

    void updateMap() const;
    uint8_t keyboardColumns() const;
    bool batteryComparator();
    void log(const std::string &text);
    void unmapped(uint32_t address, bool write, uint32_t value, int size);

    Cpu _cpu{*this};
    DragonBall _dragonBall;
    std::vector<uint8_t> _ram = std::vector<uint8_t>(machine::ramSize);
    std::vector<uint8_t> _flash = std::vector<uint8_t>(0x400000, 0xff);
    std::array<IDevice *, 7> _devices{};
    std::array<uint8_t, machine::keyRows> _keys{}; // bit per column, 1 = down
    bool _anyKeyDown = false;
    // Port B bit 1 and port F bit 6 low: running on batteries, no external
    // power (OS 3.14 power source detection at $4257BC, docs/hardware.md).
    std::array<uint8_t, dragonball::portCount> _portInputs{0xff, 0xfd, 0x00, 0xff, 0xff, 0xbf, 0xff, 0xff, 0xff, 0xff};
    mutable std::array<Window, 5> _windows{};
    mutable uint32_t _mapGeneration = ~0u;
    mutable size_t _lastWindow = 0;
    uint64_t _cycles = 0;
    int _unmappedLogged = 0;
    bool _poweredOff = false;
    bool _powerPinHigh = false;
    int _batteryMillivolts = 4500;
    bool _batteryCharging = false;
    bool _batteryCounting = false;
    uint64_t _batteryEdge = 0;
    bool _breakRequested = false;
    static constexpr uint32_t noWatch = 0xffffffff; // odd: never a PC
    uint32_t _watchPc = noWatch;
    bool _watchHit = false;
};

} // namespace matneo
