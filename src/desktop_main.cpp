// matneo: the native SDL2 frontend. Shows the Neo's LCD in a window, passes
// the PC keyboard to the Neo and keeps the battery-backed RAM and the flash in
// a state file between runs. See docs/frontends.md.
//
//   matneo [--dump DIR | --firmware DIR] [--state FILE] [--fresh] [--scale N] [--frames N]
//
// The emulation itself is EmulatorSession; this file only does I/O. All work
// of one displayed frame is in App::frame(). Natively main() loops over it; the
// web build (__EMSCRIPTEN__, docs/web.md) calls it from emscripten_set_main_loop_arg
// and keeps the firmware and the state in IndexedDB under /neo.

#include "emulator_session.h"
#include "firmware.h"
#include "keymap.h"
#include "png_writer.h"
#include "usb_host.h"
#include "usb_neo_transport.h"
#include "usb_transfer.h"
#ifndef __EMSCRIPTEN__
#include "ir_socket.h"
#else
#include "ir_receiver.h"
#endif

#include <SDL.h>

#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#endif

#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

#ifndef MATNEO_DUMP_DIR
#define MATNEO_DUMP_DIR "alphasmart-neo-backup"
#endif

using namespace matneo;

namespace {

constexpr int lcdWidth = Lcd::width;
constexpr int lcdHeight = Lcd::height;
constexpr double maxFrameSeconds = 0.1; // after a stall, do not try to catch up
constexpr double autosaveSeconds = 10;
// Typing is saved sooner: once no key came for typingPauseSeconds, at most every
// minimumSaveInterval (a reload on the web keeps only what reached IndexedDB).
constexpr double typingPauseSeconds = 1.5;
constexpr double minimumSaveInterval = 2.0;
// After a warm start (a loaded state, a reset, the restart that ends a USB job) the OS takes
// keys again once it sends the focused applet its first IDLE message. The call site in
// OS 3.14 (UK, US): `tst.l d7; bne; pea 6(a7); move.l d6,-(a7); move.l d7,-(a7);
// movea.l (a2),a0; jsr (a0)` dispatches message 0 (IDLE); the handler returns to $417CA8.
// Other OS versions fall back to the times below.
constexpr uint32_t idleCallSite = 0x417c98;
constexpr uint32_t idleReturn = 0x417ca8;
constexpr uint8_t idleCallBytes[] = {0x4a, 0x87, 0x66, 0x1e, 0x48, 0x6f, 0x00, 0x06, 0x2f, 0x06,
                                     0x2f, 0x07, 0x20, 0x52, 0x4e, 0x90, 0x4f, 0xef, 0x00, 0x0c};
constexpr double warmStartFallback = 6.0; // seconds, when the IDLE call site is not found
constexpr double usbRestartFallback = 10.0;
constexpr double minimumKeyPress = 0.05; // seconds a key is held at least (neoKey)
#ifdef __EMSCRIPTEN__
constexpr int border = 0; // the page draws the bezel around the canvas
#else
constexpr int border = 8; // LCD pixels of background around the picture
#endif
constexpr double startUpInstallDelay = 3.0; // emulated seconds before applets go in over USB

// Panel colours (ARGB8888): grey-green background, nearly black pixels.
constexpr uint32_t colourLight = 0xffb4bea0;
constexpr uint32_t colourDark = 0xff1c2418;

// A grey level of the screenshots ($20 dark .. $C8 light at the OS's
// contrast) as a panel colour between colourDark and colourLight.
uint32_t panelColour(uint8_t gray) {
    const double t = (0xc8 - gray) / double(0xc8 - 0x20); // 0 = light, 1 = dark, more is darker
    uint32_t colour = 0xff000000;
    for (int shift = 0; shift <= 16; shift += 8) {
        const double from = (colourLight >> shift) & 0xff;
        const double to = (colourDark >> shift) & 0xff;
        const double value = std::clamp(from + (to - from) * t, 0.0, 255.0);
        colour |= static_cast<uint32_t>(value + 0.5) << shift;
    }
    return colour;
}

struct Options {
    std::string dumpDir = MATNEO_DUMP_DIR;
    std::string firmwareDir; // a flat directory with the firmware files (instead of --dump)
    std::filesystem::path statePath;
    bool fresh = false;   // ignore an existing state file
    bool noState = false; // neither load nor save a state file
    int scale = 3;
    long frames = -1; // >= 0: quit after this many frames (smoke tests)
    std::string irSocket; // Unix socket path shared with another matneo (docs/infrared.md)
    bool irLog = false;   // print IR bytes to stderr
    std::vector<std::string> applets; // extra applets to install (--applet, and our own by default)
    bool ownApplets = true;
    bool extraFonts = false; // --extra-fonts: the font applets in DUMP/extra-fonts
    bool printer = false;    // --printer: a USB printer on the Neo's USB-A port
    std::vector<std::pair<int, std::string>> imports; // --import-file N=FILE, sent with Ctrl+Shift+I
    std::string exportDir = ".";                      // --export-dir: where Ctrl+Shift+E writes
    std::vector<std::string> usbInstalls;             // --usb-install FILE, sent with Ctrl+Shift+A
    // Test script (with --frames): Neo keys and host commands at emulated times.
    struct Event {
        double time;
        std::string key;   // a Neo key name (keymap.cpp), or empty
        char host = 0;     // a host command letter (R, S, U, E, I), or 0
    };
    std::vector<Event> script;
};

void usage() {
    std::fputs(R"(usage: matneo [options]

  --dump DIR      backup directory with the firmware (default: )" MATNEO_DUMP_DIR R"()
  --firmware DIR  directory with smallos3kneorom.os3kos, os3kneorom.os3kos and
                  any *.os3kapp applets (instead of --dump)
                  (default when the --dump directory is missing:
                  ~/.local/share/matneo/firmware, if it exists)
  --state FILE    RAM and flash state (default: ~/.local/share/matneo/neo.state)
  --no-state      do not load or save a state file
  --fresh         start from the firmware files, ignore the state file
                  (it is overwritten on exit)
  --scale N       initial window scale (default 3)
  --frames N      quit after N frames (for tests, e.g. with SDL_VIDEODRIVER=dummy)
  --ir-socket PATH  connect the IR port to another matneo using the same path
                  (the first one listens, the second connects; Linux)
  --ir-log        print the bytes sent on the IR port to stderr
  --printer       start with the virtual USB printer plugged in (Ctrl+Shift+L)
  --applet FILE   install a SmartApplet (.os3kapp) if it is not in the flash yet
                  or differs (with a saved state over the emulated USB cable);
                  may be repeated. Our own applets (matneo Edit...) are installed
                  this way by default; --no-own-applets leaves them out.
  --extra-fonts   also install the font applets in the dump's extra-fonts/
                  folder, with the Swedish ones (docs/swedish.md)
  --import-file N=FILE  a UTF-8 text file for AlphaWord file N (1-8), sent over
                  USB with Ctrl+Shift+I; may be repeated
  --export-dir DIR  where Ctrl+Shift+E puts its matneo-export-* folder (default .)
  --usb-install FILE.os3kapp  a SmartApplet to install over USB with Ctrl+Shift+A, as
                  NEO Manager does (the Neo's OS programs its flash); may be repeated
  --press T:KEY, --type T:TEXT, --host T:LETTER  (tests, with --frames) press a Neo
                  key, type letters/digits/spaces (0.25 s each) or run the host
                  command Ctrl+Shift+LETTER at T emulated seconds

Host keys (never sent to the Neo):
  Ctrl+Shift+R  reset          Ctrl+Shift+S  screenshot (PNG in the current directory)
  Ctrl+Shift+F  fullscreen     Ctrl+Shift+Q  quit
  Ctrl+Shift+U  plug the USB cable in or out (keyboard mode: the Neo's Send key
                text is saved as matneo-send-*.txt)
  Ctrl+Shift+E  export all AlphaWord (and matneo Edit) files over USB as .txt
  Ctrl+Shift+I  import the --import-file files over USB
  Ctrl+Shift+A  install the --usb-install applets over USB
  Ctrl+Shift+L  plug a virtual USB printer into the Neo's USB-A port, or unplug it;
                what the Neo prints (Print key) is saved as matneo-print-*.txt (text)
                and matneo-print-*.prn (the raw PCL)
)",
               stderr);
}

// ~/.local/share/matneo (or $XDG_DATA_HOME/matneo); empty when there is no home.
std::filesystem::path userDataDir() {
    if (const char *data = std::getenv("XDG_DATA_HOME"); data && *data) return std::filesystem::path{data} / "matneo";
    if (const char *home = std::getenv("HOME"); home && *home) {
        return std::filesystem::path{home} / ".local" / "share" / "matneo";
    }
    return {};
}

std::filesystem::path defaultStatePath() {
#ifdef __EMSCRIPTEN__
    return "/neo/neo.state";
#endif
    const auto data = userDataDir();
    return data.empty() ? std::filesystem::path{"neo.state"} : data / "neo.state";
}

// Where an installed matneo keeps the user's firmware (a --firmware directory).
std::filesystem::path defaultFirmwareDir() {
    const auto data = userDataDir();
    return data.empty() ? std::filesystem::path{} : data / "firmware";
}

// Our applets next to an installed program: BIN/../share/matneo/applets (docs/packaging.md).
std::filesystem::path installedAppletDir() {
    std::error_code error;
    const auto exe = std::filesystem::read_symlink("/proc/self/exe", error);
    if (error) return {};
    return exe.parent_path().parent_path() / "share" / "matneo" / "applets";
}

std::optional<Options> parseOptions(int argc, char **argv) {
    Options options;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        const bool hasValue = i + 1 < argc;
        if (arg == "--dump" && hasValue) {
            options.dumpDir = argv[++i];
        } else if (arg == "--firmware" && hasValue) {
            options.firmwareDir = argv[++i];
        } else if (arg == "--state" && hasValue) {
            options.statePath = argv[++i];
        } else if (arg == "--no-state") {
            options.noState = true;
        } else if (arg == "--fresh") {
            options.fresh = true;
        } else if (arg == "--scale" && hasValue) {
            options.scale = std::clamp(std::atoi(argv[++i]), 1, 16);
        } else if (arg == "--frames" && hasValue) {
            options.frames = std::atol(argv[++i]);
        } else if (arg == "--ir-socket" && hasValue) {
            options.irSocket = argv[++i];
        } else if (arg == "--ir-log") {
            options.irLog = true;
        } else if (arg == "--applet" && hasValue) {
            options.applets.push_back(argv[++i]);
        } else if (arg == "--no-own-applets") {
            options.ownApplets = false;
        } else if (arg == "--extra-fonts") {
            options.extraFonts = true;
        } else if (arg == "--printer") {
            options.printer = true;
        } else if (arg == "--import-file" && hasValue) {
            const std::string value = argv[++i];
            const auto equals = value.find('=');
            const int index = equals == std::string::npos ? 0 : std::atoi(value.substr(0, equals).c_str());
            if (index < 1 || index > 8) return std::nullopt;
            options.imports.emplace_back(index, value.substr(equals + 1));
        } else if (arg == "--export-dir" && hasValue) {
            options.exportDir = argv[++i];
        } else if (arg == "--usb-install" && hasValue) {
            options.usbInstalls.push_back(argv[++i]);
        } else if ((arg == "--press" || arg == "--type" || arg == "--host") && hasValue) {
            const std::string value = argv[++i];
            const auto colon = value.find(':');
            if (colon == std::string::npos) return std::nullopt;
            double time = std::atof(value.substr(0, colon).c_str());
            const std::string text = value.substr(colon + 1);
            if (arg == "--press") {
                options.script.push_back({time, text});
            } else if (arg == "--host") {
                options.script.push_back({time, {}, static_cast<char>(std::toupper(static_cast<unsigned char>(text[0])))});
            } else {
                for (char c : text) {
                    options.script.push_back({time, c == ' ' ? std::string{"Space"} : std::string(1, c)});
                    time += 0.25;
                }
            }
        } else {
            return std::nullopt;
        }
    }
    for (const auto &event : options.script) {
        if (!event.key.empty() && !keymap::positionForName(event.key)) {
            std::fprintf(stderr, "matneo: unknown key '%s' in --press/--type (names as in src/keymap.cpp)\n",
                         event.key.c_str());
            return std::nullopt;
        }
    }
    if (options.statePath.empty()) options.statePath = defaultStatePath();
#ifndef __EMSCRIPTEN__
    // Installed (the build's dump directory is not there): the user's firmware folder.
    std::error_code error;
    if (options.firmwareDir.empty() && options.dumpDir == MATNEO_DUMP_DIR &&
        !std::filesystem::exists(options.dumpDir, error)) {
        const auto firmware = defaultFirmwareDir();
        if (!firmware.empty() && std::filesystem::is_directory(firmware, error)) options.firmwareDir = firmware.string();
    }
#endif
    return options;
}

