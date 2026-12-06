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
#include "png_writer.h"
#ifndef __EMSCRIPTEN__
#include "ir_socket.h"
#endif

#include <SDL.h>

#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#endif

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <exception>
#include <filesystem>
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

constexpr int lcdWidth = Lcd::kWidth;
constexpr int lcdHeight = Lcd::kHeight;
constexpr double maxFrameSeconds = 0.1; // after a stall, do not try to catch up
constexpr double autosaveSeconds = 10;
constexpr int border = 8; // LCD pixels of background around the picture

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
    bool registerApplets = false; // make the OS register newly installed applets (clears files)
};

void usage() {
    std::fputs(R"(usage: matneo [options]

  --dump DIR      backup directory with the firmware (default: )" MATNEO_DUMP_DIR R"()
  --firmware DIR  directory with smallos3kneorom.os3kos, os3kneorom.os3kos and
                  any *.os3kapp applets (instead of --dump)
  --state FILE    RAM and flash state (default: ~/.local/share/matneo/neo.state)
  --no-state      do not load or save a state file
  --fresh         start from the firmware files, ignore the state file
                  (it is overwritten on exit)
  --scale N       initial window scale (default 3)
  --frames N      quit after N frames (for tests, e.g. with SDL_VIDEODRIVER=dummy)
  --ir-socket PATH  connect the IR port to another matneo using the same path
                  (the first one listens, the second connects; Linux)
  --ir-log        print the bytes sent on the IR port to stderr
  --applet FILE   install a SmartApplet (.os3kapp) if it is not in the flash yet;
                  may be repeated. Our own applets (matneo Edit...) are installed
                  this way by default; --no-own-applets leaves them out.
  --register-applets  with a saved state: make the OS register newly installed
                  applets at once (the applets' files are cleared)

Host keys (never sent to the Neo):
  Ctrl+Shift+R  reset          Ctrl+Shift+S  screenshot (PNG in the current directory)
  Ctrl+Shift+F  fullscreen     Ctrl+Shift+Q  quit
)",
               stderr);
}

std::filesystem::path defaultStatePath() {
#ifdef __EMSCRIPTEN__
    return "/neo/neo.state";
#endif
    if (const char *data = std::getenv("XDG_DATA_HOME"); data && *data) {
        return std::filesystem::path{data} / "matneo" / "neo.state";
    }
    if (const char *home = std::getenv("HOME"); home && *home) {
        return std::filesystem::path{home} / ".local" / "share" / "matneo" / "neo.state";
    }
    return "neo.state";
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
        } else if (arg == "--register-applets") {
            options.registerApplets = true;
        } else {
            return std::nullopt;
        }
    }
    if (options.statePath.empty()) options.statePath = defaultStatePath();
    return options;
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
        loadMachine();
        createWindow();
        _lastCounter = SDL_GetPerformanceCounter();
    }

    ~App() { save(); }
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
        const uint64_t now = SDL_GetPerformanceCounter();
        const double elapsed = static_cast<double>(now - _lastCounter) / static_cast<double>(SDL_GetPerformanceFrequency());
        _lastCounter = now;
        // Headless frame counting uses a fixed 1/60 s so tests are reproducible.
        runFor(_options.frames >= 0 ? 1.0 / 60 : std::clamp(elapsed, 0.0, maxFrameSeconds));
        draw();
        _sinceSave += _options.frames >= 0 ? 1.0 / 60 : elapsed;
        if (_sinceSave >= autosaveSeconds) {
            _sinceSave = 0;
            if (stateChanged()) save();
        }
        if (_options.frames >= 0 && ++_frameCount >= _options.frames) _running = false;
        return _running;
    }

