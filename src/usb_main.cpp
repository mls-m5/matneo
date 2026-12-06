// matneo-usb: moves AlphaWord files between a real AlphaSmart Neo and this
// computer over USB in direct mode, so the computer's keyboard layout does
// not matter (docs/usb-transfer.md). Linux only (usbfs).
//
//   matneo-usb info                 OS version and applets
//   matneo-usb files [APPLET]       files of an applet (default AlphaWord, A000)
//   matneo-usb get N [OUT.txt]      file N (1-8) as UTF-8 text (default: stdout)
//   matneo-usb get-all DIR          every AlphaWord file as DIR/File N.txt
//   matneo-usb put N IN.txt --yes   replace file N with a UTF-8 text file
//   matneo-usb keyboard             switch the Neo back to keyboard mode
//   matneo-usb install FILE.os3kapp --yes   add a SmartApplet as NEO Manager does
//                                   (the Neo's OS programs its own flash; see docs/usb.md)
//   matneo-usb remove SLOT --yes    command 0x05: SLOT is the OS's applet slot, not the
//                                   applet ID (experimental)
//
// --applet ID (hex) selects another applet's files (for example matneo
// Edit's, FF71) for files/get/get-all/put.

#include "neo_protocol.h"
#include "usb_transfer.h"
#include "usbfs_transport.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>
#include <vector>

using namespace matneo;

namespace {

int usage() {
    std::fprintf(stderr, "usage: matneo-usb info | files | get N [OUT] | get-all DIR | put N IN --yes | keyboard\n"
                         "                  | install FILE.os3kapp --yes | remove SLOT --yes\n"
                         "       [--applet ID]\n");
    return 2;
}

// One exchange as NEO Manager does it: ping, reset, select the applet, the
// commands, reset.
template <typename Function>
auto session(NeoProtocol &protocol, uint16_t applet, Function function) {
    protocol.hello();
    protocol.reset();
    protocol.switchApplet(applet);
    auto result = function();
    protocol.reset();
    return result;
}

std::string appletName(const std::vector<uint8_t> &header) {
    std::string name;
    for (size_t i = 0x18; i < 0x3c && header[i]; ++i) name += static_cast<char>(header[i]);
    return name;
}

} // namespace

int main(int argc, char **argv) {
    std::vector<std::string> args;
    uint16_t applet = neo::appletAlphaWord;
    bool confirmed = false;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--applet" && i + 1 < argc) applet = static_cast<uint16_t>(std::strtoul(argv[++i], nullptr, 16));
        else if (arg == "--yes") confirmed = true;
        else args.push_back(arg);
    }
    if (args.empty()) return usage();
    const std::string command = args[0];

    try {
        UsbfsTransport transport;
        NeoProtocol protocol{transport};
        if (command == "info") {
            const auto version = session(protocol, neo::appletSystem, [&] { return protocol.osVersion(); });
            std::printf("%s\n", version.c_str());
            const auto applets = session(protocol, neo::appletSystem, [&] { return protocol.listApplets(); });
            for (const auto &header : applets) {
                std::printf("  %04X  %s %d.%d\n", header[0x14] << 8 | header[0x15], appletName(header).c_str(),
                            header[0x3c], header[0x3d]);
            }
        }
        else if (command == "files") {
            // One dialogue per query, as NEO Manager does.
            for (int index = 1; index < 256; ++index) {
                const auto file =
                    session(protocol, neo::appletSystem, [&] { return protocol.fileAttributes(applet, index); });
                if (!file) break;
                std::printf("%d  %-16s %6u bytes  key File %d\n", file->index, file->name.c_str(), file->allocatedSize,
                            file->space);
            }
        }
        else if ((command == "get" && args.size() >= 2) || (command == "get-all" && args.size() == 2)) {
            // One protocol dialogue per request (reset, System applet), as the Neo expects.
            for (const auto &file : usb::readTextFiles(protocol, applet)) {
                if (command == "get" && file.index != std::atoi(args[1].c_str())) continue;
                const std::string out = command == "get" ? (args.size() > 2 ? args[2] : "-")
                                                         : (std::filesystem::path{args[1]} / usb::exportFileName(file)).string();
                if (out == "-") {
                    std::fwrite(file.text.data(), 1, file.text.size(), stdout);
                }
                else {
                    std::ofstream{out, std::ios::binary} << file.text;
                    std::fprintf(stderr, "%s: %zu bytes\n", out.c_str(), file.text.size());
                }
            }
        }
        else if (command == "put" && args.size() == 3) {
            if (!confirmed) {
                std::fprintf(stderr, "matneo-usb: put replaces file %s on the Neo; add --yes to do it\n",
                             args[1].c_str());
                return 2;
            }
            std::ifstream file{args[2], std::ios::binary};
            const std::string text{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
            usb::writeTextFile(protocol, applet, std::atoi(args[1].c_str()), text);
            std::fprintf(stderr, "file %s written\n", args[1].c_str());
        }
        else if ((command == "install" || command == "remove") && args.size() == 2) {
            if (!confirmed) {
                std::fprintf(stderr, "matneo-usb: %s changes the Neo's flash; add --yes to do it\n", command.c_str());
                return 2;
            }
            protocol.hello();
            protocol.reset();
            protocol.switchApplet(neo::appletSystem);
            if (command == "install") {
                std::ifstream file{args[1], std::ios::binary};
                const std::vector<uint8_t> image{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
                protocol.installApplet(image);
                std::fprintf(stderr, "installed %s (%zu bytes)\n", args[1].c_str(), image.size());
            } else {
                protocol.removeApplet(static_cast<uint16_t>(std::strtoul(args[1].c_str(), nullptr, 0)));
                std::fprintf(stderr, "removed applet slot %s\n", args[1].c_str());
            }
            protocol.reset();
        }
        else if (command == "keyboard") {
            protocol.hello();
            protocol.reset();
            protocol.switchApplet(neo::appletSystem);
            protocol.restart();
        }
        else {
            return usage();
        }
    }
    catch (const NeoProtocolError &error) {
        std::fprintf(stderr, "matneo-usb: %s\n", error.what());
        return 1;
    }
    return 0;
}
