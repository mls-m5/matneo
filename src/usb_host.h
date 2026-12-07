#pragma once

// A model of the PC side of the USB cable, at transaction level: it sends
// SETUP, IN and OUT tokens to an emulated ISP1763A and retries NAKed
// transactions while the emulated Neo runs (the `advance` callback runs the
// machine for a little emulated time). Used by tests and tools to enumerate
// the Neo, switch it to direct mode and talk the NEO Manager protocol.
// No real USB is involved. See docs/usb.md.

#include "isp1763.h"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace matneo {

struct UsbDeviceInfo {
    uint16_t vendor = 0;
    uint16_t product = 0;
    uint8_t deviceClass = 0;
    uint8_t maxPacket0 = 0;
    std::vector<uint8_t> deviceDescriptor;
    std::vector<uint8_t> configuration; // the whole configuration descriptor set
    // Endpoints from the configuration: address (bit 7 = IN), attributes, max packet.
    struct Endpoint {
        uint8_t address = 0;
        uint8_t attributes = 0;
        uint16_t maxPacket = 0;
    };
    std::vector<Endpoint> endpoints;
    uint8_t interfaceClass = 0;
};

class UsbHost {
public:
    // Runs the emulated machine for `seconds` (and delivers the chip's interrupt).
    using Advance = std::function<void(double seconds)>;

    std::function<void(const std::string &)> onLog;

    UsbHost(Isp1763 &chip, Advance advance);

    // Waits up to `timeout` emulated seconds for the device to connect (D+ pull-up).
    bool waitForConnect(double timeout);
    bool waitForDisconnect(double timeout);
    // After plugging in: waits for the device's own connect. If the D+ pull-up
    // is still on from an earlier session, first waits (up to `settle` seconds)
    // for the firmware to re-initialize the controller, which drops it.
    bool waitForFreshConnect(double timeout, double settle = 3);
    // Bus reset, then the standard enumeration: device descriptor, SET_ADDRESS,
    // configuration descriptor, SET_CONFIGURATION 1.
    std::optional<UsbDeviceInfo> enumerate();

    // A control transfer. For IN requests (bit 7 of requestType) up to `length`
    // bytes are returned; for OUT requests `data` is sent. nullopt on STALL or timeout.
    std::optional<std::vector<uint8_t>> control(uint8_t requestType, uint8_t request, uint16_t value, uint16_t index,
                                                uint16_t length, const std::vector<uint8_t> &data = {});

    // One IN transaction on an interrupt or bulk endpoint, retried while NAKed
    // up to `timeout` seconds: one packet, or nullopt.
    std::optional<std::vector<uint8_t>> inPacket(int endpoint, double timeout);
    // A single IN token without waiting (for polling from a frame loop):
    // the packet, or nullopt on NAK or STALL.
    std::optional<std::vector<uint8_t>> tryIn(int endpoint);
    // Bulk IN: packets until a short one or `length` bytes or the timeout.
    std::vector<uint8_t> bulkIn(int endpoint, size_t length, uint16_t maxPacket, double timeout);
    // Bulk OUT in packets of `maxPacket`; false on timeout or STALL.
    bool bulkOut(int endpoint, const std::vector<uint8_t> &data, uint16_t maxPacket, double timeout);

    // Lets the emulated Neo run for `seconds` with the bus idle (start-of-frame
    // packets only), as a host does between transfers.
    void idle(double seconds) { wait(seconds); }

    // Emulated time spent waiting between retries (a USB frame is 1 ms).
    static constexpr double retryInterval = 0.0002;

private:
    void log(const std::string &text);
    void wait(double seconds);

    Isp1763 &_chip;
    Advance _advance;
    double _sinceFrame = 0;
    // EP0's packet size: a shorter packet ends a control IN data stage. 64
    // (the ISP1763A's) until the device descriptor says otherwise.
    uint16_t _maxPacket0 = 64;
};

} // namespace matneo
