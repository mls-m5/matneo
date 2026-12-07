#include "usb_hub.h"

#include <algorithm>
#include <cstdio>
#include <string>

namespace matneo {

namespace {

// USB 2.0 hub: device class 9, single TT (protocol 1), high speed.
const std::vector<uint8_t> deviceDescriptor = {
    18, 1, 0x00, 0x02, 9, 0, 1, 64, 0xcc, 0x04, 0x63, 0x17, 0x00, 0x01, 0, 0, 0, 1,
};
const std::vector<uint8_t> configurationDescriptor = {
    9, 2, 25, 0, 1, 1, 0, 0xe0, 0,     // self powered
    9, 4, 0, 0, 1, 9, 0, 0, 0,         // hub interface
    7, 5, 0x81, 3, 1, 0, 12,           // status change endpoint, interrupt IN, 1 byte
};

enum : uint16_t {
    portConnection = 0x0001,
    portEnable = 0x0002,
    portReset = 0x0010,
    portPower = 0x0100,
    portLowSpeed = 0x0200,
    portHighSpeed = 0x0400,
};

} // namespace

void UsbHub::log(const std::string &text) {
    if (onRequest) onRequest(text);
}

void UsbHub::attach(int port, IUsbFunction *device) {
    if (port < 1 || port > portCount) return;
    Port &p = _ports[static_cast<size_t>(port - 1)];
    if (p.device == device) return;
    p.device = device;
    p.status = static_cast<uint16_t>(p.status & portPower);
    p.change |= 0x0001; // C_PORT_CONNECTION
}

IUsbFunction *UsbHub::downstream(uint8_t address) {
    for (auto &port : _ports) {
        if (port.device && (port.status & portEnable) && port.device->address() == address) return port.device;
    }
    return nullptr;
}

uint16_t UsbHub::portStatus(const Port &port) const {
    uint16_t status = port.status;
    if (port.device && (status & portPower)) status |= portConnection; // full speed: no speed bits
    return status;
}

void UsbHub::busReset() {
    _address = 0;
    _addressPending = false;
    _configuration = 0;
    _controlIn.clear();
    _controlPosition = 0;
    for (auto &port : _ports) {
        port.status = 0;
        port.change = port.device ? 0x0001 : 0;
    }
}

IUsbFunction::Result UsbHub::setup(const std::array<uint8_t, 8> &packet) {
    const uint8_t type = packet[0];
    const uint8_t request = packet[1];
    const uint16_t value = static_cast<uint16_t>(packet[2] | packet[3] << 8);
    const uint16_t index = static_cast<uint16_t>(packet[4] | packet[5] << 8);
    const uint16_t length = static_cast<uint16_t>(packet[6] | packet[7] << 8);
    _controlIn.clear();
    _controlPosition = 0;
    char text[96];
    std::snprintf(text, sizeof text, "hub setup %02X %02X %04X %04X len %u", type, request, value, index, length);
    log(text);
    Port *port = index >= 1 && index <= portCount ? &_ports[static_cast<size_t>(index - 1)] : nullptr;
    if (type == 0x80 && request == 6) {
        const int kind = value >> 8;
        if (kind == 1) _controlIn = deviceDescriptor;
        else if (kind == 2) _controlIn = configurationDescriptor;
        else if (kind == 3) {
            // The OS reads the strings even when the indices are 0.
            if ((value & 0xff) == 0) _controlIn = {4, 3, 0x09, 0x04};
            else {
                const std::string text = "ISP1763A internal hub";
                _controlIn = {static_cast<uint8_t>(2 + 2 * text.size()), 3};
                for (char c : text) {
                    _controlIn.push_back(static_cast<uint8_t>(c));
                    _controlIn.push_back(0);
                }
            }
        }
        else return Result::Stall;
    } else if (type == 0xa0 && request == 6 && (value >> 8) == 0x29) { // hub descriptor
        _controlIn = {9, 0x29, portCount, 0x09, 0x00, 50, 0, 0x00, 0xff};
    } else if (type == 0x00 && request == 5) {
        _pendingAddress = static_cast<uint8_t>(value & 0x7f);
        _addressPending = true;
    } else if (type == 0x00 && request == 9) {
        _configuration = static_cast<uint8_t>(value);
    } else if (type == 0x80 && request == 8) {
        _controlIn = {_configuration};
    } else if ((type == 0x80 || type == 0xa0) && request == 0) { // device / hub status
        _controlIn = {type == 0x80 ? uint8_t{1} : uint8_t{0}, 0, 0, 0};
        _controlIn.resize(type == 0x80 ? 2 : 4);
    } else if (type == 0xa3 && request == 0 && port) { // port status
        const uint16_t status = portStatus(*port);
        _controlIn = {static_cast<uint8_t>(status), static_cast<uint8_t>(status >> 8),
                      static_cast<uint8_t>(port->change), static_cast<uint8_t>(port->change >> 8)};
    } else if (type == 0x23 && request == 3 && port) { // SET_FEATURE port
        if (value == 8) port->status |= portPower;
        else if (value == 4) { // PORT_RESET: done at once, the device gets a bus reset
            if (port->device && (port->status & portPower)) {
                port->device->busReset();
                port->status |= portEnable;
                port->change |= 0x0010; // C_PORT_RESET
            }
        } else if (value == 2) {
            port->status |= 0x0004; // suspend
        }
    } else if (type == 0x23 && request == 1 && port) { // CLEAR_FEATURE port
        if (value == 1) port->status = static_cast<uint16_t>(port->status & ~portEnable);
        else if (value == 2) port->status = static_cast<uint16_t>(port->status & ~0x0004);
        else if (value == 8) port->status = 0;
        else if (value >= 16 && value <= 20) port->change = static_cast<uint16_t>(port->change & ~(1u << (value - 16)));
    } else if ((type == 0x20 || type == 0x00 || type == 0x01) && (request == 1 || request == 3)) {
        // hub/device features (C_HUB_LOCAL_POWER, remote wakeup): nothing to do
    } else if (type == 0x23 || type == 0xa3) {
        // TT requests (CLEAR_TT_BUFFER, RESET_TT...): accepted
    } else {
        return Result::Stall;
    }
    if (_controlIn.size() > length) _controlIn.resize(length);
    return Result::Ack;
}

IUsbFunction::Result UsbHub::in(int endpoint, size_t maxLength, std::vector<uint8_t> &data) {
    data.clear();
    if (endpoint == 1) {
        // Status change bitmap: bit n = port n.
        uint8_t bits = 0;
        for (int i = 0; i < portCount; ++i) {
            if (_ports[static_cast<size_t>(i)].change) bits = static_cast<uint8_t>(bits | 1u << (i + 1));
        }
        if (!bits) return Result::Nak;
        data.push_back(bits);
        return Result::Ack;
    }
    if (endpoint != 0) return Result::Stall;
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

IUsbFunction::Result UsbHub::out(int endpoint, const std::vector<uint8_t> &) {
    return endpoint == 0 ? Result::Ack : Result::Stall;
}

} // namespace matneo