// The user closed the window during a USB transfer.
struct UsbCancelled {};

std::string timestamp() {
    char text[32];
    const std::time_t now = std::time(nullptr);
    std::strftime(text, sizeof text, "%Y%m%d-%H%M%S", std::localtime(&now));
    return text;
}

// The firmware files are missing (exit code 77, so ctest skips the smoke test).
class FirmwareMissing : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

std::string lower(std::string text) {
    for (auto &c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

// Flash from a flat directory (the web page's upload directory or --firmware):
// the Small ROM, the OS package and every *.os3kapp, AlphaWord ($A000) first,
// the rest by file name. Files that are not applets (e.g. a romdump) are skipped.
FlashImage flashFromDirectory(const std::filesystem::path &dir) {
    std::filesystem::path smallRom, os;
    std::vector<std::filesystem::path> applets;
    for (const auto &entry : std::filesystem::directory_iterator(dir)) {
        const std::string name = lower(entry.path().filename().string());
        if (name == "smallos3kneorom.os3kos") smallRom = entry.path();
        else if (name == "os3kneorom.os3kos") os = entry.path();
        else if (entry.path().extension().string().size() == 8 && lower(entry.path().extension().string()) == ".os3kapp")
            applets.push_back(entry.path());
    }
    if (smallRom.empty() || os.empty()) {
        throw std::runtime_error("smallos3kneorom.os3kos or os3kneorom.os3kos missing in " + dir.string());
    }
    FlashImage flash;
    flash.placeSmallRom(firmware::readFile(smallRom));
    flash.placeOs(firmware::readFile(os));
    std::vector<std::pair<std::vector<uint8_t>, std::string>> images;
    for (const auto &path : applets) images.emplace_back(firmware::readFile(path), lower(path.filename().string()));
    std::stable_sort(images.begin(), images.end(), [](const auto &a, const auto &b) {
        const auto idA = firmware::parseApplet(a.first), idB = firmware::parseApplet(b.first);
        const bool wordA = idA && idA->appletId == 0xa000, wordB = idB && idB->appletId == 0xa000;
        if (wordA != wordB) return wordA;
        return a.second < b.second;
    });
    for (const auto &[image, name] : images) {
        const auto info = firmware::parseApplet(image);
        if (!info || info->appletId == 0) continue; // not an applet, or the System dump
        try {
            flash.addApplet(image);
        } catch (const std::exception &e) {
            std::fprintf(stderr, "matneo: skipping %s: %s\n", name.c_str(), e.what());
        }
    }
    return flash;
}

class Sdl {
public:
    Sdl() {
        if (SDL_Init(SDL_INIT_VIDEO) != 0) throw std::runtime_error(SDL_GetError());
    }
    ~Sdl() { SDL_Quit(); }
    Sdl(const Sdl &) = delete;
    Sdl &operator=(const Sdl &) = delete;
};

class App {
public:
    explicit App(Options options) : _options(std::move(options)) {
        _session.onInfrared = [this](uint8_t byte) {
            if (_options.irLog) std::fprintf(stderr, "IR: %02x\n", byte);
#ifndef __EMSCRIPTEN__
            if (_ir) {
                auto &uart = _session.machine().dragonBall();
                _ir->send(byte, uart.uartBaudRate(1), uart.uartIrda(1));
            }
#else
            if (_webIr) {
                // web/infrared.js passes it on to the other tabs (BroadcastChannel).
                auto &uart = _session.machine().dragonBall();
                EM_ASM({ if (typeof window !== 'undefined' && window.matneoInfrared) window.matneoInfrared($0, $1, $2); },
                       byte, static_cast<int>(std::lround(uart.uartBaudRate(1))), uart.uartIrda(1) ? 1 : 0);
            }
#endif
        };
#ifndef __EMSCRIPTEN__
        if (!_options.irSocket.empty()) {
            _ir = std::make_unique<IrSocket>(_options.irSocket);
            std::fprintf(stderr, "matneo: IR socket %s (%s)\n", _options.irSocket.c_str(),
                         _ir->listening() ? "listening" : "connected");
        }
#endif
        _session.onLog = [](const std::string &text) { std::fprintf(stderr, "%s\n", text.c_str()); };
        _usbHost = std::make_unique<UsbHost>(_session.usbChip(), [this](double seconds) { usbAdvance(seconds); });
        loadMachine();
        if (_options.printer) togglePrinter();
        createWindow();
        _lastCounter = SDL_GetPerformanceCounter();
    }

    ~App() {
        if (_session.printer() && _session.printer()->received().size() > _printSaved) savePrintJob();
        save();
    }
    App(const App &) = delete;
    App &operator=(const App &) = delete;

    bool running() const { return _running; }

    // Saves now if anything changed (the web page calls this when it is hidden).
    void saveIfChanged() {
        if (stateChanged()) save();
    }

    // One displayed frame: events, emulation for the elapsed time, drawing,
    // autosave. Returns false when the program should end.
    bool frame() {
        handleEvents();
        releasePendingKeys();
        const uint64_t now = SDL_GetPerformanceCounter();
        const double elapsed = static_cast<double>(now - _lastCounter) / static_cast<double>(SDL_GetPerformanceFrequency());
        _lastCounter = now;
        // Headless frame counting uses a fixed 1/60 s so tests are reproducible.
        runScript();
        // A saved state's missing applets go in over USB once the OS is up.
        if (!_startUpInstalls.empty() && _uptime >= startUpInstallDelay) startUpUsbInstall();
        runFor(_options.frames >= 0 ? 1.0 / 60 : std::clamp(elapsed, 0.0, maxFrameSeconds));
        _scriptTime += 1.0 / 60;
        _uptime += _options.frames >= 0 ? 1.0 / 60 : std::clamp(elapsed, 0.0, maxFrameSeconds);
        updateReady();
        if (_keysSinceSave && _uptime - _lastKey >= typingPauseSeconds && _uptime - _lastSave >= minimumSaveInterval) {
            _keysSinceSave = false;
            if (stateChanged()) save();
        }
        draw();
        _sinceSave += _options.frames >= 0 ? 1.0 / 60 : elapsed;
        if (_sinceSave >= autosaveSeconds) {
            _sinceSave = 0;
            if (stateChanged()) save();
        }
        if (_options.frames >= 0 && ++_frameCount >= _options.frames) _running = false;
        return _running;
    }

#ifdef __EMSCRIPTEN__
    // ---- The web page's controls (web/app.js, docs/web.md) ----

    // A key from the on-screen keyboard (HID usage).
    void webKey(int usage, bool down) { neoKey(usage, down); }

    // A host command by its Ctrl+Shift letter (R, S, U, E, A, L, P, Q).
    void webCommand(char letter) {
        const auto code = static_cast<SDL_Scancode>(SDL_SCANCODE_A + (std::toupper(static_cast<unsigned char>(letter)) - 'A'));
        if (code >= SDL_SCANCODE_A && code <= SDL_SCANCODE_Z && isHostKey(code)) hostCommand(code);
    }

    // Imports the UTF-8 text file at `path` into AlphaWord file `index` over USB.
    void webImport(int index, const std::string &path) {
        _options.imports = {{index, path}};
        hostCommand(SDL_SCANCODE_I);
        _options.imports.clear();
    }

    // Installs the applet at `path` over USB (removing an older one with its ID).
    void webInstall(const std::string &path) {
        if (_usbBusy) return;
        std::optional<firmware::AppletInfo> info;
        try {
            info = firmware::parseApplet(firmware::readFile(path));
        } catch (const std::exception &e) {
            std::fprintf(stderr, "matneo: cannot read %s: %s\n", path.c_str(), e.what());
            return;
        }
        if (!info) {
            std::fprintf(stderr, "matneo: %s is not a SmartApplet\n", path.c_str());
            return;
        }
        // Installed already (same ID, not removed): remove that one first.
        const auto data = _session.flash().data();
        bool installed = false;
        const auto image = FlashImage::fromData({data.begin(), data.end()});
        for (const auto &present : image.applets()) {
            installed = installed || (present.appletId == info->appletId &&
                                      data[present.address - firmware::flashBase + 0x10] == 0xff);
        }
        _startUpInstalls = {{path, installed}};
        startUpUsbInstall();
    }

    // Infrared to the other tabs on (bytes go to window.matneoInfrared, the
    // emulation runs in 1 ms slices) or off (received bytes are dropped).
    void webIrEnable(bool on) {
        _webIr = on;
        if (!on) _webIrReceiver = IrReceiver{};
    }

    // A byte from another tab's UART 2, delivered at its baud rate in runFor.
    void webIrReceive(uint8_t byte, int baud, bool irda) {
        if (_webIr) _webIrReceiver.push(byte, baud, irda);
    }

    // ---- Raw USB bridge (test/web/fake_webusb.js, docs/web.md) ----
    // The page's WebUSB code talks to the emulated Neo as to a real one: a fake
    // navigator.usb forwards each call here. Every call runs the Neo (in
    // emulated time) until the transfer is done, as UsbHost does natively.

    // Plugs the cable in (or, after the switch to direct mode, waits for the
    // Neo to come back) and enumerates it: the product ID (0xBD04 keyboard,
    // 0xBD01 direct mode), or 0 when the Neo does not connect.
    int webUsbBridgePlug() {
        if (_usbBusy) return 0;
        _usbBusy = true;
        _bridgeDevice.reset();
        try {
            bool connected;
            if (_bridgeSwitching) {
                // The Neo drops off the bus and comes back in direct mode (about 2.6 s).
                connected = _usbHost->waitForDisconnect(6) && _usbHost->waitForConnect(6);
            } else {
                saveSendText();
                setCable(false);
                usbAdvance(1.0); // the OS polls the cable pins; give it time to see the unplug
                setCable(true);
                connected = _usbHost->waitForFreshConnect(5);
            }
            _bridgeSwitching = false;
            _bridge = true;
            if (connected) _bridgeDevice = _usbHost->enumerate();
        } catch (const UsbCancelled &) {
        } catch (const std::exception &e) {
            std::fprintf(stderr, "matneo: USB bridge: %s\n", e.what());
        }
        _usbBusy = false;
        return _bridgeDevice ? _bridgeDevice->product : 0;
    }

    // The enumerated device as JSON: vendor, product, interface class and the
    // endpoints of interface 0 ({address, attributes, maxPacket}).
    std::string webUsbBridgeInfo() {
        if (!_bridgeDevice) return "null";
        const auto &d = *_bridgeDevice;
        std::string json = "{\"vendor\":" + std::to_string(d.vendor) + ",\"product\":" + std::to_string(d.product) +
                           ",\"interfaceClass\":" + std::to_string(d.interfaceClass) + ",\"endpoints\":[";
        for (size_t i = 0; i < d.endpoints.size(); ++i) {
            const auto &e = d.endpoints[i];
            json += (i ? "," : "") + std::string{"{\"address\":"} + std::to_string(e.address) +
                    ",\"attributes\":" + std::to_string(e.attributes) + ",\"maxPacket\":" + std::to_string(e.maxPacket) +
                    "}";
        }
        return json + "]}";
    }

    // A control transfer. OUT: `data` holds `length` bytes; IN: up to `length`
    // bytes are written to `data`. Returns the bytes moved, or -1 (STALL, timeout).
    int webUsbBridgeControl(int requestType, int request, int value, int index, uint8_t *data, int length) {
        if (!_bridge || _usbBusy || length < 0) return -1;
        const bool in = requestType & 0x80;
        std::optional<std::vector<uint8_t>> result;
        _usbBusy = true;
        try {
            result = _usbHost->control(static_cast<uint8_t>(requestType), static_cast<uint8_t>(request),
                                       static_cast<uint16_t>(value), static_cast<uint16_t>(index),
                                       static_cast<uint16_t>(length),
                                       in ? std::vector<uint8_t>{} : std::vector<uint8_t>(data, data + length));
        } catch (const UsbCancelled &) {
        } catch (const std::exception &e) {
            std::fprintf(stderr, "matneo: USB bridge: %s\n", e.what());
        }
        _usbBusy = false;
        if (!result) return -1;
        // The last of the five HID SET_REPORTs (E0..E4) switches the Neo to direct mode:
        // the next plug waits for it to leave and come back.
        if (requestType == 0x21 && request == 0x09 && length == 1 && data[0] == 0xe4) _bridgeSwitching = true;
        if (!in) return length;
        std::copy(result->begin(), result->end(), data);
        return static_cast<int>(result->size());
    }

    // The enumerated device's bulk endpoint (IN or OUT) and its packet size.
    std::optional<UsbDeviceInfo::Endpoint> bridgeEndpoint(bool in) const {
        if (!_bridgeDevice) return std::nullopt;
        for (const auto &e : _bridgeDevice->endpoints) {
            if ((e.attributes & 3) == 2 && e.maxPacket && ((e.address & 0x80) != 0) == in) return e;
        }
        return std::nullopt;
    }

    // Bulk OUT: `length` bytes in max-size packets. Returns `length`, or -1.
    int webUsbBridgeOut(const uint8_t *data, int length) {
        const auto endpoint = bridgeEndpoint(false);
        if (!_bridge || _usbBusy || !endpoint || length < 0) return -1;
        _usbBusy = true;
        bool ok = false;
        try {
            ok = _usbHost->bulkOut(endpoint->address & 0x0f, std::vector<uint8_t>(data, data + length),
                                   endpoint->maxPacket, 2.0);
        } catch (const UsbCancelled &) {
        } catch (const std::exception &e) {
            std::fprintf(stderr, "matneo: USB bridge: %s\n", e.what());
        }
        _usbBusy = false;
        return ok ? length : -1;
    }

    // Bulk IN: packets until a short one or `length` bytes, waiting up to
    // `timeoutMs` of emulated time for the first. Returns the byte count; -1
    // when nothing came.
    int webUsbBridgeIn(uint8_t *data, int length, int timeoutMs) {
        const auto endpoint = bridgeEndpoint(true);
        if (!_bridge || _usbBusy || !endpoint || length <= 0) return -1;
        _usbBusy = true;
        std::vector<uint8_t> result;
        try {
            result = _usbHost->bulkIn(endpoint->address & 0x0f, static_cast<size_t>(length), endpoint->maxPacket,
                                      std::max(timeoutMs, 1) / 1000.0);
        } catch (const UsbCancelled &) {
        } catch (const std::exception &e) {
            std::fprintf(stderr, "matneo: USB bridge: %s\n", e.what());
        }
        _usbBusy = false;
        if (result.empty()) return -1;
        std::copy(result.begin(), result.end(), data);
        return static_cast<int>(result.size());
    }

    void webUsbBridgeUnplug() {
        if (!_bridge) return;
        _bridge = false;
        _bridgeSwitching = false;
        _bridgeDevice.reset();
        setCable(false);
    }

    // The applets in the flash (not removed), as a JSON array of
    // {"id": "FF71", "name": "...", "version": "..."}.
    std::string webApplets() {
        const auto data = _session.flash().data();
        std::string json = "[";
        const auto image = FlashImage::fromData({data.begin(), data.end()});
        for (const auto &applet : image.applets()) {
            if (applet.appletId == 0 || data[applet.address - firmware::flashBase + 0x10] != 0xff) continue;
            std::string name;
            for (char c : applet.name) {
                if (c == '"' || c == '\\') name += '\\';
                if (static_cast<unsigned char>(c) >= 0x20 && static_cast<unsigned char>(c) < 0x7f) name += c;
            }
            char entry[160];
            std::snprintf(entry, sizeof entry, "%s{\"id\":\"%04X\",\"name\":\"%s\"}", json.size() > 1 ? "," : "",
                          applet.appletId, name.c_str());
            json += entry;
        }
        return json + "]";
    }

    // The page's status line, as JSON.
    std::string webStatus() {
        const auto &machine = _session.machine();
        char json[384];
        std::snprintf(json, sizeof json,
                      "{\"power\":%s,\"usb\":\"%s\",\"busy\":%s,\"printer\":%s,\"contrast\":%d,"
                      "\"seconds\":%.3f,\"cycles\":%llu,\"ir\":%s,\"irReceived\":%llu,\"irLost\":%llu,"
                      "\"ready\":%s}",
                      _session.poweredOff() ? "false" : "true",
                      _bridge ? "bridge" : _usbKeyboard ? "keyboard" : (_usbPlugged ? "plugged" : "unplugged"), _usbBusy ? "true" : "false",
                      _session.printer() ? "true" : "false", _session.lcd().volume(), _uptime,
                      static_cast<unsigned long long>(machine.cycles()), _webIr ? "true" : "false",
                      static_cast<unsigned long long>(_webIrReceiver.received()),
                      static_cast<unsigned long long>(_webIrReceiver.lost()), _ready ? "true" : "false");
        return json;
    }
#endif

private:
    // The --press/--type/--host test script (times in frames of 1/60 s).
    void runScript() {
        for (auto &event : _options.script) {
            if (event.time < 0) continue;
            if (!event.key.empty()) {
                const auto position = keymap::positionForName(event.key);
                if (position && _scriptTime >= event.time) _session.machine().setKey(position->row, position->column, true);
                if (position && _scriptTime >= event.time + 0.1) {
                    _session.machine().setKey(position->row, position->column, false);
                    event.time = -1;
                }
            } else if (_scriptTime >= event.time) {
                event.time = -1;
                hostCommand(event.host == 'U'   ? SDL_SCANCODE_U
                            : event.host == 'E' ? SDL_SCANCODE_E
                            : event.host == 'I' ? SDL_SCANCODE_I
                            : event.host == 'A' ? SDL_SCANCODE_A
                            : event.host == 'S' ? SDL_SCANCODE_S
                            : event.host == 'R' ? SDL_SCANCODE_R
                            : event.host == 'L' ? SDL_SCANCODE_L
                                                : SDL_SCANCODE_UNKNOWN);
            }
        }
    }

    void runFor(double seconds) {
        bool sliced = _usbKeyboard;
#ifndef __EMSCRIPTEN__
        sliced = sliced || _ir;
#else
        sliced = sliced || _webIr || _bridge;
#endif
        if (!sliced) {
            _session.run(seconds);
            // A print job is saved once the printer has had no data for 2 s.
            if (_session.printer()) pollPrinter(seconds);
            return;
        }
        // Small slices: bytes from another matneo arrive spread out at their
        // baud rate, and the USB host polls the keyboard endpoint once per frame
        // of the bus (1 ms), as a PC does.
        constexpr double slice = 0.001;
        for (double done = 0; done < seconds; done += slice) {
            const double step = std::min(slice, seconds - done);
#ifndef __EMSCRIPTEN__
            if (_ir) _ir->poll(_session.machine().dragonBall(), step);
#else
            if (_webIr) _webIrReceiver.deliver(_session.machine().dragonBall(), step);
            if (_bridge && _session.usbChip().connected()) {
                // Between the page's transfers the bus stays alive: a start-of-frame every millisecond.
                _session.usbChip().startOfFrame();
                _session.updateUsbInterrupt();
            }
#endif
            if (_usbKeyboard) pollKeyboardReports(step);
            if (_session.printer()) pollPrinter(step);
            _session.run(step);
        }
    }

    // ---- USB (docs/usb.md, docs/usb-transfer.md) ----

    // Keyboard mode: collect what the Neo types (Send) and save it once the
    // Neo has been quiet for two seconds.
    void pollKeyboardReports(double step) {
        const size_t before = _sendCapture.text().size();
        _session.usbChip().startOfFrame(); // a host sends one every millisecond
        if (const auto report = _usbHost->tryIn(2)) _sendCapture.feed(*report);
        _session.updateUsbInterrupt();
        if (_sendCapture.text().size() != before) {
            _sendQuiet = 0;
        } else {
            _sendQuiet += step;
        }
        if (!_sendCapture.text().empty() && _sendQuiet > 2.0) saveSendText();
    }

    // The virtual printer: save a print job once no data came for two seconds.
    void pollPrinter(double step) {
        const size_t size = _session.printer()->received().size();
        if (size != _printSaved + _printPending) {
            _printPending = size - _printSaved;
            _printQuiet = 0;
            return;
        }
        _printQuiet += step;
        if (_printPending && _printQuiet > 2.0) savePrintJob();
    }

    void savePrintJob() {
        const auto &all = _session.printer()->received();
        std::vector<uint8_t> job(all.size() - std::min(_printSaved, all.size()));
        std::copy(all.end() - static_cast<long>(job.size()), all.end(), job.begin());
        _printSaved = all.size();
        _printPending = 0;
        if (job.empty()) return;
        const std::string base = "matneo-print-" + timestamp();
        std::ofstream{base + ".prn", std::ios::binary}.write(reinterpret_cast<const char *>(job.data()),
                                                             static_cast<std::streamsize>(job.size()));
        std::ofstream{base + ".txt", std::ios::binary} << printableText(job);
        std::fprintf(stderr, "matneo: the Neo printed %zu bytes, saved as %s.txt (and .prn)\n", job.size(), base.c_str());
#ifdef __EMSCRIPTEN__
        EM_ASM({ matneoFile(UTF8ToString($0), 'text/plain', 'print'); }, (base + ".txt").c_str());
#endif
    }

    void togglePrinter() {
        const bool plug = !_session.printer();
        if (!plug && _printPending) savePrintJob();
        _session.setPrinter(plug);
        _printSaved = _printPending = 0;
        _printQuiet = 0;
        std::fprintf(stderr, plug ? "matneo: printer plugged in; press Print (F9) on the Neo\n"
                                  : "matneo: printer unplugged\n");
    }

    void saveSendText() {
        const std::string text = _sendCapture.take();
        if (text.empty()) return;
        const std::string name = "matneo-send-" + timestamp() + ".txt";
        std::ofstream{name, std::ios::binary} << text;
        std::fprintf(stderr, "matneo: the Neo sent %zu characters, saved as %s\n", text.size(), name.c_str());
#ifdef __EMSCRIPTEN__
        EM_ASM({ matneoFile(UTF8ToString($0), 'text/plain', 'send'); }, name.c_str());
#endif
    }

    // The host model's clock during a USB transfer: runs the Neo and, about 60
    // times a second of real time, handles window events and redraws, so the
    // window stays alive while NeoProtocol waits for answers.
    void usbAdvance(double seconds) {
        _session.updateUsbInterrupt();
        _session.run(seconds);
        _session.updateUsbInterrupt();
        if (!_usbBusy) return;
        const uint64_t now = SDL_GetPerformanceCounter();
        if (static_cast<double>(now - _lastUiCounter) < static_cast<double>(SDL_GetPerformanceFrequency()) / 60) return;
        _lastUiCounter = now;
        handleEvents();
        draw(false);
        if (_running) return;
        if (!_usbWritesFlash) throw UsbCancelled{};
        if (!_quitNoticed) {
            std::fprintf(stderr, "matneo: finishing the USB transfer before quitting (it writes the Neo's flash)\n");
            _quitNoticed = true;
        }
    }

    void setCable(bool plugged) {
        _session.setUsbCable(plugged);
        _usbPlugged = plugged;
        if (!plugged) _usbKeyboard = false;
    }

    void toggleCable() {
        if (_usbPlugged) {
            saveSendText();
            setCable(false);
            std::fprintf(stderr, "matneo: USB cable unplugged\n");
            return;
        }
        _usbBusy = true;
        _usbWritesFlash = false;
        try {
            setCable(true);
            if (_usbHost->waitForFreshConnect(5) && _usbHost->enumerate()) {
                _usbKeyboard = true;
                _sendQuiet = 0;
                std::fprintf(stderr, "matneo: USB cable plugged in (keyboard mode); the Neo's Send key text is saved "
                                     "as matneo-send-*.txt\n");
            } else {
                std::fprintf(stderr, "matneo: USB: the Neo did not connect (is it in an applet that allows USB?)\n");
            }
        } catch (const UsbCancelled &) {
        }
        endUsbJob();
    }

    // A whole NEO Manager style session: plug in, direct mode, `work`, restart, unplug.
    // A session that writes the Neo's flash or files (`writesFlash`) is not
    // cancelled by closing the window; if it fails half way, the state file is
    // not written again, so the last good one is kept.
    void directModeSession(const char *what, const std::function<void(NeoProtocol &)> &work,
                           bool writesFlash = false) {
        _usbBusy = true;
        _usbWritesFlash = writesFlash;
        saveSendText();
        try {
            setCable(false);
            usbAdvance(1.0); // the OS polls the cable pins; give it time to see the unplug
            setCable(true);
            std::optional<UsbDeviceInfo> direct;
            if (!_usbHost->waitForFreshConnect(5)) {
                std::fprintf(stderr, "matneo: USB %s: the Neo did not connect\n", what);
            } else if (const auto keyboard = _usbHost->enumerate(); !keyboard) {
                std::fprintf(stderr, "matneo: USB %s: enumeration failed\n", what);
            } else if (direct = keyboard->product == usb::neoDirectProduct ? keyboard : usb::switchToDirectMode(*_usbHost);
                       !direct) {
                std::fprintf(stderr, "matneo: USB %s: the Neo did not switch to direct mode\n", what);
            }
            if (direct) {
                UsbNeoTransport transport{*_usbHost, *direct};
                NeoProtocol neo{transport};
                neo.hello();
                work(neo);
                neo.restart();
                expectRestart(usbRestartFallback);
                _usbHost->waitForConnect(3);
            }
        } catch (const UsbCancelled &) {
            setCable(false);
            endUsbJob();
            return;
        } catch (const std::exception &e) {
            std::fprintf(stderr, "matneo: USB %s failed: %s\n", what, e.what());
            if (writesFlash) {
                _keepLastState = true;
                std::fprintf(stderr, "matneo: the Neo's flash or files may be half written; the state file %s is "
                                     "not updated any more in this run (the last saved state is kept)\n",
                             _options.statePath.string().c_str());
            }
        }
        setCable(false);
        endUsbJob();
    }

    // After a USB job: host commands that came in meanwhile (reset, power).
    void endUsbJob() {
        _usbBusy = false;
        _usbWritesFlash = false;
        const auto pending = std::move(_pendingHostCommands);
        _pendingHostCommands.clear();
        for (const auto code : pending) hostCommand(code);
    }

    void exportFiles() {
        directModeSession("export", [this](NeoProtocol &neo) {
            auto files = usb::readTextFiles(neo, neo::appletAlphaWord);
            const auto edit = usb::readTextFiles(neo, usb::appletMatneoEdit);
            files.insert(files.end(), edit.begin(), edit.end());
#ifdef __EMSCRIPTEN__
            // One download with every file, separated by headers.
            std::string all;
            for (const auto &file : files) all += "===== " + usb::exportFileName(file) + " =====\n" + file.text + "\n";
            const std::string name = "matneo-export-" + timestamp() + ".txt";
            std::ofstream{name, std::ios::binary} << all;
            EM_ASM({ matneoFile(UTF8ToString($0), 'text/plain', 'export'); }, name.c_str());
#else
            const auto dir = std::filesystem::path{_options.exportDir} / ("matneo-export-" + timestamp());
            std::filesystem::create_directories(dir);
            for (const auto &file : files) {
                std::ofstream{dir / usb::exportFileName(file), std::ios::binary} << file.text;
            }
            std::fprintf(stderr, "matneo: exported %zu files to %s\n", files.size(), dir.string().c_str());
#endif
        });
    }

    void installAppletsOverUsb() {
        if (_options.usbInstalls.empty()) {
            std::fprintf(stderr, "matneo: nothing to install; start matneo with --usb-install FILE.os3kapp\n");
            return;
        }
        directModeSession("install", [this](NeoProtocol &neo) {
            for (const auto &path : _options.usbInstalls) {
                const auto image = firmware::readFile(path);
                neo.reset();
                neo.switchApplet(neo::appletSystem);
                neo.installApplet(image);
                std::fprintf(stderr, "matneo: installed %s over USB; it is in the Applets menu now\n", path.c_str());
            }
        }, true);
    }

    void importFiles() {
        if (_options.imports.empty()) {
            std::fprintf(stderr, "matneo: nothing to import; start matneo with --import-file N=FILE\n");
            return;
        }
        directModeSession("import", [this](NeoProtocol &neo) {
            for (const auto &[index, path] : _options.imports) {
                const auto bytes = firmware::readFile(path);
                usb::writeTextFile(neo, neo::appletAlphaWord, index, std::string(bytes.begin(), bytes.end()));
                std::fprintf(stderr, "matneo: imported %s into AlphaWord file %d\n", path.c_str(), index);
            }
        }, true);
    }

    void loadMachine() {
        _stateLoaded = !_options.noState && !_options.fresh && _session.loadState(_options.statePath);
        if (_stateLoaded) {
            std::fprintf(stderr, "matneo: state loaded from %s\n", _options.statePath.string().c_str());
        } else {
            FlashImage image;
            const std::string source = _options.firmwareDir.empty() ? _options.dumpDir : _options.firmwareDir;
            try {
                image = _options.firmwareDir.empty() ? FlashImage::fromBackup(_options.dumpDir)
                                                     : flashFromDirectory(_options.firmwareDir);
            } catch (const std::exception &e) {
                std::string hint;
#ifndef __EMSCRIPTEN__
                const auto folder = defaultFirmwareDir();
                hint = "\n\nThe firmware is not part of matneo. Copy smallos3kneorom.os3kos, os3kneorom.os3kos and "
                       "the .os3kapp applets (AlphaWord Plus at least) from NEO Manager into " +
                       (folder.empty() ? std::string{"a folder"} : folder.string()) +
                       ", or start matneo with --firmware DIR (a folder with these files) or --dump DIR.";
#endif
                throw FirmwareMissing(std::string{"cannot load the firmware: "} + e.what() + hint);
            }
            _session.loadFlash(image.data());
            std::fprintf(stderr, "matneo: firmware loaded from %s (%zu applets)\n", source.c_str(),
                         image.applets().size());
        }
        installApplets();
        _session.reset();
        rememberSavedRam();
        // A fresh flash cold-starts into the battery question, which takes keys at once.
        if (_stateLoaded) expectRestart(warmStartFallback);
    }

    // The OS is (re)starting: not ready for keys until it sends the focused applet an IDLE
    // message, or `fallback` seconds have passed.
    void expectRestart(double fallback) {
        _ready = false;
        _readyDeadline = _uptime + fallback;
        const auto data = _session.flash().data();
        const size_t offset = idleCallSite - firmware::flashBase;
        if (offset + sizeof idleCallBytes <= data.size() &&
            std::equal(std::begin(idleCallBytes), std::end(idleCallBytes), data.begin() + static_cast<long>(offset))) {
            _session.machine().watchPc(idleReturn);
        }
    }

    void updateReady() {
        if (_ready) return;
        if (_session.machine().watchHit() || _uptime >= _readyDeadline) {
            _ready = true;
            _session.machine().unwatchPc();
        }
    }

    // Our own applets (and --applet files). On a fresh flash they are appended
    // directly: the OS registers every applet in the chain at its cold start.
    // With a saved state the OS is already running, so missing or changed
    // applets are installed through the emulated USB cable once it has started,
    // as NEO Manager would (see startUpUsbInstall).
    void installApplets() {
        std::vector<std::string> paths = _options.applets;
#ifdef MATNEO_OWN_APPLETS
        if (_options.ownApplets) {
            // The build's copies, or the installed ones (BIN/../share/matneo/applets).
            for (const char *path : {MATNEO_OWN_APPLETS}) {
                std::error_code error;
                if (std::filesystem::exists(path, error)) {
                    paths.emplace_back(path);
                    continue;
                }
                const auto dir = installedAppletDir();
                const auto installed = dir / std::filesystem::path{path}.filename();
                if (!dir.empty() && std::filesystem::exists(installed, error)) paths.push_back(installed.string());
            }
        }
#endif
        if (_options.extraFonts) {
            std::vector<std::string> skipped;
            for (const auto &path : firmware::extraFontFiles(_options.dumpDir, &skipped)) paths.push_back(path.string());
            for (const auto &line : skipped) std::fprintf(stderr, "matneo: extra fonts: skipped %s\n", line.c_str());
        }
        if (paths.empty()) return;
        const auto data = _session.flash().data();
        auto image = FlashImage::fromData({data.begin(), data.end()});
        bool changed = false;
        for (const auto &path : paths) {
            const bool explicitApplet =
                std::find(_options.applets.begin(), _options.applets.end(), path) != _options.applets.end();
            try {
                const auto applet = firmware::readFile(path);
                const auto info = firmware::parseApplet(applet);
                if (!info) throw std::runtime_error("not a SmartApplet image");
                // The installed copy: same ID and not removed (flags marker $FF).
                std::optional<firmware::AppletInfo> installed;
                for (const auto &present : image.applets()) {
                    if (present.appletId == info->appletId && data[present.address - firmware::flashBase + 0x10] == 0xff) {
                        installed = present;
                    }
                }
                if (installed) {
                    const auto begin = data.begin() + (installed->address - firmware::flashBase);
                    if (installed->romSize == applet.size() && std::equal(applet.begin(), applet.end(), begin)) continue;
                }
                if (!_stateLoaded) {
                    if (installed) continue; // a fresh flash never has ours; leave others alone
                    image.addApplet(applet);
                    changed = true;
                    std::fprintf(stderr, "matneo: installed %s (%s)\n", info->name.c_str(), path.c_str());
                } else {
                    _startUpInstalls.push_back({path, installed.has_value()});
                    std::fprintf(stderr, "matneo: %s %s over USB once the Neo has started\n",
                                 installed ? "will update" : "will install", info->name.c_str());
                }
            } catch (const std::exception &e) {
                if (explicitApplet) std::fprintf(stderr, "matneo: cannot install %s: %s\n", path.c_str(), e.what());
            }
        }
        if (changed) _session.flash().load(0, image.data());
    }

    // Runs the pending installs of a saved state through the emulated USB cable
    // (remove the old version by ID first when an applet changed). Called from
    // frame() once the Neo has run for a few seconds.
    void startUpUsbInstall() {
        const auto installs = std::move(_startUpInstalls);
        _startUpInstalls.clear();
        directModeSession("install", [&](NeoProtocol &neo) {
            for (const auto &install : installs) {
                const auto image = firmware::readFile(install.path);
                const auto info = firmware::parseApplet(image);
                neo.reset();
                neo.switchApplet(neo::appletSystem);
                if (install.replace && info) neo.removeApplet(info->appletId);
                neo.reset();
                neo.switchApplet(neo::appletSystem);
                neo.installApplet(image);
                std::fprintf(stderr, "matneo: %s %s over USB; it is in the Applets menu now\n",
                             install.replace ? "updated" : "installed", info ? info->name.c_str() : install.path.c_str());
            }
        }, true);
    }

    void createWindow() {
        const int width = (lcdWidth + 2 * border) * _options.scale;
        const int height = (lcdHeight + 2 * border) * _options.scale;
        _window.reset(SDL_CreateWindow("matneo", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, width, height,
                                       SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI));
        if (!_window) throw std::runtime_error(SDL_GetError());
        _renderer.reset(SDL_CreateRenderer(_window.get(), -1, SDL_RENDERER_PRESENTVSYNC));
        if (!_renderer) _renderer.reset(SDL_CreateRenderer(_window.get(), -1, SDL_RENDERER_SOFTWARE));
        if (!_renderer) throw std::runtime_error(SDL_GetError());
        SDL_RendererInfo info{};
        SDL_GetRendererInfo(_renderer.get(), &info);
        _vsync = (info.flags & SDL_RENDERER_PRESENTVSYNC) != 0;
        _texture.reset(SDL_CreateTexture(_renderer.get(), SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING,
                                         lcdWidth, lcdHeight));
        if (!_texture) throw std::runtime_error(SDL_GetError());
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "nearest");
    }

    void handleEvents() {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            switch (event.type) {
            case SDL_QUIT:
                _running = false;
                break;
            case SDL_WINDOWEVENT:
                if (event.window.event == SDL_WINDOWEVENT_FOCUS_LOST) releaseAllKeys();
                break;
            case SDL_KEYDOWN:
            case SDL_KEYUP:
                handleKey(event.key);
                break;
            default:
                break;
            }
        }
    }

    void handleKey(const SDL_KeyboardEvent &key) {
        const bool down = key.type == SDL_KEYDOWN;
        const SDL_Scancode code = key.keysym.scancode;
        const bool hostCombo = (key.keysym.mod & KMOD_CTRL) && (key.keysym.mod & KMOD_SHIFT);
        if (hostCombo && isHostKey(code)) {
            if (down && !key.repeat) hostCommand(code);
            return;
        }
        if (key.repeat) return; // the Neo does its own key repeat
        neoKey(static_cast<int>(code), down);
    }

    // Keys reach the Neo through here. A release that comes sooner than
    // minimumKeyPress after its press (both in one frame: a tap on the web
    // page's keyboard, a key sent by a test driver) waits, so the OS's
    // keyboard scan still sees the key.
    void neoKey(int usage, bool down) {
        _lastKey = _uptime;
        _keysSinceSave = true;
        if (down) {
            _pendingReleases.erase(usage);
            if (_session.setKey(usage, true)) _held[usage] = _uptime;
            return;
        }
        const auto held = _held.find(usage);
        if (held == _held.end()) return;
        if (_uptime - held->second < minimumKeyPress) {
            _pendingReleases.insert(usage);
            return;
        }
        _session.setKey(usage, false);
        _held.erase(held);
    }

    void releasePendingKeys() {
        for (auto it = _pendingReleases.begin(); it != _pendingReleases.end();) {
            const auto held = _held.find(*it);
            if (held != _held.end() && _uptime - held->second < minimumKeyPress) {
                ++it;
                continue;
            }
            if (held != _held.end()) {
                _session.setKey(*it, false);
                _held.erase(held);
            }
            it = _pendingReleases.erase(it);
        }
    }

    static bool isHostKey(SDL_Scancode code) {
        return code == SDL_SCANCODE_R || code == SDL_SCANCODE_S || code == SDL_SCANCODE_F || code == SDL_SCANCODE_Q ||
               code == SDL_SCANCODE_P || code == SDL_SCANCODE_U || code == SDL_SCANCODE_E || code == SDL_SCANCODE_I ||
               code == SDL_SCANCODE_A || code == SDL_SCANCODE_L;
    }

    void hostCommand(SDL_Scancode code) {
        const bool usbCommand =
            code == SDL_SCANCODE_U || code == SDL_SCANCODE_E || code == SDL_SCANCODE_I || code == SDL_SCANCODE_A;
        if (usbCommand && _usbBusy) {
            std::fprintf(stderr, "matneo: a USB transfer is running\n");
            return;
        }
        if (_usbBusy && (code == SDL_SCANCODE_R || code == SDL_SCANCODE_P)) {
            // A reset or power change in the middle of a transfer could leave
            // the flash half programmed: do it when the transfer has ended.
            _pendingHostCommands.push_back(code);
            std::fprintf(stderr, "matneo: %s after the USB transfer\n", code == SDL_SCANCODE_R ? "reset" : "power key");
            return;
        }
        switch (code) {
        case SDL_SCANCODE_U:
            toggleCable();
            break;
        case SDL_SCANCODE_E:
            exportFiles();
            break;
        case SDL_SCANCODE_I:
            importFiles();
            break;
        case SDL_SCANCODE_A:
            installAppletsOverUsb();
            break;
        case SDL_SCANCODE_L:
            togglePrinter();
            break;
        case SDL_SCANCODE_R:
            releaseAllKeys();
            _session.reset();
            expectRestart(warmStartFallback);
            std::fprintf(stderr, "matneo: reset\n");
            break;
        case SDL_SCANCODE_S:
            screenshot();
            break;
        case SDL_SCANCODE_P: // the on/off key (also F13)
            _session.pressPowerKey();
            std::fprintf(stderr, "matneo: power %s\n", _session.poweredOff() ? "off" : "on");
            break;
        case SDL_SCANCODE_F: {
            const bool fullscreen = SDL_GetWindowFlags(_window.get()) & SDL_WINDOW_FULLSCREEN_DESKTOP;
            SDL_SetWindowFullscreen(_window.get(), fullscreen ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
            break;
        }
        case SDL_SCANCODE_Q:
#ifdef __EMSCRIPTEN__
            save(); // a web page cannot quit; Ctrl+Shift+Q only saves
#else
            _running = false;
#endif
            break;
        default:
            break;
        }
    }

    void releaseAllKeys() {
        for (const auto &[usage, since] : _held) _session.setKey(usage, false);
        _held.clear();
        _pendingReleases.clear();
    }

    void draw(bool pace = true) {
        const auto pixels = _session.lcd().pixels();
        // Contrast: the panel colours at the OS's volume, darker or lighter as
        // the LCD's electronic volume says (Lcd::darkGray/lightGray).
        const int volume = _session.lcd().volume();
        const uint32_t dark = panelColour(Lcd::darkGray(volume));
        const uint32_t light = panelColour(Lcd::lightGray(volume));
        void *target = nullptr;
        int pitch = 0;
        if (SDL_LockTexture(_texture.get(), nullptr, &target, &pitch) == 0) {
            for (int y = 0; y < lcdHeight; ++y) {
                auto *row = reinterpret_cast<uint32_t *>(static_cast<uint8_t *>(target) + y * pitch);
                for (int x = 0; x < lcdWidth; ++x) row[x] = pixels[y * lcdWidth + x] ? dark : light;
            }
            SDL_UnlockTexture(_texture.get());
        }

        int outputWidth = 0;
        int outputHeight = 0;
        SDL_GetRendererOutputSize(_renderer.get(), &outputWidth, &outputHeight);
        // Largest integer scale that fits with the border; fall back to 1.
        const int scale = std::max(1, std::min(outputWidth / (lcdWidth + 2 * border),
                                               outputHeight / (lcdHeight + 2 * border)));
        const SDL_Rect dest{(outputWidth - lcdWidth * scale) / 2, (outputHeight - lcdHeight * scale) / 2,
                            lcdWidth * scale, lcdHeight * scale};
        SDL_SetRenderDrawColor(_renderer.get(), (colourLight >> 16) & 0xff, (colourLight >> 8) & 0xff,
                               colourLight & 0xff, 0xff);
        SDL_RenderClear(_renderer.get());
        SDL_RenderCopy(_renderer.get(), _texture.get(), nullptr, &dest);
        SDL_RenderPresent(_renderer.get());
        if (pace && !_vsync && _options.frames < 0) SDL_Delay(16); // about 60 frames/s without vsync
    }

    void screenshot() {
        const auto pixels = _session.lcd().pixels();
        char name[64];
        const std::time_t now = std::time(nullptr);
        std::strftime(name, sizeof name, "matneo-%Y%m%d-%H%M%S.png", std::localtime(&now));
        try {
            constexpr unsigned scale = 3;
            const int volume = _session.lcd().volume();
            writeGrayPng(name, lcdWidth * scale, lcdHeight * scale,
                         lcdToGray(pixels.data(), lcdWidth, lcdHeight, scale, Lcd::darkGray(volume),
                                   Lcd::lightGray(volume)));
            std::fprintf(stderr, "matneo: screenshot %s\n", name);
#ifdef __EMSCRIPTEN__
            // Hand the PNG to the browser as a download, then drop the in-memory copy.
            EM_ASM({ matneoFile(UTF8ToString($0), 'image/png', 'screenshot'); }, name);
#endif
        } catch (const std::exception &e) {
            std::fprintf(stderr, "matneo: screenshot failed: %s\n", e.what());
        }
    }

    bool stateChanged() {
        return _session.flashChanged() || _session.machine().ram() != _savedRam;
    }

    void rememberSavedRam() { _savedRam = _session.machine().ram(); }

    void save() {
        if (_options.noState || _keepLastState) return;
        std::error_code error;
        std::filesystem::create_directories(_options.statePath.parent_path(), error);
        // Write a temporary file and rename it, so a crash never leaves half a state.
        auto temporary = _options.statePath;
        temporary += ".tmp";
        if (!_session.saveState(temporary)) {
            std::fprintf(stderr, "matneo: could not write %s\n", temporary.string().c_str());
            return;
        }
        std::filesystem::rename(temporary, _options.statePath, error);
        if (error) {
            std::fprintf(stderr, "matneo: could not save %s: %s\n", _options.statePath.string().c_str(),
                         error.message().c_str());
            return;
        }
        _session.flash().clearDirty();
        rememberSavedRam();
        _lastSave = _uptime;
        _keysSinceSave = false;
#ifdef __EMSCRIPTEN__
        // Write the in-memory IDBFS through to IndexedDB.
        EM_ASM(FS.syncfs(false, function(error) {
            if (error) console.error('matneo: saving to IndexedDB failed', error);
        }););
#endif
    }

    struct WindowDeleter {
        void operator()(SDL_Window *window) const { SDL_DestroyWindow(window); }
    };
    struct RendererDeleter {
        void operator()(SDL_Renderer *renderer) const { SDL_DestroyRenderer(renderer); }
    };
    struct TextureDeleter {
        void operator()(SDL_Texture *texture) const { SDL_DestroyTexture(texture); }
    };

    Options _options;
    EmulatorSession _session;
    std::unique_ptr<SDL_Window, WindowDeleter> _window;
    std::unique_ptr<SDL_Renderer, RendererDeleter> _renderer;
    std::unique_ptr<SDL_Texture, TextureDeleter> _texture;
    std::map<int, double> _held;   // Neo keys down (usage -> _uptime when pressed)
    std::set<int> _pendingReleases; // released, but held for minimumKeyPress first
    std::unique_ptr<UsbHost> _usbHost;
    usb::HidTextCapture _sendCapture;
    double _sendQuiet = 0;      // emulated seconds without new Send text
    size_t _printSaved = 0;     // printer bytes already saved
    size_t _printPending = 0;   // printer bytes of the current job
    double _printQuiet = 0;     // emulated seconds without new print data
    bool _usbPlugged = false;
    bool _usbKeyboard = false;  // plugged in and enumerated in keyboard mode
    bool _usbBusy = false;      // a blocking USB job runs (nested event handling)
    bool _usbWritesFlash = false; // ... and it writes the Neo's flash or files: not cancelled
    bool _quitNoticed = false;
    bool _keepLastState = false;  // a writing USB job failed: do not overwrite the state file
    std::vector<SDL_Scancode> _pendingHostCommands; // reset/power keys during a USB job
    uint64_t _lastUiCounter = 0;
    double _scriptTime = 0;
    double _uptime = 0; // emulated seconds since start
    struct StartUpInstall {
        std::string path;
        bool replace; // an older version with the same ID is installed
    };
    std::vector<StartUpInstall> _startUpInstalls;
    std::vector<uint8_t> _savedRam;
#ifndef __EMSCRIPTEN__
    std::unique_ptr<IrSocket> _ir;
#else
    bool _bridge = false;          // the raw USB bridge owns the cable (webUsbBridge*)
    bool _bridgeSwitching = false; // the Neo was told to switch to direct mode
    std::optional<UsbDeviceInfo> _bridgeDevice;
    bool _webIr = false;         // infrared to other tabs (web/infrared.js)
    IrReceiver _webIrReceiver;   // bytes from the other tabs, paced into UART 2
#endif
    uint64_t _lastCounter = 0;
    double _sinceSave = 0;
    double _lastKey = 0;          // _uptime of the last key event
    double _lastSave = -1e9;      // _uptime of the last save
    bool _keysSinceSave = false;
    bool _ready = true;           // the OS takes keys (see expectRestart)
    double _readyDeadline = 0;
    long _frameCount = 0;
    bool _stateLoaded = false;
    bool _running = true;
    bool _vsync = false;
};

#ifdef __EMSCRIPTEN__
App *webApp = nullptr;

void webFrame(void *app) {
    static_cast<App *>(app)->frame();
}
#endif

} // namespace

