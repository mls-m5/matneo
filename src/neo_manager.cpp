#include "neo_manager.h"

namespace matneo::manager {

Applet appletFromHeader(const std::vector<uint8_t> &header) {
    Applet applet;
    applet.id = static_cast<uint16_t>(header[0x14] << 8 | header[0x15]);
    for (size_t i = 0x18; i < 0x3c && header[i]; ++i) applet.name += static_cast<char>(header[i]);
    applet.major = header[0x3c];
    applet.minor = header[0x3d];
    // The System's header has other flags; it is always there.
    applet.present = header[0x10] == 0xff || applet.id == neo::appletSystem;
    return applet;
}

std::vector<Applet> installedApplets(NeoProtocol &neo) {
    neo.reset();
    neo.switchApplet(neo::appletSystem);
    std::vector<Applet> result;
    for (const auto &header : neo.listApplets()) result.push_back(appletFromHeader(header));
    return result;
}

std::optional<Applet> findPresent(const std::vector<Applet> &applets, uint16_t id) {
    for (const auto &applet : applets) {
        if (applet.present && applet.id == id) return applet;
    }
    return std::nullopt;
}

std::vector<neo::FileAttributes> listFiles(NeoProtocol &neo, uint16_t applet) {
    neo.reset();
    neo.switchApplet(neo::appletSystem);
    std::vector<neo::FileAttributes> files;
    for (int index = 1; index < 256; ++index) {
        std::optional<neo::FileAttributes> file;
        try {
            file = neo.fileAttributes(applet, index);
        } catch (const NeoProtocolError &) {
            break; // the applet is not installed
        }
        if (!file) break;
        files.push_back(*file);
    }
    return files;
}

// Checks an applet image before it is sent (the OS programs whatever it gets
// directly after the last applet, without erasing). Empty when it looks right.
std::string checkAppletImage(const std::vector<uint8_t> &image, firmware::AppletInfo &info) {
    const auto parsed = firmware::parseApplet(image);
    if (!parsed) return "not a SmartApplet (no C0FFEEAD header)";
    info = *parsed;
    if (image.size() < 0x94) return "too small for a SmartApplet";
    if (info.romSize != image.size()) {
        return "the header's size (" + std::to_string(info.romSize) + ") is not the file size (" +
               std::to_string(image.size()) + ")";
    }
    const size_t end = image.size() - 4;
    const uint32_t footer = static_cast<uint32_t>(image[end] << 24 | image[end + 1] << 16 | image[end + 2] << 8 | image[end + 3]);
    if (footer != firmware::appletFooter) return "no CAFEFEED footer";
    if (image[0x10] != 0xff) return "the header's flags do not start with FF";
    if (info.appletId == neo::appletSystem) return "applet ID 0000 is the System";
    if (image.size() > 0x80000) return "larger than 512 KiB";
    return {};
}

} // namespace matneo::manager
