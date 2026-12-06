#pragma once

// Talks to a real Neo over Linux usbfs (/dev/bus/usb), without libusb.
// Switches a Neo in keyboard mode (081E:BD04) to direct mode (081E:BD01) with
// the five HID SET_REPORT requests NEO Manager uses, then uses the bulk
// endpoints. Linux only; not part of matneo_core. See docs/usb-transfer.md.

#include "neo_protocol.h"

#include <string>

namespace matneo {

class UsbfsTransport final : public INeoTransport {
public:
    // Finds the Neo, switching it to direct mode if needed. Throws
    // NeoProtocolError with a helpful text (no device, no permission...).
    UsbfsTransport();
    ~UsbfsTransport() override;
    UsbfsTransport(const UsbfsTransport &) = delete;
    UsbfsTransport &operator=(const UsbfsTransport &) = delete;

    void send(std::span<const uint8_t> data) override;
    std::vector<uint8_t> receive(size_t length, int timeoutMs) override;

    // True if the Neo was in keyboard mode when we found it (so it should be
    // restarted into keyboard mode at the end).
    bool wasKeyboardMode() const { return _wasKeyboardMode; }

private:
    void openDirectMode();
    void switchToDirectMode(const std::string &path);

    int _fd = -1;
    unsigned _endpointIn = 0;
    unsigned _endpointOut = 0;
    bool _wasKeyboardMode = false;
};

} // namespace matneo
