#pragma once

// The ISP1763A's internal Hi-Speed USB hub (datasheet 8.9.1): the EHCI root
// port 1 always has this hub on it, and the chip's two external ports are its
// downstream ports. It holds the transaction translator for full- and
// low-speed devices. Modelled as a USB 2.0 hub-class function with two ports
// and a status-change interrupt endpoint (docs/usb.md, "Printing").

#include "usb_printer.h"

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace matneo {

class UsbHub final : public IUsbFunction {
public:
    static constexpr int portCount = 2;

    // Plugs a device into port 1..2 (nullptr = unplug).
    void attach(int port, IUsbFunction *device);
    // The enabled downstream device answering to `address`, or nullptr.
    IUsbFunction *downstream(uint8_t address);
    std::function<void(const std::string &)> onRequest;

    void busReset() override;
    uint8_t address() const override { return _address; }
    Result setup(const std::array<uint8_t, 8> &packet) override;
    Result in(int endpoint, size_t maxLength, std::vector<uint8_t> &data) override;
    Result out(int endpoint, const std::vector<uint8_t> &data) override;

private:
    struct Port {
        IUsbFunction *device = nullptr;
        uint16_t status = 0; // wPortStatus: connection 0, enable 1, reset 4, power 8, high speed 10
        uint16_t change = 0; // wPortChange: connection 0, enable 1, reset 4
    };
    void log(const std::string &text);
    uint16_t portStatus(const Port &port) const;

    std::array<Port, portCount> _ports{};
    uint8_t _address = 0;
    uint8_t _pendingAddress = 0;
    bool _addressPending = false;
    uint8_t _configuration = 0;
    std::vector<uint8_t> _controlIn;
    size_t _controlPosition = 0;
};

} // namespace matneo