private:
    void runFor(double seconds) {
#ifndef __EMSCRIPTEN__
        if (_ir) {
            // Small slices, so bytes from the other matneo arrive spread out at
            // their baud rate instead of in one burst per frame.
            constexpr double slice = 0.001;
            for (double done = 0; done < seconds; done += slice) {
                const double step = std::min(slice, seconds - done);
                _ir->poll(_session.machine().dragonBall(), step);
                _session.run(step);
            }
            return;
        }
#endif
        _session.run(seconds);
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
                throw FirmwareMissing(std::string{"cannot load the firmware: "} + e.what());
            }
            _session.loadFlash(image.data());
            std::fprintf(stderr, "matneo: firmware loaded from %s (%zu applets)\n", source.c_str(),
                         image.applets().size());
        }
        installApplets();
        _session.reset();
        rememberSavedRam();
    }

    // Appends applets that are not in the flash yet (by applet ID). The OS
    // registers them at the next reset.
    void installApplets() {
        std::vector<std::string> paths = _options.applets;
#ifdef MATNEO_OWN_APPLETS
        if (_options.ownApplets) {
            for (const char *path : {MATNEO_OWN_APPLETS}) paths.emplace_back(path);
        }
#endif
        if (paths.empty()) return;
        const auto data = _session.flash().data();
        auto image = FlashImage::fromData({data.begin(), data.end()});
        bool changed = false;
        for (const auto &path : paths) {
            try {
                const auto applet = firmware::readFile(path);
                const auto info = firmware::parseApplet(applet);
                if (!info || image.hasApplet(info->appletId)) continue;
                image.addApplet(applet);
                changed = true;
                std::fprintf(stderr, "matneo: installed %s (%s)\n", info->name.c_str(), path.c_str());
            } catch (const std::exception &e) {
                if (std::find(_options.applets.begin(), _options.applets.end(), path) != _options.applets.end()) {
                    std::fprintf(stderr, "matneo: cannot install %s: %s\n", path.c_str(), e.what());
                }
            }
        }
        if (!changed) return;
        _session.flash().load(0, image.data());
        if (!_stateLoaded) return;
        if (_options.registerApplets) {
            // OS 3.14 rebuilds its applet tables at boot when RAM $414 holds
            // $BDDF (checked at $41707A). That also re-creates the applets'
            // files, so their texts are lost.
            auto &ram = _session.machine().ram();
            ram[0x414] = 0xbd;
            ram[0x415] = 0xdf;
            std::fprintf(stderr, "matneo: the OS re-registers all applets now (their files are cleared)\n");
        }
        else {
            std::fprintf(stderr, "matneo: new applets appear after a cold start of the OS: run once with\n"
                                 "        --register-applets (clears the applets' files) or --fresh (clears the RAM)\n");
        }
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
        if (_session.setKey(static_cast<int>(code), down)) {
            if (down) {
                _held.insert(code);
            } else {
                _held.erase(code);
            }
        }
    }

    static bool isHostKey(SDL_Scancode code) {
        return code == SDL_SCANCODE_R || code == SDL_SCANCODE_S || code == SDL_SCANCODE_F || code == SDL_SCANCODE_Q ||
               code == SDL_SCANCODE_P;
    }

    void hostCommand(SDL_Scancode code) {
        switch (code) {
        case SDL_SCANCODE_R:
            releaseAllKeys();
            _session.reset();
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
        for (const auto code : _held) _session.setKey(static_cast<int>(code), false);
        _held.clear();
    }

    void draw() {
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
        if (!_vsync && _options.frames < 0) SDL_Delay(16); // about 60 frames/s without vsync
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
            EM_ASM({ matneoDownload(UTF8ToString($0)); }, name);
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
        if (_options.noState) return;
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
    std::set<SDL_Scancode> _held;
    std::vector<uint8_t> _savedRam;
#ifndef __EMSCRIPTEN__
    std::unique_ptr<IrSocket> _ir;
#endif
    uint64_t _lastCounter = 0;
    double _sinceSave = 0;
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
        return 77;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "matneo: %s\n", e.what());
        return 1;
    }
    return 0;
}
