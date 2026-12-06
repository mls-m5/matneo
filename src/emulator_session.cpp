#include "emulator_session.h"

#include "keymap.h"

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

// USB controller placeholder: reads as zero (no chip ID, nothing connected).
class EmulatorSession::UsbPort final : public IDevice {
public:
    std::function<void(const std::string &)> log;
    uint8_t read8(uint32_t offset) override {
        note("read8", offset, 0);
        return 0;
    }
    uint16_t read16(uint32_t offset) override {
        note("read16", offset, 0);
        return 0;
    }
    void write8(uint32_t offset, uint8_t value) override { note("write8", offset, value); }
    void write16(uint32_t offset, uint16_t value) override { note("write16", offset, value); }

private:
    void note(const char *what, uint32_t offset, uint32_t value) {
        if (!log || _logged >= 100) return;
        ++_logged;
        char text[64];
        std::snprintf(text, sizeof text, "USB %s $%02X = $%04X", what, offset, value);
        log(text);
    }
    int _logged = 0;
};

EmulatorSession::EmulatorSession()
    : _flashPort(std::make_unique<FlashPort>(_flash)),
      _lcdLeft(std::make_unique<LcdPort>(_lcd, Lcd::Left)),
      _lcdRight(std::make_unique<LcdPort>(_lcd, Lcd::Right)),
      _usb(std::make_unique<UsbPort>()) {
    _machine.attach(machine::Device::Flash, _flashPort.get());
    _machine.attach(machine::Device::LcdLeft, _lcdLeft.get());
    _machine.attach(machine::Device::LcdRight, _lcdRight.get());
    _machine.attach(machine::Device::Usb, _usb.get());
    _machine.onLog = [this](const std::string &line) {
        if (onLog) onLog(line);
    };
    _usb->log = [this](const std::string &line) {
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
    _flash.reset();
    _lcd.reset();
    _machine.reset();
}

void EmulatorSession::run(double seconds) {
    _machine.run(static_cast<int64_t>(seconds * _machine.dragonBall().systemClock()));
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
