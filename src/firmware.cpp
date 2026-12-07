#include "firmware.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace matneo {

using namespace firmware;

namespace {

uint32_t get32(const std::vector<uint8_t> &data, size_t offset) {
    if (offset + 4 > data.size()) throw std::runtime_error{"image too short"};
    return uint32_t{data[offset]} << 24 | uint32_t{data[offset + 1]} << 16 | uint32_t{data[offset + 2]} << 8 |
           data[offset + 3];
}

} // namespace

std::vector<uint8_t> firmware::readFile(const std::filesystem::path &path) {
    std::ifstream file{path, std::ios::binary};
    if (!file) throw std::runtime_error{"cannot open " + path.string()};
    return {std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
}

std::optional<AppletInfo> firmware::parseApplet(const std::vector<uint8_t> &image, uint32_t offset) {
    if (offset + 0x84 > image.size() || get32(image, offset) != appletSignature) return std::nullopt;
    AppletInfo info;
    info.address = offset;
    info.romSize = get32(image, offset + 4);
    info.appletId = static_cast<uint16_t>(image[offset + 0x14] << 8 | image[offset + 0x15]);
    for (size_t i = 0; i < 36 && image[offset + 0x18 + i]; ++i) {
        info.name += static_cast<char>(image[offset + 0x18 + i]);
    }
    info.versionMajor = image[offset + 0x3c];
    info.versionMinor = image[offset + 0x3d];
    return info;
}

std::vector<std::filesystem::path> firmware::extraFontFiles(const std::filesystem::path &backupDir,
                                                            std::vector<std::string> *skipped) {
    const auto folder = backupDir / "extra-fonts";
    std::vector<std::filesystem::path> candidates;
    for (const auto &directory : {folder / "Swedish&Danish fonts", folder}) {
        std::error_code error;
        std::vector<std::filesystem::path> files;
        for (const auto &entry : std::filesystem::directory_iterator{directory, error}) {
            auto extension = entry.path().extension().string();
            for (auto &c : extension) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (entry.is_regular_file() && extension == ".os3kapp") files.push_back(entry.path());
        }
        std::sort(files.begin(), files.end(), [](const auto &a, const auto &b) {
            // SV before DK: the Swedish fonts win the shared ID.
            const bool aSwedish = a.filename().string().rfind("SV", 0) == 0;
            const bool bSwedish = b.filename().string().rfind("SV", 0) == 0;
            return aSwedish != bSwedish ? aSwedish : a.filename() < b.filename();
        });
        candidates.insert(candidates.end(), files.begin(), files.end());
    }
    std::vector<std::filesystem::path> result;
    std::vector<std::pair<uint16_t, std::string>> ids;
    for (const auto &path : candidates) {
        const auto image = readFile(path);
        const auto info = parseApplet(image);
        if (!info || info->romSize != image.size()) {
            if (skipped) skipped->push_back(path.filename().string() + ": not a SmartApplet");
            continue;
        }
        const auto same = std::find_if(ids.begin(), ids.end(), [&](const auto &id) { return id.first == info->appletId; });
        if (same != ids.end()) {
            if (skipped) skipped->push_back(path.filename().string() + ": same applet ID as " + same->second);
            continue;
        }
        ids.emplace_back(info->appletId, path.filename().string());
        result.push_back(path);
    }
    return result;
}

FlashImage::FlashImage() : _data(flashSize, 0xff) {}

void FlashImage::place(uint32_t address, const uint8_t *bytes, size_t size) {
    if (address < flashBase || address - flashBase + size > _data.size()) {
        throw std::runtime_error{"image does not fit in the flash"};
    }
    std::copy(bytes, bytes + size, _data.begin() + (address - flashBase));
}

void FlashImage::placeSmallRom(const std::vector<uint8_t> &image) {
    if (image.size() < 8 || image.size() > 0x10000) throw std::runtime_error{"not a Small ROM image"};
    place(flashBase, image.data(), image.size());
}

void FlashImage::placeOs(const std::vector<uint8_t> &package) {
    if (package.size() < 0x70 || get32(package, 0) != 0xffffffffu) throw std::runtime_error{"not an OS package"};
    // Segments are stored back to back in the file, each rounded up to 1 KiB.
    size_t fileOffset = 0;
    for (int i = 0; i < 3; ++i) {
        const uint32_t address = get32(package, 0x50 + 8 * i);
        const uint32_t length = get32(package, 0x54 + 8 * i);
        if (length == 0) continue;
        const size_t stored = (length + 0x3ffu) & ~size_t{0x3ff};
        if (fileOffset + stored > package.size()) throw std::runtime_error{"OS package segment outside the file"};
        place(address, package.data() + fileOffset, stored);
        fileOffset += stored;
    }
}

AppletInfo FlashImage::addApplet(const std::vector<uint8_t> &image) {
    auto info = parseApplet(image);
    if (!info || info->romSize != image.size() || get32(image, image.size() - 4) != appletFooter) {
        throw std::runtime_error{"not a SmartApplet image"};
    }
    info->address = _nextApplet;
    place(_nextApplet, image.data(), image.size());
    _nextApplet += (info->romSize + 3u) & ~3u;
    _applets.push_back(*info);
    return *info;
}

FlashImage FlashImage::fromData(std::vector<uint8_t> data) {
    FlashImage flash;
    data.resize(flashSize, 0xff);
    flash._data = std::move(data);
    uint32_t address = appletAreaStart;
    while (address + 0x84 <= flashBase + flashSize) {
        const auto info = parseApplet(flash._data, address - flashBase);
        if (!info || info->romSize < 0x88 || address + info->romSize > flashBase + flashSize) break;
        AppletInfo placed = *info;
        placed.address = address;
        flash._applets.push_back(placed);
        address += (info->romSize + 3u) & ~3u;
    }
    flash._nextApplet = address;
    return flash;
}

bool FlashImage::hasApplet(uint16_t appletId) const {
    for (const auto &applet : _applets) {
        if (applet.appletId == appletId) return true;
    }
    return false;
}

FlashImage FlashImage::fromBackup(const std::filesystem::path &backupDir) {
    FlashImage flash;
    const auto applets = backupDir / "neo-manager-files-uk" / "applets";
    flash.placeSmallRom(readFile(applets / "smallos3kneorom.os3kos"));
    flash.placeOs(readFile(applets / "os3kneorom.os3kos"));
    // The applets the user had on the device, in the order of appletlist.json.
    const char *names[] = {
        "AlphaWordPlus.os3kapp", "KazTypingTutor.os3kapp",    "Calculator.os3kapp",
        "Beamer.os3kapp",        "ControlPanelUk.os3kapp",    "SpellCheckUK.os3kapp",
        "ThesarousLargeUk.os3kapp", "NeoFontSmall.os3kapp",   "NeoFontMedium.os3kapp",
        "NeoFontLarge.os3kapp",  "NeoFontVeryLarge.os3kapp", "NeoFontExtraLarge.os3kapp",
    };
    for (const char *name : names) {
        const auto path = backupDir / "applets-uk" / name;
        if (std::filesystem::exists(path)) flash.addApplet(readFile(path));
    }
    return flash;
}

} // namespace matneo
