#include "usb_neo_transport.h"

#include <vector>

namespace matneo {

namespace usb {

std::optional<UsbDeviceInfo> switchToDirectMode(UsbHost &host) {
    // After enumeration the OS stays about 3 seconds in a start-up phase of its
    // USB keyboard loop ($41D34E) and then begins the keyboard session. A direct
    // session opened inside that window is cut off when it ends (the OS sends
    // the keyboard "plug" message and drops direct mode), so wait it out, as a
    // user starting NEO Manager after plugging in always does.
    host.idle(keyboardSettleSeconds);
    // SET_REPORT: class request to the interface, report type 2 (output), ID 0.
    for (uint8_t value = 0xe0; value <= 0xe4; ++value) {
        if (!host.control(0x21, 0x09, 0x0200, 1, 0, {value})) return std::nullopt;
    }
    // The Neo drops off the bus and comes back with the direct-mode identity
    // (about 2.6 s on a real device).
    if (!host.waitForDisconnect(6)) return std::nullopt;
    if (!host.waitForConnect(6)) return std::nullopt;
    auto info = host.enumerate();
    if (!info || info->vendor != neoVendor || info->product != neoDirectProduct) return std::nullopt;
    return info;
}

std::string hidUsageToText(uint8_t usage, bool shift) {
    if (usage >= 0x04 && usage <= 0x1d) {
        return std::string(1, static_cast<char>((shift ? 'A' : 'a') + (usage - 0x04)));
    }
    static const char digits[] = "1234567890";
    static const char shiftedDigits[] = "!@#$%^&*()";
    if (usage >= 0x1e && usage <= 0x27) return std::string(1, (shift ? shiftedDigits : digits)[usage - 0x1e]);
    switch (usage) {
    case 0x28: return "\n";
    case 0x2b: return "\t";
    case 0x2c: return " ";
    case 0x2d: return shift ? "_" : "-";
    case 0x2e: return shift ? "+" : "=";
    case 0x2f: return shift ? "{" : "[";
    case 0x30: return shift ? "}" : "]";
    case 0x31: return shift ? "|" : "\\";
    case 0x33: return shift ? ":" : ";";
    case 0x34: return shift ? "\"" : "'";
    case 0x35: return shift ? "~" : "`";
    case 0x36: return shift ? "<" : ",";
    case 0x37: return shift ? ">" : ".";
    case 0x38: return shift ? "?" : "/";
    default: return {};
    }
}

} // namespace usb

UsbNeoTransport::UsbNeoTransport(UsbHost &host, const UsbDeviceInfo &device) : _host(host) {
    for (const auto &ep : device.endpoints) {
        if ((ep.attributes & 3) != 2 || ep.maxPacket == 0) continue; // bulk only, and usable
        if (ep.address & 0x80) {
            _in = ep.address & 0x0f;
            _inPacket = ep.maxPacket;
        } else {
            _out = ep.address & 0x0f;
            _outPacket = ep.maxPacket;
        }
    }
}

void UsbNeoTransport::send(std::span<const uint8_t> data) {
    if (_out < 0) throw NeoProtocolError{"no bulk OUT endpoint"};
    // Command blocks are single 8-byte packets; larger data goes out as one bulk
    // transfer in max-size packets, as NEO Manager writes a 1 KiB block.
    const size_t packet = data.size() <= 8 ? 8 : _outPacket;
    for (size_t offset = 0; offset < data.size(); offset += packet) {
        const size_t count = std::min<size_t>(packet, data.size() - offset);
        const std::vector<uint8_t> chunk(data.begin() + static_cast<long>(offset),
                                         data.begin() + static_cast<long>(offset + count));
        if (!_host.bulkOut(_out, chunk, _outPacket, 2.0)) throw NeoProtocolError{"bulk OUT timed out"};
    }
}

std::vector<uint8_t> UsbNeoTransport::receive(size_t length, int timeoutMs) {
    if (_in < 0) throw NeoProtocolError{"no bulk IN endpoint"};
    return _host.bulkIn(_in, length, _inPacket, timeoutMs / 1000.0);
}

} // namespace matneo
