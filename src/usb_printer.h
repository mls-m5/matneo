#pragma once

// A USB device as seen from a host controller, and a virtual USB printer for
// the Neo's Print key (docs/usb.md, "Printing"). The ISP1763A host controller
// model (isp1763.h) runs its transfer descriptors against an IUsbFunction on
// its root port.

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace matneo {

class IUsbFunction {
public:
    enum class Result { Ack, Nak, Stall };
    virtual ~IUsbFunction() = default;
    virtual void busReset() = 0;
    virtual uint8_t address() const = 0;
    // SETUP to endpoint 0.
    virtual Result setup(const std::array<uint8_t, 8> &packet) = 0;
    // IN: up to `maxLength` bytes into `data`.
    virtual Result in(int endpoint, size_t maxLength, std::vector<uint8_t> &data) = 0;
    virtual Result out(int endpoint, const std::vector<uint8_t> &data) = 0;
};

// A full-speed printer-class device (class 7, subclass 1, bidirectional):
// bulk OUT 0x01 receives the print data, bulk IN 0x82 never has data. It
// answers the standard requests and the printer class's GET_DEVICE_ID with an
// IEEE 1284 ID (default: an HP LaserJet with PCL and PJL) and GET_PORT_STATUS
// (selected, no error).
class UsbPrinter final : public IUsbFunction {
public:
    explicit UsbPrinter(std::string deviceId = "MFG:Hewlett-Packard;MDL:HP LaserJet 1022;CMD:PJL,PCL;CLS:PRINTER;");

    // Every block of print data as it arrives.
    std::function<void(const std::vector<uint8_t> &)> onData;
    const std::vector<uint8_t> &received() const { return _received; }
    bool configured() const { return _configuration != 0; }
    // The requests seen, one line each ("GET_DESCRIPTOR device 18", ...), for logs.
    std::function<void(const std::string &)> onRequest;

    void busReset() override;
    uint8_t address() const override { return _address; }
    Result setup(const std::array<uint8_t, 8> &packet) override;
    Result in(int endpoint, size_t maxLength, std::vector<uint8_t> &data) override;
    Result out(int endpoint, const std::vector<uint8_t> &data) override;

private:
    void log(const std::string &text);

    std::string _deviceId;
    uint8_t _address = 0;
    uint8_t _pendingAddress = 0;
    bool _addressPending = false;
    uint8_t _configuration = 0;
    std::vector<uint8_t> _controlIn; // data stage of the current control read
    size_t _controlPosition = 0;
    std::vector<uint8_t> _received;
};

// Print data to text: drops PJL lines ("@PJL ..."), the Universal Exit
// Language and PCL/ESC sequences, keeps printable characters, CR/LF/FF.
std::string printableText(const std::vector<uint8_t> &data);

} // namespace matneo
