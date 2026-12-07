#include "machine.h"

#include <algorithm>
#include <cstdio>

namespace matneo {

using namespace machine;

const char *machine::deviceName(Device device) {
    switch (device) {
    case Device::Ram:
        return "RAM";
    case Device::Flash:
        return "flash";
    case Device::LcdRight:
        return "LCD right";
    case Device::LcdLeft:
        return "LCD left";
    case Device::Usb:
        return "USB";
    case Device::Registers:
        return "registers";
    default:
        return "unmapped";
    }
}

Machine::Machine() {
    _dragonBall.portInput = [this](int port) -> uint8_t {
        if (port == dragonball::portD) return keyboardColumns() & _portInputs[dragonball::portD];
        if (port == dragonball::portM) {
            const uint8_t level = _portInputs[dragonball::portM];
            return static_cast<uint8_t>(batteryComparator() ? level : (level & ~0x20));
        }
        return _portInputs[static_cast<size_t>(port)];
    };
    // PG2 is the power latch's "off" input: a falling edge on the output
    // switches the Neo off (OS 3.14 at $426A9E, $426ADC).
    _dragonBall.onPortOutput = [this](int port, uint8_t value, uint8_t direction) {
        if (port != dragonball::portG || !(direction & 0x04)) return;
        const bool high = value & 0x04;
        if (_powerPinHigh && !high) powerOff();
        _powerPinHigh = high;
    };
    _dragonBall.onUnhandled = [this](uint16_t offset, bool write, uint32_t value, int) {
        char text[96];
        std::snprintf(text, sizeof text, "%s unknown register %s value $%X at pc $%06X", write ? "write" : "read",
                      dragonball::registerName(offset).c_str(), value, _cpu.pc());
        log(text);
    };
}

void Machine::setFlash(std::vector<uint8_t> image) {
    image.resize(0x400000, 0xff);
    _flash = std::move(image);
}

void Machine::attach(Device device, IDevice *implementation) {
    _devices[static_cast<size_t>(device)] = implementation;
}

void Machine::reset() {
    _poweredOff = false;
    _powerPinHigh = false;
    _batteryCharging = false;
    _batteryCounting = false;
    _dragonBall.reset();
    _mapGeneration = ~0u;
    _cpu.reset();
    _cycles = 0;
}

void Machine::log(const std::string &text) {
    if (onLog) onLog(text);
}

void Machine::unmapped(uint32_t address, bool write, uint32_t value, int size) {
    if (_unmappedLogged >= 200) return;
    ++_unmappedLogged;
    char text[96];
    std::snprintf(text, sizeof text, "%s%d unmapped $%08X value $%X at pc $%06X", write ? "write" : "read", size * 8,
                  address, value, _cpu.pc());
    log(text);
}

// ------------------------------------------------------------------ decode

void Machine::updateMap() const {
    _mapGeneration = _dragonBall.chipSelectGeneration();
    const auto window = [this](int group, int signal, Device device) {
        const auto cs = _dragonBall.chipSelect(group, signal);
        return cs.enabled ? Window{cs.base, cs.size, device} : Window{};
    };
    _windows[0] = window(1, 0, Device::Ram);
    _windows[1] = window(0, 0, Device::Flash);
    _windows[2] = window(2, 0, Device::LcdRight);
    _windows[3] = window(2, 1, Device::LcdLeft);
    _windows[4] = window(3, 0, Device::Usb);
}

Device Machine::decode(uint32_t address, uint32_t &offset) const {
    if (address >= dragonball::registerBase) {
        offset = address - dragonball::registerBase;
        return Device::Registers;
    }
    if (address >= 0xfffc0000) {
        offset = 0;
        return Device::None; // bootstrap and emulator space
    }
    // SCR DMAP (bit 2, set at reset): the registers also appear at
    // 0x00FFF000-0x00FFFFFF (MC68VZ328UM 3.1 and 5.2.1).
    if ((address & 0xfffff000u) == 0x00fff000u && (_dragonBall.peek8(dragonball::SCR) & 0x04)) {
        offset = address - 0x00fff000u;
        return Device::Registers;
    }
    if (_dragonBall.bootMode()) {
        offset = address & 0x3fffff;
        return Device::Flash;
    }
    if (_mapGeneration != _dragonBall.chipSelectGeneration()) updateMap();
    // Accesses come in runs (code from flash, data in RAM): try the last hit first.
    const Window &last = _windows[_lastWindow];
    if (last.device != Device::None && address - last.base < last.size) {
        offset = address - last.base;
        return last.device;
    }
    for (size_t index = 0; index < _windows.size(); ++index) {
        const Window &window = _windows[index];
        if (window.device != Device::None && address - window.base < window.size) {
            _lastWindow = index;
            offset = address - window.base;
            return window.device;
        }
    }
    offset = 0;
    return Device::None;
}

// ------------------------------------------------------------------ access

uint8_t Machine::read8(uint32_t address) {
    uint32_t offset = 0;
    const Device device = decode(address, offset);
    switch (device) {
    case Device::Ram:
        return _ram[offset & (ramSize - 1)];
    case Device::Registers:
        return _dragonBall.read8(static_cast<uint16_t>(offset));
    case Device::Flash:
        if (auto *flash = _devices[static_cast<size_t>(Device::Flash)]) return flash->read8(offset);
        return _flash[offset & 0x3fffff];
    case Device::None:
        unmapped(address, false, 0, 1);
        return 0xff;
    default:
        if (auto *implementation = _devices[static_cast<size_t>(device)]) return implementation->read8(offset);
        unmapped(address, false, 0, 1);
        return 0xff;
    }
}

uint16_t Machine::read16(uint32_t address) {
    uint32_t offset = 0;
    const Device device = decode(address, offset);
    switch (device) {
    case Device::Ram:
        offset &= ramSize - 1;
        return static_cast<uint16_t>(_ram[offset] << 8 | _ram[offset + 1]);
    case Device::Registers:
        return _dragonBall.read16(static_cast<uint16_t>(offset));
    case Device::Flash:
        if (auto *flash = _devices[static_cast<size_t>(Device::Flash)]) return flash->read16(offset);
        offset &= 0x3fffff;
        return static_cast<uint16_t>(_flash[offset] << 8 | _flash[offset + 1]);
    case Device::None:
        unmapped(address, false, 0, 2);
        return 0xffff;
    default:
        if (auto *implementation = _devices[static_cast<size_t>(device)]) return implementation->read16(offset);
        unmapped(address, false, 0, 2);
        return 0xffff;
    }
}

void Machine::write8(uint32_t address, uint8_t value) {
    uint32_t offset = 0;
    const Device device = decode(address, offset);
    switch (device) {
    case Device::Ram:
        _ram[offset & (ramSize - 1)] = value;
        return;
    case Device::Registers:
        _dragonBall.write8(static_cast<uint16_t>(offset), value);
        return;
    case Device::Flash:
        // CSA bit 15 (RO): the OS clears it around its flash routines.
        if (_dragonBall.peek8(dragonball::CSA) & 0x80) return;
        if (auto *flash = _devices[static_cast<size_t>(Device::Flash)]) flash->write8(offset, value);
        else unmapped(address, true, value, 1);
        return;
    default:
        if (auto *implementation = _devices[static_cast<size_t>(device)]) {
            implementation->write8(offset, value);
            return;
        }
        unmapped(address, true, value, 1);
        return;
    }
}

void Machine::write16(uint32_t address, uint16_t value) {
    uint32_t offset = 0;
    const Device device = decode(address, offset);
    switch (device) {
    case Device::Ram:
        offset &= ramSize - 1;
        _ram[offset] = static_cast<uint8_t>(value >> 8);
        _ram[offset + 1] = static_cast<uint8_t>(value);
        return;
    case Device::Registers:
        _dragonBall.write16(static_cast<uint16_t>(offset), value);
        return;
    case Device::Flash:
        // CSA bit 15 (RO): the OS clears it around its flash routines.
        if (_dragonBall.peek8(dragonball::CSA) & 0x80) return;
        if (auto *flash = _devices[static_cast<size_t>(Device::Flash)]) flash->write16(offset, value);
        else unmapped(address, true, value, 2);
        return;
    default:
        if (auto *implementation = _devices[static_cast<size_t>(device)]) {
            implementation->write16(offset, value);
            return;
        }
        unmapped(address, true, value, 2);
        return;
    }
}

uint8_t Machine::peek8(uint32_t address) const {
    uint32_t offset = 0;
    switch (decode(address, offset)) {
    case Device::Ram:
        return _ram[offset & (ramSize - 1)];
    case Device::Flash:
        if (const auto *flash = _devices[static_cast<size_t>(Device::Flash)]) return flash->peek8(offset);
        return _flash[offset & 0x3fffff];
    case Device::Registers:
        return _dragonBall.peek8(static_cast<uint16_t>(offset));
    case Device::None:
        return 0xff;
    default: {
        const auto *device = _devices[static_cast<size_t>(decode(address, offset))];
        return device ? device->peek8(offset) : 0xff;
    }
    }
}

uint32_t Machine::peek32(uint32_t address) const {
    uint32_t value = 0;
    for (int i = 0; i < 4; ++i) value = value << 8 | peek8(address + static_cast<uint32_t>(i));
    return value;
}

// ---------------------------------------------------------------- running

void Machine::powerOff() {
    if (_poweredOff) return;
    _poweredOff = true;
    log("power off");
    if (onPowerOff) onPowerOff();
}

void Machine::powerOn() {
    reset();
}

// PM5 is the battery sense comparator. The OS raises PM4, waits, clears it
// and counts loop passes (26 cycles each) until PM5 goes high; it converts
// the count n to millivolts as 7881064 / n + 997 (OS 3.14 at $4271C2,
// $427232, $427382, with the default calibration $830).
bool Machine::batteryComparator() {
    if (_dragonBall.peek8(0x449) & 0x10) {
        _batteryCharging = true;
        return false;
    }
    if (_batteryCharging) {
        _batteryCharging = false;
        _batteryCounting = true;
        _batteryEdge = _cycles;
    }
    if (!_batteryCounting) return true;
    const int above = _batteryMillivolts - 997;
    const uint64_t passes = above > 0 ? std::min<uint64_t>(7881064 / static_cast<uint64_t>(above), 0xfffe) : 0xffff;
    return _cycles - _batteryEdge >= passes * 26;
}

int Machine::step() {
    if (_poweredOff) [[unlikely]] {
        // Off: time passes (1 ms per call), nothing runs.
        const int cycles = static_cast<int>(_dragonBall.systemClock() / 1000);
        _dragonBall.tickClock32Only(cycles); // the RTC keeps time
        _cycles += static_cast<uint64_t>(cycles);
        return cycles;
    }
    if (onInstruction) [[unlikely]] onInstruction();
    if (_cpu.pc() == _watchPc) [[unlikely]] _watchHit = true;
    int cycles = _cpu.step();
    if (_cpu.runState() == CpuRunState::Stopped) {
        // Nothing happens until an interrupt: skip to the next CLK32 edge.
        cycles = std::max(cycles, _dragonBall.cyclesToNextClock32());
    }
    _dragonBall.tick(cycles);
    _cpu.setInterruptLevel(_dragonBall.interruptLevel());
    _cycles += static_cast<uint64_t>(cycles);
    return cycles;
}

void Machine::run(int64_t cycles) {
    const uint64_t end = _cycles + static_cast<uint64_t>(cycles);
    while (_cycles < end) {
        step();
        if (_breakRequested) [[unlikely]] break;
    }
}

// --------------------------------------------------------------- keyboard

void Machine::setPortInput(int port, uint8_t value) {
    if (port < 0 || port >= dragonball::portCount) return;
    _portInputs[static_cast<size_t>(port)] = value;
    _dragonBall.inputsChanged();
}

void Machine::setKey(int row, int column, bool down) {
    if (row < 0 || row >= keyRows || column < 0 || column >= keyColumns) return;
    const uint8_t bit = static_cast<uint8_t>(1u << column);
    if (down) _keys[static_cast<size_t>(row)] |= bit;
    else _keys[static_cast<size_t>(row)] &= static_cast<uint8_t>(~bit);
    _anyKeyDown = std::any_of(_keys.begin(), _keys.end(), [](uint8_t columns) { return columns != 0; });
    _dragonBall.inputsChanged();
}

bool Machine::keyDown(int row, int column) const {
    if (row < 0 || row >= keyRows || column < 0 || column >= keyColumns) return false;
    return _keys[static_cast<size_t>(row)] & (1u << column);
}

// Port D reads the columns (active low) of every row that is driven low:
// rows 0-7 on PC7-PC0, row 9 on PB5, rows 10-15 on PK7-PK2 (docs/hardware.md).
uint8_t Machine::keyboardColumns() const {
    if (!_anyKeyDown) return 0xff; // the common case, read on every keyboard interrupt check
    const auto driven = [this](int port, int bit) {
        const uint8_t direction = _dragonBall.portDirection(port);
        const uint8_t data = _dragonBall.portData(port);
        return (direction & (1u << bit)) && !(data & (1u << bit));
    };
    uint8_t columns = 0;
    for (int row = 0; row < 8; ++row) {
        if (driven(dragonball::portC, 7 - row)) columns |= _keys[static_cast<size_t>(row)];
    }
    if (driven(dragonball::portB, 5)) columns |= _keys[9];
    for (int row = 10; row < 16; ++row) {
        if (driven(dragonball::portK, 17 - row)) columns |= _keys[static_cast<size_t>(row)];
    }
    return static_cast<uint8_t>(~columns);
}

} // namespace matneo
