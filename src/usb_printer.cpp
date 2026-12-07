#include "usb_printer.h"

#include <algorithm>
#include <cstdio>

namespace matneo {

namespace {

constexpr uint16_t vendorId = 0x03f0;  // Hewlett-Packard
constexpr uint16_t productId = 0x2c17; // an arbitrary LaserJet-like product
constexpr uint8_t maxPacket0 = 64;
constexpr uint8_t bulkPacket = 64;

const std::vector<uint8_t> deviceDescriptor = {
    18, 1, 0x00, 0x02, 0, 0, 0, maxPacket0,
    static_cast<uint8_t>(vendorId), static_cast<uint8_t>(vendorId >> 8),
    static_cast<uint8_t>(productId), static_cast<uint8_t>(productId >> 8),
    0x00, 0x01, 1, 2, 3, 1,
};

const std::vector<uint8_t> configurationDescriptor = {
    9, 2, 32, 0, 1, 1, 0, 0xc0, 1,          // one interface, self powered
    9, 4, 0, 0, 2, 7, 1, 2, 0,              // printer, bidirectional
    7, 5, 0x01, 2, bulkPacket, 0, 0,        // bulk OUT 1
    7, 5, 0x82, 2, bulkPacket, 0, 0,        // bulk IN 2
};

std::vector<uint8_t> stringDescriptor(const std::string &text) {
    std::vector<uint8_t> out{static_cast<uint8_t>(2 + 2 * text.size()), 3};
    for (char c : text) {
        out.push_back(static_cast<uint8_t>(c));
        out.push_back(0);
    }
    return out;
}

} // namespace

UsbPrinter::UsbPrinter(std::string deviceId) : _deviceId(std::move(deviceId)) {}

void UsbPrinter::log(const std::string &text) {
    if (onRequest) onRequest(text);
}

void UsbPrinter::busReset() {
    _address = 0;
    _addressPending = false;
    _configuration = 0;
    _controlIn.clear();
    _controlPosition = 0;
}

IUsbFunction::Result UsbPrinter::setup(const std::array<uint8_t, 8> &packet) {
    const uint8_t type = packet[0];
    const uint8_t request = packet[1];
    const uint16_t value = static_cast<uint16_t>(packet[2] | packet[3] << 8);
    const uint16_t length = static_cast<uint16_t>(packet[6] | packet[7] << 8);
    _controlIn.clear();
    _controlPosition = 0;
    char text[96];
    std::snprintf(text, sizeof text, "setup %02X %02X %04X len %u", type, request, value, length);
    log(text);
    if (type == 0x80 && request == 6) { // GET_DESCRIPTOR
        const int kind = value >> 8;
        if (kind == 1) _controlIn = deviceDescriptor;
        else if (kind == 2) _controlIn = configurationDescriptor;
        else if (kind == 3) {
            const int index = value & 0xff;
            if (index == 0) _controlIn = {4, 3, 0x09, 0x04};
            else if (index == 1) _controlIn = stringDescriptor("Hewlett-Packard");
            else if (index == 2) _controlIn = stringDescriptor("matneo virtual printer");
            else _controlIn = stringDescriptor("MATNEO0001");
        } else {
            return Result::Stall;
        }
    } else if (type == 0x00 && request == 5) { // SET_ADDRESS, after the status stage
        _pendingAddress = static_cast<uint8_t>(value & 0x7f);
        _addressPending = true;
    } else if (type == 0x00 && request == 9) { // SET_CONFIGURATION
        _configuration = static_cast<uint8_t>(value);
    } else if (type == 0x80 && request == 8) { // GET_CONFIGURATION
        _controlIn = {_configuration};
    } else if (type == 0x80 && request == 0) { // GET_STATUS
        _controlIn = {1, 0};
    } else if (type == 0x01 && request == 11) { // SET_INTERFACE
    } else if (type == 0xa1 && request == 0) { // printer GET_DEVICE_ID: length (big endian) + ID
        const size_t size = _deviceId.size() + 2;
        _controlIn = {static_cast<uint8_t>(size >> 8), static_cast<uint8_t>(size)};
        _controlIn.insert(_controlIn.end(), _deviceId.begin(), _deviceId.end());
    } else if (type == 0xa1 && request == 1) { // GET_PORT_STATUS: selected, no error, paper
        _controlIn = {0x18};
    } else if (type == 0x21 && request == 2) { // SOFT_RESET
    } else if ((type & 0x60) == 0 && (request == 1 || request == 3)) { // CLEAR/SET_FEATURE
    } else {
        return Result::Stall;
    }
    if (_controlIn.size() > length) _controlIn.resize(length);
    return Result::Ack;
}

IUsbFunction::Result UsbPrinter::in(int endpoint, size_t maxLength, std::vector<uint8_t> &data) {
    data.clear();
    if (endpoint != 0) return Result::Nak; // the status channel has nothing to say
    // EP0: the data stage, or the zero-length status stage of a control write.
    const size_t count = std::min(maxLength, _controlIn.size() - _controlPosition);
    data.assign(_controlIn.begin() + static_cast<long>(_controlPosition),
                _controlIn.begin() + static_cast<long>(_controlPosition + count));
    _controlPosition += count;
    if (_addressPending && _controlIn.empty()) {
        _address = _pendingAddress;
        _addressPending = false;
    }
    return Result::Ack;
}

IUsbFunction::Result UsbPrinter::out(int endpoint, const std::vector<uint8_t> &data) {
    if (endpoint == 0) return Result::Ack; // status stage of a control read
    if (endpoint != 1) return Result::Stall;
    _received.insert(_received.end(), data.begin(), data.end());
    if (onData && !data.empty()) onData(data);
    return Result::Ack;
}

std::string printableText(const std::vector<uint8_t> &data) {
    std::string out;
    for (size_t i = 0; i < data.size(); ++i) {
        const uint8_t c = data[i];
        if (c == 0x1b) {
            // ESC%-12345X (UEL), ESC E, ESC&l1O, ESC(s10H ...: a PCL sequence ends at
            // an upper-case letter or '@'; ESC/P commands are short and skipped likewise.
            ++i;
            while (i < data.size() && !(data[i] >= '@' && data[i] <= 'Z') && i < data.size()) ++i;
            continue;
        }
        if (c == '@' && data.size() - i >= 4 && data[i + 1] == 'P' && data[i + 2] == 'J' && data[i + 3] == 'L') {
            while (i < data.size() && data[i] != '\n') ++i;
            continue;
        }
        if (c == '\r') { // the Neo ends lines with CR alone (PCL &k3G: CR = CR LF)
            if (i + 1 >= data.size() || data[i + 1] != '\n') out += '\n';
            continue;
        }
        if (c == '\n' || c == '\f' || c == '\t' || (c >= 0x20 && c < 0x7f) || c >= 0xa0) out += static_cast<char>(c);
    }
    return out;
}

} // namespace matneo