#ifdef __EMSCRIPTEN__
extern "C" EMSCRIPTEN_KEEPALIVE void matneo_save() {
    if (webApp) webApp->saveIfChanged();
}

extern "C" EMSCRIPTEN_KEEPALIVE void matneo_key(int usage, int down) {
    if (webApp) webApp->webKey(usage, down != 0);
}

extern "C" EMSCRIPTEN_KEEPALIVE void matneo_command(int letter) {
    if (webApp) webApp->webCommand(static_cast<char>(letter));
}

extern "C" EMSCRIPTEN_KEEPALIVE void matneo_import(int index, const char *path) {
    if (webApp && index >= 1 && index <= 8) webApp->webImport(index, path);
}

extern "C" EMSCRIPTEN_KEEPALIVE void matneo_install(const char *path) {
    if (webApp) webApp->webInstall(path);
}

// Infrared between browser tabs (web/infrared.js, docs/web.md).
extern "C" EMSCRIPTEN_KEEPALIVE void matneo_ir_enable(int on) {
    if (webApp) webApp->webIrEnable(on != 0);
}

extern "C" EMSCRIPTEN_KEEPALIVE void matneo_ir_receive(int byte, int baud, int irda) {
    if (webApp) webApp->webIrReceive(static_cast<uint8_t>(byte), baud, irda != 0);
}

