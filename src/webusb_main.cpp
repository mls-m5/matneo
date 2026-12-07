// matneo-webusb: NEO Manager's jobs for a real Neo, from a web page over
// WebUSB (web/usb.html, web/neo-usb.js, docs/web-usb.md). The same protocol
// code as matneo-usb (NeoProtocol, neo_manager.h); only the transport differs.
// WebUSB is asynchronous, so the transfers are JavaScript promises that the
// C++ code awaits through JSPI (-sJSPI): each exported job returns a promise
// of a JSON string.
#include "firmware.h"
#include "neo_manager.h"
#include "neo_protocol.h"
#include "usb_transfer.h"

#include <emscripten/emscripten.h>

#include <cstdio>
#include <exception>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace matneo;
using namespace matneo::manager;

namespace {

// Bulk transfers through web/neo-usb.js (Module.neoUsb.send / receive).
EM_ASYNC_JS(int, webUsbSend, (const uint8_t *data, int length), {
    await Module.neoUsb.send(HEAPU8.slice(data, data + length));
    return length;
});

EM_ASYNC_JS(int, webUsbReceive, (uint8_t *data, int length, int timeoutMs), {
    const bytes = await Module.neoUsb.receive(length, timeoutMs);
    HEAPU8.set(bytes.subarray(0, length), data);
    return Math.min(bytes.length, length);
});

class WebUsbTransport final : public INeoTransport {
public:
    void send(std::span<const uint8_t> data) override {
        if (webUsbSend(data.data(), static_cast<int>(data.size())) < 0) throw NeoProtocolError{"USB write failed"};
    }
    std::vector<uint8_t> receive(size_t length, int timeoutMs) override {
        std::vector<uint8_t> data(length);
        const int received = webUsbReceive(data.data(), static_cast<int>(length), timeoutMs);
        data.resize(received > 0 ? static_cast<size_t>(received) : 0);
        return data;
    }
};

std::string jsonString(const std::string &text) {
    std::string out = "\"";
    for (unsigned char c : text) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += static_cast<char>(c);
        } else if (c == '\n') {
            out += "\\n";
        } else if (c == '\t') {
            out += "\\t";
        } else if (c < 0x20) {
            char escaped[8];
            std::snprintf(escaped, sizeof escaped, "\\u%04x", c);
            out += escaped;
        } else {
            out += static_cast<char>(c);
        }
    }
    return out + "\"";
}

std::string hex4(unsigned value) {
    char text[8];
    std::snprintf(text, sizeof text, "%04X", value & 0xffff);
    return text;
}

std::string appletJson(const Applet &applet) {
    return "{\"id\":\"" + hex4(applet.id) + "\",\"name\":" + jsonString(applet.name) + ",\"version\":\"" +
           std::to_string(applet.major) + "." + std::to_string(applet.minor) + "\",\"present\":" +
           (applet.present ? "true" : "false") + "}";
}

std::vector<uint8_t> readUpload(const char *path) {
    std::ifstream file{path, std::ios::binary};
    if (!file) throw NeoProtocolError{std::string{"cannot read "} + path};
    return {std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
}

// Runs one job with a fresh protocol session; any error becomes {"error": ...}.
template <typename Job> const char *runJob(Job job) {
    static std::string result;
    try {
        WebUsbTransport transport;
        NeoProtocol neo{transport};
        neo.hello();
        result = job(neo);
    } catch (const std::exception &e) {
        result = "{\"error\":" + jsonString(e.what()) + "}";
    }
    return result.c_str();
}

} // namespace

