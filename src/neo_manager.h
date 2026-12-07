#pragma once
// What NEO Manager does with a Neo in direct mode, on top of NeoProtocol:
// the applet list, the file list of an applet, and the checks before an
// applet image is sent. Used by matneo-usb (a real Neo over usbfs, or the
// emulated one) and by the web page for a real Neo over WebUSB
// (src/webusb_main.cpp). See docs/usb-transfer.md.
#include "firmware.h"
#include "neo_protocol.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace matneo::manager {

struct Applet {
    uint16_t id = 0;
    std::string name;
    int major = 0;
    int minor = 0;
    bool present = true; // removed applets keep their header; the flags' high byte is no longer FF
};

Applet appletFromHeader(const std::vector<uint8_t> &header);
// Every applet header in the flash, removed ones included (reset, System, list).
std::vector<Applet> installedApplets(NeoProtocol &neo);
std::optional<Applet> findPresent(const std::vector<Applet> &applets, uint16_t id);
// The files of `applet`; empty when it is not installed.
std::vector<neo::FileAttributes> listFiles(NeoProtocol &neo, uint16_t applet);
// Checks an applet image before it is sent (the OS programs whatever it gets
// directly after the last applet, without erasing). Empty when it looks right.
std::string checkAppletImage(const std::vector<uint8_t> &image, firmware::AppletInfo &info);

} // namespace matneo::manager
