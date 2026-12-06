#include "usb_transfer.h"

#include "usb_neo_transport.h"

#include <algorithm>
#include <cstdio>

namespace matneo {

namespace usb {

std::optional<UsbDeviceInfo> openDirectMode(UsbHost &host, double connectTimeout) {
    if (!host.waitForFreshConnect(connectTimeout)) return std::nullopt;
    const auto keyboard = host.enumerate();
    if (!keyboard) return std::nullopt;
    if (keyboard->product == neoDirectProduct) return keyboard; // already there
    return switchToDirectMode(host);
}

std::vector<TextFile> readTextFiles(NeoProtocol &neo, uint16_t applet) {
    std::vector<TextFile> result;
    std::vector<neo::FileAttributes> files;
    // One dialogue per request: after a file write the Neo no longer answers a
    // second request in the same dialogue.
    for (int index = 1; index < 256; ++index) {
        neo.reset();
        neo.switchApplet(neo::appletSystem);
        std::optional<neo::FileAttributes> attributes;
        try {
            attributes = neo.fileAttributes(applet, index);
        } catch (const NeoProtocolError &) {
            break; // the applet is not installed (error 0x8A) or no answer
        }
        if (!attributes) break;
        files.push_back(*attributes);
    }
    for (const auto &file : files) {
        neo.reset();
        neo.switchApplet(neo::appletSystem);
        const auto bytes = neo.readFile(applet, file);
        result.push_back({applet, file.index, file.name, neo::neoTextToUtf8(bytes)});
    }
    return result;
}

void writeTextFile(NeoProtocol &neo, uint16_t applet, int index, const std::string &text) {
    neo.reset();
    neo.switchApplet(neo::appletSystem);
    neo.writeFile(applet, index, neo::utf8ToNeoText(text));
}

std::string exportFileName(const TextFile &file) {
    std::string name;
    for (char c : file.name) {
        const bool safe = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == ' ' ||
                          c == '-' || c == '_' || c == '.';
        name += safe ? c : '_';
    }
    const char *applet = file.applet == neo::appletAlphaWord ? "alphaword"
                         : file.applet == appletMatneoEdit    ? "matneo-edit"
                                                              : "applet";
    char prefix[48];
    std::snprintf(prefix, sizeof prefix, "%s-%d-", applet, file.index);
    return prefix + name + ".txt";
}

void HidTextCapture::feed(const std::vector<uint8_t> &report) {
    if (report.size() < 8) return;
    const bool shift = report[0] & 0x22;
    std::array<uint8_t, 6> keys{};
    std::copy(report.begin() + 2, report.begin() + 8, keys.begin());
    for (uint8_t usage : keys) {
        if (!usage || std::find(_held.begin(), _held.end(), usage) != _held.end()) continue;
        _text += hidUsageToText(usage, shift);
    }
    _held = keys;
}

std::string HidTextCapture::take() {
    std::string text;
    text.swap(_text);
    return text;
}

} // namespace usb

} // namespace matneo