extern "C" {

// OS version and every applet header: {"os": "...", "applets": [...]}.
EMSCRIPTEN_KEEPALIVE const char *neo_web_info() {
    return runJob([](NeoProtocol &neo) {
        neo.reset();
        neo.switchApplet(neo::appletSystem);
        std::string json = "{\"os\":" + jsonString(neo.osVersion()) + ",\"applets\":[";
        bool first = true;
        for (const auto &applet : installedApplets(neo)) {
            json += (first ? "" : ",") + appletJson(applet);
            first = false;
        }
        return json + "]}";
    });
}

// Every file of `applet` as UTF-8 text: {"files": [{"index", "name", "text"}]}.
EMSCRIPTEN_KEEPALIVE const char *neo_web_read_files(int applet) {
    return runJob([applet](NeoProtocol &neo) {
        std::string json = "{\"files\":[";
        bool first = true;
        for (const auto &file : usb::readTextFiles(neo, static_cast<uint16_t>(applet))) {
            json += std::string{first ? "" : ","} + "{\"index\":" + std::to_string(file.index) +
                    ",\"name\":" + jsonString(file.name) + ",\"fileName\":" + jsonString(usb::exportFileName(file)) +
                    ",\"text\":" + jsonString(file.text) + "}";
            first = false;
        }
        return json + "]}";
    });
}

// Replaces file `index` of `applet` with the UTF-8 text in the file at `path`,
// then reads it back: {"ok": true} or an error.
EMSCRIPTEN_KEEPALIVE const char *neo_web_write_file(int applet, int index, const char *path) {
    const std::string uploaded = path;
    return runJob([applet, index, uploaded](NeoProtocol &neo) -> std::string {
        const auto bytes = readUpload(uploaded.c_str());
        const std::string text{bytes.begin(), bytes.end()};
        bool exists = false;
        for (const auto &file : listFiles(neo, static_cast<uint16_t>(applet))) exists = exists || file.index == index;
        if (!exists) throw NeoProtocolError{"file " + std::to_string(index) + " does not exist on the Neo"};
        usb::writeTextFile(neo, static_cast<uint16_t>(applet), index, text);
        const auto expected = neo::neoTextToUtf8(neo::utf8ToNeoText(text));
        for (const auto &file : usb::readTextFiles(neo, static_cast<uint16_t>(applet))) {
            if (file.index != index) continue;
            if (file.text != expected) throw NeoProtocolError{"the file was written, but reads back differently"};
            return "{\"ok\":true}";
        }
        throw NeoProtocolError{"the file was written, but cannot be read back"};
    });
}

// Checks the applet image at `path` without sending it:
// {"name", "id", "version", "size", "installed": {...} or null} or an error.
EMSCRIPTEN_KEEPALIVE const char *neo_web_check_applet(const char *path) {
    const std::string uploaded = path;
    return runJob([uploaded](NeoProtocol &neo) {
        const auto image = readUpload(uploaded.c_str());
        firmware::AppletInfo info;
        if (const auto problem = checkAppletImage(image, info); !problem.empty()) throw NeoProtocolError{problem};
        const auto installed = findPresent(installedApplets(neo), info.appletId);
        return "{\"name\":" + jsonString(info.name) + ",\"id\":\"" + hex4(info.appletId) + "\",\"version\":\"" +
               std::to_string(info.versionMajor) + "." + std::to_string(info.versionMinor) +
               "\",\"size\":" + std::to_string(image.size()) +
               ",\"installed\":" + (installed ? appletJson(*installed) : std::string{"null"}) + "}";
    });
}

// Installs the applet image at `path`; with `replace`, an installed applet
// with the same ID is removed first (its files may be lost).
EMSCRIPTEN_KEEPALIVE const char *neo_web_install_applet(const char *path, int replace) {
    const std::string uploaded = path;
    return runJob([uploaded, replace](NeoProtocol &neo) -> std::string {
        const auto image = readUpload(uploaded.c_str());
        firmware::AppletInfo info;
        if (const auto problem = checkAppletImage(image, info); !problem.empty()) throw NeoProtocolError{problem};
        const auto installed = findPresent(installedApplets(neo), info.appletId);
        if (installed && !replace) {
            throw NeoProtocolError{"an applet with ID " + hex4(info.appletId) + " is already installed (" +
                                   installed->name + ")"};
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
            throw NeoProtocolError{"the Neo accepted the applet, but does not list it"};
        }
        return "{\"ok\":true}";
    });
}

// Removes the applet with this ID (never the System).
EMSCRIPTEN_KEEPALIVE const char *neo_web_remove_applet(int id) {
    return runJob([id](NeoProtocol &neo) -> std::string {
        if (id == neo::appletSystem) throw NeoProtocolError{"the System (0000) cannot be removed"};
        if (!findPresent(installedApplets(neo), static_cast<uint16_t>(id))) {
            throw NeoProtocolError{"no applet with ID " + hex4(static_cast<unsigned>(id)) + " is installed"};
        }
        neo.reset();
        neo.switchApplet(neo::appletSystem);
        neo.removeApplet(static_cast<uint16_t>(id));
        if (findPresent(installedApplets(neo), static_cast<uint16_t>(id))) {
            throw NeoProtocolError{"the Neo still lists " + hex4(static_cast<unsigned>(id))};
        }
        return "{\"ok\":true}";
    });
}

// Back to keyboard mode (the Neo leaves direct mode and re-enumerates).
EMSCRIPTEN_KEEPALIVE const char *neo_web_restart() {
    return runJob([](NeoProtocol &neo) {
        // As matneo-usb: the restart command is only answered in the system applet.
        neo.reset();
        neo.switchApplet(neo::appletSystem);
        neo.restart();
        return std::string{"{\"ok\":true}"};
    });
}

} // extern "C"
