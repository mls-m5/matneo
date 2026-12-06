#pragma once

// Moving text between the emulated Neo and the host computer over the
// emulated USB cable, the way NEO Manager does it (direct mode, layout
// independent) and the way the Neo's Send key does it (keyboard mode, HID
// reports). Used by matneo-check and the desktop frontend. See docs/usb.md
// and docs/usb-transfer.md.

#include "neo_protocol.h"
#include "usb_host.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace matneo {

namespace usb {

constexpr uint16_t appletMatneoEdit = 0xff71;

struct TextFile {
    uint16_t applet = 0;
    int index = 0;
    std::string name;
    std::string text; // UTF-8
};

// From a freshly plugged-in Neo: wait for it to connect, enumerate it in
// keyboard mode and switch to direct mode. nullopt when any step fails.
std::optional<UsbDeviceInfo> openDirectMode(UsbHost &host, double connectTimeout = 5);

// Every file of `applet` as UTF-8 text. Each read is its own protocol dialogue
// (reset, switch to the System applet), as the Neo expects. An applet that is
// not installed gives an empty list.
std::vector<TextFile> readTextFiles(NeoProtocol &neo, uint16_t applet);
// Replaces file `index` of `applet` with UTF-8 `text` (converted to the Neo's
// character set; new lines become 0x0D).
void writeTextFile(NeoProtocol &neo, uint16_t applet, int index, const std::string &text);

// "alphaword-1-File 1.txt": applet, index and the Neo's file name, with
// characters that are unsafe in file names replaced by '_'.
std::string exportFileName(const TextFile &file);

// Turns boot-protocol keyboard reports from the Neo (Send in keyboard mode)
// into text: a key counts when it appears in a report and was not held in the
// previous one. US layout, as the Neo's firmware uses.
class HidTextCapture {
public:
    void feed(const std::vector<uint8_t> &report);
    const std::string &text() const { return _text; }
    std::string take();

private:
    std::array<uint8_t, 6> _held{};
    std::string _text;
};

} // namespace usb

} // namespace matneo
