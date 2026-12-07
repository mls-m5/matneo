// matneo-usb: moves AlphaWord files between a real AlphaSmart Neo and this
// computer over USB in direct mode, so the computer's keyboard layout does
// not matter (docs/usb-transfer.md). Linux only (usbfs).
//
//   matneo-usb info                 OS version and applets (reads only)
//   matneo-usb files                files of an applet (reads only)
//   matneo-usb get N [OUT.txt]      file N as UTF-8 text (default: stdout; reads only)
//   matneo-usb get-all DIR          every file of the applet as DIR/alphaword-N-NAME.txt (reads only)
//   matneo-usb put N IN.txt --yes   replace file N with a UTF-8 text file, then read it back
//   matneo-usb install FILE.os3kapp --yes [--replace]
//                                   add a SmartApplet as NEO Manager does (the Neo's OS
//                                   programs its own flash; see docs/usb.md). An applet whose
//                                   ID is installed is refused unless --replace (remove first)
//   matneo-usb remove ID --yes      remove the applet with this ID (hex, e.g. FF71)
//   matneo-usb keyboard             switch the Neo back to keyboard mode
//   matneo-usb direct               switch the Neo to direct mode and leave it there, for
//                                   the WebUSB page (browsers may not send the switch)
//
// Without --yes, put/install/remove print what they would do and change nothing.
// --applet ID (hex) selects another applet's files (for example matneo Edit's,
// FF71) for files/get/get-all/put.
//
// --emulated runs the same commands against an emulated Neo instead (booted
// from the backup in --dump DIR, or from --emulated-state FILE), through its
// emulated USB controller; --save-state FILE keeps the result. Used by the
// ctests usb_tool_*; it exercises everything except usbfs_transport.cpp.

#include "emulator_session.h"
#include "firmware.h"
#include "neo_manager.h"
#include "neo_protocol.h"
#include "usb_host.h"
#include "usb_neo_transport.h"
#include "usb_transfer.h"
#include "usbfs_transport.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using namespace matneo;
using namespace matneo::manager;

