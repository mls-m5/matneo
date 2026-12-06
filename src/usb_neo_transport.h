#pragma once

// NeoProtocol over the emulated USB cable: an INeoTransport on top of UsbHost,
// plus the switch from keyboard mode (081E:BD04) to direct mode (081E:BD01)
// that NEO Manager does. See docs/usb.md.

#include "neo_protocol.h"
#include "usb_host.h"

#include <optional>
#include <string>

namespace matneo {

namespace usb {
constexpr uint16_t neoVendor = 0x081e;
constexpr uint16_t neoKeyboardProduct = 0xbd04;
constexpr uint16_t neoDirectProduct = 0xbd01;
// Emulated seconds between enumeration and the switch to direct mode (see
// switchToDirectMode).
constexpr double keyboardSettleSeconds = 4.0;

// Five HID SET_REPORT requests (output report, one byte each: E0..E4) make
// the Neo leave keyboard mode; it disconnects and comes back in direct mode,
// which is enumerated again. nullopt when that does not happen.
std::optional<UsbDeviceInfo> switchToDirectMode(UsbHost &host);

// Text for a USB HID keyboard usage (US layout): letters, digits, space,
// Enter (new line), Tab and the common punctuation; empty for other keys.
std::string hidUsageToText(uint8_t usage, bool shift);
} // namespace usb

class UsbNeoTransport final : public INeoTransport {
public:
    // `device` is the direct-mode enumeration: its bulk OUT and IN endpoints are used.
    UsbNeoTransport(UsbHost &host, const UsbDeviceInfo &device);

    void send(std::span<const uint8_t> data) override;
    std::vector<uint8_t> receive(size_t length, int timeoutMs) override;

    bool valid() const { return _out >= 0 && _in >= 0; }

private:
    UsbHost &_host;
    int _out = -1;
    int _in = -1;
    uint16_t _outPacket = 8;
    uint16_t _inPacket = 8;
};

} // namespace matneo
