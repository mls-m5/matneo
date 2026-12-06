// matneo: the native SDL2 frontend. Shows the Neo's LCD in a window, passes
// the PC keyboard to the Neo and keeps the battery-backed RAM and the flash in
// a state file between runs. See docs/frontends.md.
//
//   matneo [--dump DIR] [--state FILE] [--fresh] [--scale N] [--frames N]
//
// The emulation itself is EmulatorSession; this file only does I/O. All work
// of one displayed frame is in App::frame(), so a web build can drive the same
// object from emscripten_set_main_loop_arg instead of the loop in main().

#include "emulator_session.h"
#include "firmware.h"
#include "png_writer.h"

#include <SDL.h>

#include <algorithm>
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

struct Options {
    std::string dumpDir = MATNEO_DUMP_DIR;
    std::filesystem::path statePath;
    bool fresh = false;   // ignore an existing state file
    bool noState = false; // neither load nor save a state file
    int scale = 3;
    long frames = -1; // >= 0: quit after this many frames (smoke tests)
};

void usage() {
    std::fputs(R"(usage: matneo [options]

  --dump DIR      backup directory with the firmware (default: )" MATNEO_DUMP_DIR R"()
  --state FILE    RAM and flash state (default: ~/.local/share/matneo/neo.state)
  --no-state      do not load or save a state file
  --fresh         start from the firmware files, ignore the state file
                  (it is overwritten on exit)
  --scale N       initial window scale (default 3)
  --frames N      quit after N frames (for tests, e.g. with SDL_VIDEODRIVER=dummy)

Host keys (never sent to the Neo):
  Ctrl+Shift+R  reset          Ctrl+Shift+S  screenshot (PNG in the current directory)
  Ctrl+Shift+F  fullscreen     Ctrl+Shift+Q  quit
)",
               stderr);
}

std::filesystem::path defaultStatePath() {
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
        _session.onInfrared = [](uint8_t byte) { std::fprintf(stderr, "IR: %02x\n", byte); };
        _session.onLog = [](const std::string &text) { std::fprintf(stderr, "%s\n", text.c_str()); };
        loadMachine();
        createWindow();
        _lastCounter = SDL_GetPerformanceCounter();
    }

    ~App() { save(); }
    App(const App &) = delete;
    App &operator=(const App &) = delete;

    bool running() const { return _running; }

    // One displayed frame: events, emulation for the elapsed time, drawing,
    // autosave. Returns false when the program should end.
    bool frame() {
        handleEvents();
        const uint64_t now = SDL_GetPerformanceCounter();
        const double elapsed = static_cast<double>(now - _lastCounter) / static_cast<double>(SDL_GetPerformanceFrequency());
        _lastCounter = now;
        // Headless frame counting uses a fixed 1/60 s so tests are reproducible.
        _session.run(_options.frames >= 0 ? 1.0 / 60 : std::clamp(elapsed, 0.0, maxFrameSeconds));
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
    void loadMachine() {
        if (!_options.noState && !_options.fresh && _session.loadState(_options.statePath)) {
            std::fprintf(stderr, "matneo: state loaded from %s\n", _options.statePath.string().c_str());
        } else {
            FlashImage image;
            try {
                image = FlashImage::fromBackup(_options.dumpDir);
            } catch (const std::exception &e) {
                throw FirmwareMissing(std::string{"cannot load the firmware: "} + e.what());
            }
            _session.loadFlash(image.data());
            std::fprintf(stderr, "matneo: firmware loaded from %s (%zu applets)\n", _options.dumpDir.c_str(),
                         image.applets().size());
        }
        _session.reset();
        rememberSavedRam();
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
        return code == SDL_SCANCODE_R || code == SDL_SCANCODE_S || code == SDL_SCANCODE_F || code == SDL_SCANCODE_Q;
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
        case SDL_SCANCODE_F: {
            const bool fullscreen = SDL_GetWindowFlags(_window.get()) & SDL_WINDOW_FULLSCREEN_DESKTOP;
            SDL_SetWindowFullscreen(_window.get(), fullscreen ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
            break;
        }
        case SDL_SCANCODE_Q:
            _running = false;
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
        void *target = nullptr;
        int pitch = 0;
        if (SDL_LockTexture(_texture.get(), nullptr, &target, &pitch) == 0) {
            for (int y = 0; y < lcdHeight; ++y) {
                auto *row = reinterpret_cast<uint32_t *>(static_cast<uint8_t *>(target) + y * pitch);
                for (int x = 0; x < lcdWidth; ++x) row[x] = pixels[y * lcdWidth + x] ? colourDark : colourLight;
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
            writeGrayPng(name, lcdWidth * scale, lcdHeight * scale, lcdToGray(pixels.data(), lcdWidth, lcdHeight, scale));
            std::fprintf(stderr, "matneo: screenshot %s\n", name);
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
    uint64_t _lastCounter = 0;
    double _sinceSave = 0;
    long _frameCount = 0;
    bool _running = true;
    bool _vsync = false;
};

} // namespace

int main(int argc, char **argv) {
    const auto options = parseOptions(argc, argv);
    if (!options) {
        usage();
        return 2;
    }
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