// Raw USB bridge to the emulated Neo (test/web/fake_webusb.js, docs/web.md).
extern "C" EMSCRIPTEN_KEEPALIVE int matneo_usb_bridge_plug() {
    return webApp ? webApp->webUsbBridgePlug() : 0;
}

extern "C" EMSCRIPTEN_KEEPALIVE const char *matneo_usb_bridge_info() {
    static std::string info;
    info = webApp ? webApp->webUsbBridgeInfo() : std::string{"null"};
    return info.c_str();
}

extern "C" EMSCRIPTEN_KEEPALIVE int matneo_usb_bridge_control(int requestType, int request, int value, int index,
                                                              uint8_t *data, int length) {
    return webApp ? webApp->webUsbBridgeControl(requestType, request, value, index, data, length) : -1;
}

extern "C" EMSCRIPTEN_KEEPALIVE int matneo_usb_bridge_out(const uint8_t *data, int length) {
    return webApp ? webApp->webUsbBridgeOut(data, length) : -1;
}

extern "C" EMSCRIPTEN_KEEPALIVE int matneo_usb_bridge_in(uint8_t *data, int maxLength, int timeoutMs) {
    return webApp ? webApp->webUsbBridgeIn(data, maxLength, timeoutMs) : -1;
}

extern "C" EMSCRIPTEN_KEEPALIVE void matneo_usb_bridge_unplug() {
    if (webApp) webApp->webUsbBridgeUnplug();
}