namespace {

struct Options {
    std::vector<std::string> args;
    uint16_t applet = neo::appletAlphaWord;
    bool confirmed = false;
    bool replace = false;
    bool emulated = false;
    std::string emulatedState;
    std::string saveState;
    std::string dumpDir = MATNEO_DUMP_DIR;
};

int usage() {
    std::fprintf(stderr,
                 "usage: matneo-usb info | files | get N [OUT] | get-all DIR | put N IN [--yes]\n"
                 "                  | install FILE.os3kapp [--yes] [--replace] | remove ID [--yes] | keyboard | direct\n"
                 "       [--applet ID]\n"
                 "       [--emulated | --emulated-state FILE] [--save-state FILE] [--dump DIR]\n");
    return 2;
}

// The command and its argument count, checked before anything touches USB.
bool validCommand(const std::vector<std::string> &args) {
    const std::string &command = args[0];
    const size_t count = args.size() - 1;
    return ((command == "info" || command == "files" || command == "keyboard" || command == "direct") && count == 0) ||
           (command == "get" && (count == 1 || count == 2)) || (command == "get-all" && count == 1) ||
           (command == "put" && count == 2) || ((command == "install" || command == "remove") && count == 1);
}

std::vector<uint8_t> readBinary(const std::string &path) {
    std::ifstream file{path, std::ios::binary};
    if (!file) throw NeoProtocolError{"cannot read " + path};
    return {std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
}

int run(NeoProtocol &neo, const Options &options) {
    const auto &args = options.args;
    const std::string &command = args[0];
    neo.hello();

    if (command == "info" && args.size() == 1) {
        neo.reset();
        neo.switchApplet(neo::appletSystem);
        std::printf("%s\n", neo.osVersion().c_str());
        for (const auto &applet : installedApplets(neo)) {
            std::printf("  %04X  %s %d.%d%s\n", applet.id, applet.name.c_str(), applet.major, applet.minor,
                        applet.present ? "" : "  (removed)");
        }
    }
    else if (command == "files" && args.size() == 1) {
        for (const auto &file : listFiles(neo, options.applet)) {
            std::printf("%d  %-16s %6u bytes  key File %d\n", file.index, file.name.c_str(), file.allocatedSize,
                        file.space);
        }
    }
    else if ((command == "get" && (args.size() == 2 || args.size() == 3)) || (command == "get-all" && args.size() == 2)) {
        const int wanted = command == "get" ? std::atoi(args[1].c_str()) : 0;
        bool found = false;
        if (command == "get-all") std::filesystem::create_directories(args[1]);
        for (const auto &file : usb::readTextFiles(neo, options.applet)) {
            if (command == "get" && file.index != wanted) continue;
            found = true;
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
        if (!found) {
            std::fprintf(stderr, "matneo-usb: no %s on the Neo\n", command == "get" ? "such file" : "files");
            return 1;
        }
    }
    else if (command == "put" && args.size() == 3) {
        const int index = std::atoi(args[1].c_str());
        const auto bytes = readBinary(args[2]);
        const std::string text{bytes.begin(), bytes.end()};
        const auto converted = neo::utf8ToNeoText(text);
        std::optional<neo::FileAttributes> target;
        for (const auto &file : listFiles(neo, options.applet)) {
            if (file.index == index) target = file;
        }
        if (!target) {
            std::fprintf(stderr, "matneo-usb: file %d does not exist on the Neo (see 'files')\n", index);
            return 1;
        }
        std::fprintf(stderr, "put: file %d \"%s\" (%u bytes allocated) will be replaced by %s (%zu bytes)\n", index,
                     target->name.c_str(), target->allocatedSize, args[2].c_str(), converted.size());
        if (!options.confirmed) {
            std::fprintf(stderr, "matneo-usb: nothing written; add --yes to do it\n");
            return 2;
        }
        usb::writeTextFile(neo, options.applet, index, text);
        // Read it back: the Neo stores what it was sent, or we say so.
        const auto files = usb::readTextFiles(neo, options.applet);
        const auto expected = neo::neoTextToUtf8(converted);
        for (const auto &file : files) {
            if (file.index != index) continue;
            if (file.text != expected) {
                std::fprintf(stderr, "matneo-usb: file %d was written, but reads back differently\n", index);
                return 1;
            }
            std::fprintf(stderr, "file %d written and verified\n", index);
            return 0;
        }
        std::fprintf(stderr, "matneo-usb: file %d was written, but cannot be read back\n", index);
        return 1;
    }
    else if (command == "install" && args.size() == 2) {
        const auto image = readBinary(args[1]);
        firmware::AppletInfo info;
        if (const auto problem = checkAppletImage(image, info); !problem.empty()) {
            std::fprintf(stderr, "matneo-usb: %s: %s; nothing sent\n", args[1].c_str(), problem.c_str());
            return 1;
        }
        const auto installed = findPresent(installedApplets(neo), info.appletId);
        std::fprintf(stderr, "install: %s %d.%d (ID %04X, %zu bytes) from %s\n", info.name.c_str(), info.versionMajor,
                     info.versionMinor, info.appletId, image.size(), args[1].c_str());
        if (installed && !options.replace) {
            std::fprintf(stderr,
                         "matneo-usb: an applet with ID %04X is already installed (%s %d.%d); add --replace to "
                         "remove it first (its files may be lost)\n",
                         info.appletId, installed->name.c_str(), installed->major, installed->minor);
            return 1;
        }
        if (installed) {
            std::fprintf(stderr, "install: first removes the installed %s %d.%d (its files may be lost)\n",
                         installed->name.c_str(), installed->major, installed->minor);
        }
        std::fprintf(stderr, "install: the Neo's OS programs it into free flash after the last applet "
                             "(removed applets keep their space)\n");
        if (!options.confirmed) {
            std::fprintf(stderr, "matneo-usb: nothing changed; add --yes to do it\n");
            return 2;
        }
        if (installed) {
            neo.reset();
            neo.switchApplet(neo::appletSystem);
            neo.removeApplet(info.appletId);
        }
        neo.reset();
        neo.switchApplet(neo::appletSystem);
        neo.installApplet(image);
        if (!findPresent(installedApplets(neo), info.appletId)) {
            std::fprintf(stderr, "matneo-usb: the Neo accepted the applet, but does not list it\n");
            return 1;
        }
        std::fprintf(stderr, "%s %s %d.%d; it is in the Applets menu now\n", installed ? "replaced" : "installed",
                     info.name.c_str(), info.versionMajor, info.versionMinor);
    }
    else if (command == "remove" && args.size() == 2) {
        const auto id = static_cast<uint16_t>(std::strtoul(args[1].c_str(), nullptr, 16));
        if (id == neo::appletSystem) {
            std::fprintf(stderr, "matneo-usb: the System (0000) cannot be removed\n");
            return 1;
        }
        const auto installed = findPresent(installedApplets(neo), id);
        if (!installed) {
            std::fprintf(stderr, "matneo-usb: no applet with ID %04X is installed (see 'info')\n", id);
            return 1;
        }
        std::fprintf(stderr, "remove: %s %d.%d (ID %04X); its files may be lost%s\n", installed->name.c_str(), installed->major,
                     installed->minor, id, id == neo::appletAlphaWord ? " -- this is AlphaWord, with all your texts" : "");
        if (!options.confirmed) {
            std::fprintf(stderr, "matneo-usb: nothing changed; add --yes to do it\n");
            return 2;
        }
        neo.reset();
        neo.switchApplet(neo::appletSystem);
        neo.removeApplet(id);
        if (findPresent(installedApplets(neo), id)) {
            std::fprintf(stderr, "matneo-usb: the Neo still lists %04X\n", id);
            return 1;
        }
        std::fprintf(stderr, "removed %s\n", installed->name.c_str());
    }
    else if (command == "keyboard" && args.size() == 1) {
        neo.reset();
        neo.switchApplet(neo::appletSystem);
        neo.restart();
        std::fprintf(stderr, "the Neo returns to keyboard mode\n");
    }
    else if (command == "direct" && args.size() == 1) {
        std::fprintf(stderr, "the Neo stays in direct mode (081E:BD01, \"Connected to NEO Manager\") until it is "
                             "unplugged; connect the web page's usb.html now\n");
    }
    else {
        return usage();
    }
    neo.reset();
    return 0;
}

// After a command on a Neo that was in keyboard mode: back to keyboard mode,
// as neotools does, so the user need not unplug it. The Neo may not answer.
void returnToKeyboardMode(NeoProtocol &neo) {
    try {
        neo.reset();
        neo.switchApplet(neo::appletSystem);
        neo.restart();
    } catch (const NeoProtocolError &) {
    }
}

int runEmulated(const Options &options) {
    EmulatorSession session;
    try {
        session.loadFlash(FlashImage::fromBackup(options.dumpDir).data());
    } catch (const std::exception &error) {
        std::fprintf(stderr, "matneo-usb: no firmware for --emulated in %s: %s\n", options.dumpDir.c_str(),
                     error.what());
        return 77;
    }
    if (!options.emulatedState.empty() && !session.loadState(options.emulatedState)) {
        std::fprintf(stderr, "matneo-usb: cannot load the state %s\n", options.emulatedState.c_str());
        return 1;
    }
    session.reset();
    if (options.emulatedState.empty()) {
        // First boot: the lithium-battery question (Y, Enter), then AlphaWord.
        const auto press = [&](int usage) {
            session.setKey(usage, true);
            session.run(0.1);
            session.setKey(usage, false);
        };
        session.run(2);
        press(0x1c); // Y
        session.run(1);
        press(0x28); // Enter
    }
    session.run(10);

    session.setUsbCable(true);
    UsbHost host{session.usbChip(), [&](double seconds) {
                     session.updateUsbInterrupt();
                     session.run(seconds);
                     session.updateUsbInterrupt();
                 }};
    const auto direct = usb::openDirectMode(host);
    if (!direct) {
        std::fprintf(stderr, "matneo-usb: the emulated Neo did not switch to direct mode\n");
        return 1;
    }
    UsbNeoTransport transport{host, *direct};
    NeoProtocol neo{transport};
    int result = 1;
    try {
        result = run(neo, options);
        if (options.args[0] != "keyboard" && options.args[0] != "direct") returnToKeyboardMode(neo);
    } catch (const NeoProtocolError &error) {
        std::fprintf(stderr, "matneo-usb: %s\n", error.what());
    }
    session.setUsbCable(false);
    session.run(2); // the OS notices the unplug
    if (!options.saveState.empty() && !session.saveState(options.saveState)) {
        std::fprintf(stderr, "matneo-usb: cannot save the state %s\n", options.saveState.c_str());
        return 1;
    }
    return result;
}

} // namespace

int main(int argc, char **argv) {
    Options options;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        const bool hasValue = i + 1 < argc;
        if (arg == "--applet" && hasValue) options.applet = static_cast<uint16_t>(std::strtoul(argv[++i], nullptr, 16));
        else if (arg == "--yes") options.confirmed = true;
        else if (arg == "--replace") options.replace = true;
        else if (arg == "--emulated") options.emulated = true;
        else if (arg == "--emulated-state" && hasValue) {
            options.emulated = true;
            options.emulatedState = argv[++i];
        }
        else if (arg == "--save-state" && hasValue) options.saveState = argv[++i];
        else if (arg == "--dump" && hasValue) options.dumpDir = argv[++i];
        else if (arg.rfind("--", 0) == 0) return usage();
        else options.args.push_back(arg);
    }
    if (options.args.empty() || !validCommand(options.args)) return usage();
    if (options.emulated) return runEmulated(options);
    if (!options.saveState.empty()) return usage();

    try {
        UsbfsTransport transport;
        NeoProtocol neo{transport};
        const int result = run(neo, options);
        if (transport.wasKeyboardMode() && options.args[0] != "keyboard" && options.args[0] != "direct") {
            returnToKeyboardMode(neo);
        }
        return result;
    }
    catch (const NeoProtocolError &error) {
        std::fprintf(stderr, "matneo-usb: %s\n", error.what());
        return 1;
    }
}
