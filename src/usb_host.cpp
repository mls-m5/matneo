#include "usb_host.h"

#include <algorithm>
#include <cstdio>

namespace matneo {

namespace {
constexpr double controlTimeout = 2.0; // seconds per stage
} // namespace

UsbHost::UsbHost(Isp1763 &chip, Advance advance) : _chip(chip), _advance(std::move(advance)) {}

void UsbHost::log(const std::string &text) {
    if (onLog) onLog(text);
}

void UsbHost::wait(double seconds) {
    // Start-of-frame every millisecond while the device is on the bus.
    _sinceFrame += seconds;
    while (_sinceFrame >= 0.001) {
        _sinceFrame -= 0.001;
        if (_chip.connected()) _chip.startOfFrame();
    }
    _advance(seconds);
}

bool UsbHost::waitForConnect(double timeout) {
    for (double t = 0; t < timeout; t += 0.001) {
        if (_chip.connected()) return true;
        wait(0.001);
    }
    return _chip.connected();
}

bool UsbHost::waitForFreshConnect(double timeout, double settle) {
    if (_chip.connected()) waitForDisconnect(settle);
    return waitForConnect(timeout);
}

bool UsbHost::waitForDisconnect(double timeout) {
    for (double t = 0; t < timeout; t += 0.001) {
        if (!_chip.connected()) return true;
        wait(0.001);
    }
    return !_chip.connected();
}

std::optional<std::vector<uint8_t>> UsbHost::control(uint8_t requestType, uint8_t request, uint16_t value,
                                                     uint16_t index, uint16_t length,
                                                     const std::vector<uint8_t> &data) {
    const bool deviceToHost = requestType & 0x80;
    const uint16_t wLength = deviceToHost ? length : static_cast<uint16_t>(data.size());
    const std::array<uint8_t, 8> setup = {requestType,
                                          request,
                                          static_cast<uint8_t>(value),
                                          static_cast<uint8_t>(value >> 8),
                                          static_cast<uint8_t>(index),
                                          static_cast<uint8_t>(index >> 8),
                                          static_cast<uint8_t>(wLength),
                                          static_cast<uint8_t>(wLength >> 8)};
    char text[96];
    std::snprintf(text, sizeof text, "SETUP %02X %02X value %04X index %04X length %u", requestType, request, value,
                  index, wLength);
    log(text);
    _chip.setup(setup);
    wait(retryInterval);

    std::vector<uint8_t> result;
    Isp1763::Handshake handshake{};
    if (deviceToHost && wLength) {
        double waited = 0;
        while (result.size() < wLength) {
            auto packet = _chip.in(0, handshake);
            if (handshake == Isp1763::Handshake::Stall) {
                log("  data stage: STALL");
                return std::nullopt;
            }
            if (!packet) {
                if ((waited += retryInterval) > controlTimeout) {
                    log("  data stage: timeout");
                    return std::nullopt;
                }
                wait(retryInterval);
                continue;
            }
            result.insert(result.end(), packet->begin(), packet->end());
            if (packet->size() < _maxPacket0) break; // short packet ends the data stage
            wait(retryInterval);
        }
        result.resize(std::min<size_t>(result.size(), wLength));
        // Status stage: a zero-length OUT.
        for (double waited = 0;; waited += retryInterval) {
            const auto status = _chip.out(0, {});
            if (status == Isp1763::Handshake::Ack) break;
            if (status == Isp1763::Handshake::Stall || waited > controlTimeout) {
                log("  status stage failed");
                return std::nullopt;
            }
            wait(retryInterval);
        }
    } else {
        for (size_t offset = 0; offset < data.size();) {
            const size_t count = std::min<size_t>(64, data.size() - offset);
            const std::vector<uint8_t> packet(data.begin() + static_cast<long>(offset),
                                              data.begin() + static_cast<long>(offset + count));
            double waited = 0;
            for (;;) {
                const auto status = _chip.out(0, packet);
                if (status == Isp1763::Handshake::Ack) break;
                if (status == Isp1763::Handshake::Stall || (waited += retryInterval) > controlTimeout) {
                    log("  data stage failed");
                    return std::nullopt;
                }
                wait(retryInterval);
            }
            offset += count;
            wait(retryInterval);
        }
        // Status stage: a zero-length IN.
        for (double waited = 0;; waited += retryInterval) {
            auto packet = _chip.in(0, handshake);
            if (handshake == Isp1763::Handshake::Stall) {
                log("  status stage: STALL");
                return std::nullopt;
            }
            if (packet) break;
            if (waited > controlTimeout) {
                log("  status stage: timeout");
                return std::nullopt;
            }
            wait(retryInterval);
        }
    }
    // Real hosts schedule control transfers per frame: leave the device a
    // millisecond to finish (the Neo reads the OUT data after the status stage).
    wait(0.001);
    return result;
}

std::optional<UsbDeviceInfo> UsbHost::enumerate() {
    _chip.busReset();
    wait(0.02);
    _maxPacket0 = 64;
    UsbDeviceInfo info;
    auto device = control(0x80, 6, 0x0100, 0, 18); // GET_DESCRIPTOR device
    if (!device || device->size() < 18) return std::nullopt;
    if ((*device)[7] == 0) {
        log("bMaxPacketSize0 is 0: not a valid device");
        return std::nullopt;
    }
    _maxPacket0 = (*device)[7];
    if (!control(0x00, 5, 1, 0, 0)) return std::nullopt; // SET_ADDRESS 1
    wait(0.005);
    device = control(0x80, 6, 0x0100, 0, 18);
    if (!device || device->size() < 18) return std::nullopt;
    info.deviceDescriptor = *device;
    info.deviceClass = (*device)[4];
    info.maxPacket0 = (*device)[7];
    info.vendor = static_cast<uint16_t>((*device)[8] | (*device)[9] << 8);
    info.product = static_cast<uint16_t>((*device)[10] | (*device)[11] << 8);
    auto config = control(0x80, 6, 0x0200, 0, 9);
    if (!config || config->size() < 9) return std::nullopt;
    const uint16_t total = static_cast<uint16_t>((*config)[2] | (*config)[3] << 8);
    config = control(0x80, 6, 0x0200, 0, total);
    if (!config || config->size() < 9) return std::nullopt; // bConfigurationValue is byte 5
    info.configuration = *config;
    for (size_t i = 0; i + 1 < config->size() && (*config)[i] > 0; i += (*config)[i]) {
        const uint8_t type = (*config)[i + 1];
        if (type == 4 && i + 5 < config->size()) info.interfaceClass = (*config)[i + 5];
        if (type == 5 && i + 6 < config->size()) {
            const auto maxPacket = static_cast<uint16_t>(((*config)[i + 4] | (*config)[i + 5] << 8) & 0x7ff);
            if (maxPacket == 0) {
                log("an endpoint with wMaxPacketSize 0: not a valid configuration");
                return std::nullopt;
            }
            info.endpoints.push_back({(*config)[i + 2], (*config)[i + 3], maxPacket});
        }
    }
    if (!control(0x00, 9, (*config)[5], 0, 0)) return std::nullopt; // SET_CONFIGURATION
    char text[80];
    std::snprintf(text, sizeof text, "enumerated %04X:%04X, %zu endpoints", info.vendor, info.product,
                  info.endpoints.size());
    log(text);
    return info;
}

namespace {
std::string hexBytes(const std::vector<uint8_t> &data) {
    std::string text;
    char byte[4];
    for (size_t i = 0; i < data.size() && i < 24; ++i) {
        std::snprintf(byte, sizeof byte, "%02X ", data[i]);
        text += byte;
    }
    if (data.size() > 24) text += "...";
    return text;
}
} // namespace

std::optional<std::vector<uint8_t>> UsbHost::inPacket(int endpoint, double timeout) {
    Isp1763::Handshake handshake{};
    for (double waited = 0;; waited += retryInterval) {
        auto packet = _chip.in(endpoint, handshake);
        if (packet) {
            if (onLog) log("IN  ep" + std::to_string(endpoint) + " [" + std::to_string(packet->size()) + "] " + hexBytes(*packet));
            return packet;
        }
        if (handshake == Isp1763::Handshake::Stall || waited > timeout) return std::nullopt;
        wait(retryInterval);
    }
}

std::optional<std::vector<uint8_t>> UsbHost::tryIn(int endpoint) {
    Isp1763::Handshake handshake{};
    return _chip.in(endpoint, handshake);
}

std::vector<uint8_t> UsbHost::bulkIn(int endpoint, size_t length, uint16_t maxPacket, double timeout) {
    std::vector<uint8_t> result;
    while (result.size() < length) {
        auto packet = inPacket(endpoint, timeout);
        if (!packet) break;
        result.insert(result.end(), packet->begin(), packet->end());
        if (packet->size() < maxPacket) break;
    }
    return result;
}

bool UsbHost::bulkOut(int endpoint, const std::vector<uint8_t> &data, uint16_t maxPacket, double timeout) {
    if (maxPacket == 0) return false; // would never get anywhere
    for (size_t offset = 0; offset < data.size();) {
        const size_t count = std::min<size_t>(maxPacket, data.size() - offset);
        const std::vector<uint8_t> packet(data.begin() + static_cast<long>(offset),
                                          data.begin() + static_cast<long>(offset + count));
        for (double waited = 0;; waited += retryInterval) {
            const auto status = _chip.out(endpoint, packet);
            if (status == Isp1763::Handshake::Ack) {
                if (onLog) log("OUT ep" + std::to_string(endpoint) + " [" + std::to_string(packet.size()) + "] " + hexBytes(packet));
                break;
            }
            if (status == Isp1763::Handshake::Stall || waited > timeout) {
                log("OUT ep" + std::to_string(endpoint) + " failed");
                return false;
            }
            wait(retryInterval);
        }
        offset += count;
    }
    wait(retryInterval);
    return true;
}

} // namespace matneo
