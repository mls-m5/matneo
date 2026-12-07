#pragma once

// Builds the Neo's flash image from the files NEO Manager installs: the Small
// ROM, the OS updater package and SmartApplets. See docs/file-formats.md.

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace matneo {

namespace firmware {

constexpr uint32_t flashBase = 0x00400000;
constexpr uint32_t flashSize = 0x00400000; // M29W320EB, 4 MiB
constexpr uint32_t appletAreaStart = 0x00470000;
constexpr uint32_t appletSignature = 0xc0ffeead;
constexpr uint32_t appletFooter = 0xcafefeed;

struct AppletInfo {
    uint32_t address = 0; // flash address of the header
    uint32_t romSize = 0;
    uint16_t appletId = 0;
    std::string name;
    int versionMajor = 0;
    int versionMinor = 0;
};

// Header fields of an applet image (nullopt if the signature is wrong).
std::optional<AppletInfo> parseApplet(const std::vector<uint8_t> &image, uint32_t offset = 0);

std::vector<uint8_t> readFile(const std::filesystem::path &path);

// The font applets in the backup's extra-fonts/ folder and its "Swedish&Danish
// fonts" folder, the Swedish ones first (docs/swedish.md). Files that are not
// applets (SVNeoFontLarge.os3kapp is a macOS alias) and a second applet with an
// ID already listed (DKNeoFontLarge and SVtech6 are both $7170) are left out and
// described in `skipped` when given.
std::vector<std::filesystem::path> extraFontFiles(const std::filesystem::path &backupDir,
                                                  std::vector<std::string> *skipped = nullptr);

} // namespace firmware

class FlashImage {
public:
    FlashImage();

    // The Small ROM image at the start of the flash (vectors at offset 0).
    void placeSmallRom(const std::vector<uint8_t> &image);
    // OS updater package: segment table at 0x50 (address, length pairs).
    void placeOs(const std::vector<uint8_t> &package);
    // Appends an applet to the chain starting at 0x470000. Throws on a bad image.
    firmware::AppletInfo addApplet(const std::vector<uint8_t> &image);

    const std::vector<uint8_t> &data() const { return _data; }
    std::vector<uint8_t> &data() { return _data; }
    const std::vector<firmware::AppletInfo> &applets() const { return _applets; }

    // An existing flash image (for example from a saved state), with its
    // applet chain parsed so more applets can be appended.
    static FlashImage fromData(std::vector<uint8_t> data);
    bool hasApplet(uint16_t appletId) const;

    // The default set from the backup directory: Small ROM, OS 3.14 and the
    // applets listed in applets-uk (except the System dump).
    static FlashImage fromBackup(const std::filesystem::path &backupDir);

private:
    void place(uint32_t address, const uint8_t *bytes, size_t size);

    std::vector<uint8_t> _data;
    std::vector<firmware::AppletInfo> _applets;
    uint32_t _nextApplet = firmware::appletAreaStart;
};

} // namespace matneo