extern "C" EMSCRIPTEN_KEEPALIVE const char *matneo_applets() {
    static std::string applets;
    applets = webApp ? webApp->webApplets() : std::string{"[]"};
    return applets.c_str();
}

extern "C" EMSCRIPTEN_KEEPALIVE const char *matneo_status() {
    static std::string status;
    status = webApp ? webApp->webStatus() : std::string{"{}"};
    return status.c_str();
}
#endif

int main(int argc, char **argv) {
    const auto options = parseOptions(argc, argv);
    if (!options) {
        usage();
        return 2;
    }
#ifdef __EMSCRIPTEN__
    // The page has mounted IDBFS at /neo and stored the firmware in /neo/firmware.
    // App and SDL live for the page's lifetime; the browser drives frame().
    try {
        static Sdl sdl;
        webApp = new App{*options};
        emscripten_set_main_loop_arg(webFrame, webApp, 0, false);
    } catch (const std::exception &e) {
        std::fprintf(stderr, "matneo: %s\n", e.what());
        return 1;
    }
    return 0;
#endif
    try {
        Sdl sdl;
        App app{*options};
        while (app.frame()) {
        }
    } catch (const FirmwareMissing &e) {
        std::fprintf(stderr, "matneo: %s\n", e.what());
        // Started from the desktop menu there is no terminal to read this in.
        if (options->frames < 0) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "matneo", e.what(), nullptr);
        return 77;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "matneo: %s\n", e.what());
        return 1;
    }
    return 0;
}
