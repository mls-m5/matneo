#pragma once

// A complete emulated Neo for the frontends: machine, flash, LCD, keyboard,
// IR output and saving of the flash and RAM between runs. Frontend
// independent (no SDL, no threads), so the same code runs natively and in the
// web build.

#include "flash.h"
#include "isp1763.h"
#include "lcd.h"
#include "machine.h"
#include "usb_printer.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace matneo {

class EmulatorSession {
public:
    // Bytes sent on the IR port (UART 2), for logs and the IR window.
    std::function<void(uint8_t)> onInfrared;
    std::function<void(const std::string &)> onLog;

    EmulatorSession();
    ~EmulatorSession();
    EmulatorSession(const EmulatorSession &) = delete;
    EmulatorSession &operator=(const EmulatorSession &) = delete;

    // Flash contents: a 4 MiB image, as built by FlashImage.
    void loadFlash(const std::vector<uint8_t> &image);
    // Battery-backed state: RAM (512 KiB) and the flash, saved together.
    bool loadState(const std::filesystem::path &path);
    bool saveState(const std::filesystem::path &path) const;

    void reset();
    // Emulate `seconds` of time (one frame of the frontend).
    void run(double seconds);

    // Key by USB HID usage (= SDL scancode); false if the Neo has no such key.
    // keymap::usagePower (F13) is the on/off key.
    bool setKey(int usage, bool down);

    // The on/off key: switches the Neo on (a reset; RAM and flash are kept) or
    // off. With the Two-Button On option, hold Enter while pressing it.
    void pressPowerKey();
    bool poweredOff() const { return _machine.poweredOff(); }

    const Lcd &lcd() const { return _lcd; }
    // The USB controller; a UsbHost talks to it (docs/usb.md).
    Isp1763 &usbChip() { return _usbChip; }
    // Plug the USB cable into a PC (VBUS and the OS's cable-detection pins).
    void setUsbCable(bool plugged);
    // A virtual USB printer on the Neo's USB-A port (the host side of the
    // ISP1763A, used by the Print key); nullptr when none is plugged in.
    UsbPrinter *printer() { return _printer.get(); }
    // `deviceId`: the IEEE 1284 ID it reports (empty = an HP LaserJet with PCL).
    void setPrinter(bool plugged, const std::string &deviceId = {});
    // Call after changing the chip from the host side, so its INT reaches the CPU.
    void updateUsbInterrupt();
    Machine &machine() { return _machine; }
    Flash &flash() { return _flash; }
    bool flashChanged() const { return _flash.dirty(); }

private:
    class FlashPort;
    class LcdPort;
    class UsbPort;

    Machine _machine;
    Flash _flash;
    Lcd _lcd;
    Isp1763 _usbChip;
    std::unique_ptr<FlashPort> _flashPort;
    std::unique_ptr<LcdPort> _lcdLeft;
    std::unique_ptr<LcdPort> _lcdRight;
    std::unique_ptr<UsbPort> _usb;
    std::unique_ptr<UsbPrinter> _printer;
};

} // namespace matneo
