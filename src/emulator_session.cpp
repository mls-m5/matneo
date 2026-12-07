#include "emulator_session.h"

#include "keymap.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>

namespace matneo {

namespace {

constexpr char stateMagic[8] = {'M', 'A', 'T', 'N', 'E', 'O', '1', '\n'};

} // namespace

class EmulatorSession::FlashPort final : public IDevice {
public:
    explicit FlashPort(Flash &flash) : _flash(flash) {}
    uint8_t read8(uint32_t offset) override { return _flash.read8(offset & 0x3fffff); }
    uint16_t read16(uint32_t offset) override { return _flash.read16(offset & 0x3fffff); }
    void write8(uint32_t offset, uint8_t value) override { _flash.write8(offset & 0x3fffff, value); }
    void write16(uint32_t offset, uint16_t value) override { _flash.write16(offset & 0x3fffff, value); }
    uint8_t peek8(uint32_t offset) const override { return _flash.data()[offset & 0x3fffff]; }

private:
    Flash &_flash;
};

// One ST7565R: A0 (address bit 0) selects command (0) or data (1).
class EmulatorSession::LcdPort final : public IDevice {
public:
    LcdPort(Lcd &lcd, Lcd::Controller controller) : _lcd(lcd), _controller(controller) {}
    uint8_t read8(uint32_t offset) override {
        return (offset & 1) ? _lcd.readData(_controller) : _lcd.readStatus(_controller);
    }
    void write8(uint32_t offset, uint8_t value) override {
        if (offset & 1) _lcd.writeData(_controller, value);
        else _lcd.writeCommand(_controller, value);
    }
    uint8_t peek8(uint32_t offset) const override { return (offset & 1) ? 0xff : _lcd.readStatus(_controller); }

private:
    Lcd &_lcd;
    Lcd::Controller _controller;
};

// The ISP1763A USB controller on CSD ($02000000). Every access may change its
// INT output, which drives the DragonBall's IRQ5 input.
class EmulatorSession::UsbPort final : public IDevice {
public:
    UsbPort(Isp1763 &chip, DragonBall &dragonBall) : _chip(chip), _dragonBall(dragonBall) {}
    uint8_t read8(uint32_t offset) override {
        const uint8_t value = _chip.read8(offset & 0xff);
        update();
        return value;
    }
    uint16_t read16(uint32_t offset) override {
        const uint16_t value = _chip.read16(offset & 0xff);
        update();
        return value;
    }
    void write8(uint32_t offset, uint8_t value) override {
        _chip.write8(offset & 0xff, value);
        update();
    }
    void write16(uint32_t offset, uint16_t value) override {
        _chip.write16(offset & 0xff, value);
        update();
    }
    uint8_t peek8(uint32_t offset) const override {
        const uint16_t word = _chip.peek16(offset & 0xfe);
        return static_cast<uint8_t>((offset & 1) ? word : word >> 8);
    }
    void update() { _dragonBall.setInterruptInput(dragonball::irqIrq5, _chip.interrupt()); }

private:
    Isp1763 &_chip;
    DragonBall &_dragonBall;
};

EmulatorSession::EmulatorSession()
    : _flashPort(std::make_unique<FlashPort>(_flash)),
      _lcdLeft(std::make_unique<LcdPort>(_lcd, Lcd::Left)),
      _lcdRight(std::make_unique<LcdPort>(_lcd, Lcd::Right)),
      _usb(std::make_unique<UsbPort>(_usbChip, _machine.dragonBall())) {
    _machine.attach(machine::Device::Flash, _flashPort.get());
    _machine.attach(machine::Device::LcdLeft, _lcdLeft.get());
    _machine.attach(machine::Device::LcdRight, _lcdRight.get());
    _machine.attach(machine::Device::Usb, _usb.get());
    _machine.onLog = [this](const std::string &line) {
        if (onLog) onLog(line);
    };
    // Off, the panel shows nothing. The controllers keep their settings: the
    // OS's warm start after power-on only switches the display on again.
    _machine.onPowerOff = [this] {
        _lcd.writeCommand(Lcd::Left, 0xae);
        _lcd.writeCommand(Lcd::Right, 0xae);
    };
    _machine.dragonBall().onUartTransmit = [this](int uart, uint8_t value) {
        if (uart == 1 && onInfrared) onInfrared(value);
    };
}

EmulatorSession::~EmulatorSession() = default;

void EmulatorSession::loadFlash(const std::vector<uint8_t> &image) {
    _flash.load(0, image);
    _flash.clearDirty();
}

bool EmulatorSession::saveState(const std::filesystem::path &path) const {
    std::ofstream file{path, std::ios::binary};
    if (!file) return false;
    auto &machine = const_cast<Machine &>(_machine);
    file.write(stateMagic, sizeof stateMagic);
    file.write(reinterpret_cast<const char *>(machine.ram().data()), static_cast<std::streamsize>(machine.ram().size()));
    const auto flash = _flash.data();
    file.write(reinterpret_cast<const char *>(flash.data()), static_cast<std::streamsize>(flash.size()));
    return static_cast<bool>(file);
}

bool EmulatorSession::loadState(const std::filesystem::path &path) {
    std::ifstream file{path, std::ios::binary};
    if (!file) return false;
    std::vector<char> data{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
    const size_t ramSize = _machine.ram().size();
    const size_t flashSize = _flash.data().size();
    if (data.size() != sizeof stateMagic + ramSize + flashSize ||
        !std::equal(stateMagic, stateMagic + sizeof stateMagic, data.begin())) {
        return false;
    }
    std::copy_n(data.begin() + sizeof stateMagic, ramSize, _machine.ram().begin());
    const auto *flash = reinterpret_cast<const uint8_t *>(data.data() + sizeof stateMagic + ramSize);
    _flash.load(0, {flash, flashSize});
    _flash.clearDirty();
    return true;
}

void EmulatorSession::reset() {
    _usbChip.reset();
    _usb->update();
    _flash.reset();
    _lcd.reset();
    _machine.reset();
}

void EmulatorSession::run(double seconds) {
    // In slices, so a change of the system clock (the OS raises the PLL at
    // boot) still gives the requested emulated time.
    while (seconds > 1e-9) {
        const double slice = std::min(seconds, 0.001);
        const uint32_t clock = _machine.dragonBall().systemClock();
        const uint64_t start = _machine.cycles();
        _machine.run(static_cast<int64_t>(slice * clock));
        seconds -= static_cast<double>(_machine.cycles() - start) / clock;
        if (_machine.cycles() == start) break; // powered off or halted
    }
}

void EmulatorSession::pressPowerKey() {
    if (_machine.poweredOff()) {
        _flash.reset();
        _machine.powerOn(); // a CPU reset; RAM and the LCD controllers keep their contents
    }
    else {
        _machine.powerOff();
    }
}

bool EmulatorSession::setKey(int usage, bool down) {
    if (usage == keymap::usagePower) {
        if (down) pressPowerKey();
        return true;
    }
    const auto position = keymap::positionForUsage(usage);
    if (!position) return false;
    _machine.setKey(position->row, position->column, down);
    return true;
}

} // namespace matneo

namespace matneo {

void EmulatorSession::setUsbCable(bool plugged) {
    // Cable detection (OS $4257BC): the OS pulls PB1 low, releases it and reads
    // it back; high means something is plugged in. PF7 high would mean another
    // accessory (type 6) and PM1 high a type 4 device, so both are low for a PC.
    // PF7 and PM1 are high when nothing is plugged in (the reset levels).
    // Unplugged, PB1 reads low: the cable provides its pull-up (with PB1 high
    // and PF7 high the OS would see "type 6" and also ignore it, but the USB
    // keyboard loop only notices a removed cable when PB1 goes low).
    // PF6 is high while the cable supplies power (the OS's charger logic at
    // $4258A8 runs and the Two-Button On check is skipped) and low on
    // batteries, the Machine's default (docs/hardware.md, Power).
    _machine.setPortInput(dragonball::portB, plugged ? 0xff : 0xfd);
    _machine.setPortInput(dragonball::portF, plugged ? 0x7f : 0xbf);
    _machine.setPortInput(dragonball::portM, plugged ? 0xfd : 0xff);
    _usbChip.setVbus(plugged);
    _usb->update();
}

void EmulatorSession::setPrinter(bool plugged, const std::string &deviceId) {
    if (plugged && !_printer) _printer = deviceId.empty() ? std::make_unique<UsbPrinter>() : std::make_unique<UsbPrinter>(deviceId);
    _usbChip.attachHostDevice(plugged ? _printer.get() : nullptr);
    if (!plugged) _printer.reset();
    _usb->update();
}

void EmulatorSession::updateUsbInterrupt() {
    _usb->update();
}

} // namespace matneo
