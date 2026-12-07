#include "usbfs_transport.h"

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fcntl.h>
#include <fstream>
#include <linux/usbdevice_fs.h>
#include <optional>
#include <vector>
#include <sys/ioctl.h>
#include <thread>
#include <unistd.h>

namespace matneo {

namespace {

constexpr unsigned vendorId = 0x081e;
constexpr unsigned keyboardProductId = 0xbd04;
constexpr unsigned directProductId = 0xbd01;

unsigned readHexFile(const std::filesystem::path &path) {
    std::ifstream file{path};
    unsigned value = 0;
    file >> std::hex >> value;
    return value;
}

unsigned readDecimalFile(const std::filesystem::path &path) {
    std::ifstream file{path};
    unsigned value = 0;
    file >> value;
    return value;
}

// /dev/bus/usb paths of the Neos with this product ID (0 = any).
std::vector<std::string> findDevices(unsigned productId) {
    std::vector<std::string> paths;
    std::error_code error;
    for (const auto &entry : std::filesystem::directory_iterator{"/sys/bus/usb/devices", error}) {
        const auto dir = entry.path();
        if (!std::filesystem::exists(dir / "idVendor")) continue;
        if (readHexFile(dir / "idVendor") != vendorId) continue;
        if (productId && readHexFile(dir / "idProduct") != productId) continue;
        char path[64];
        std::snprintf(path, sizeof path, "/dev/bus/usb/%03u/%03u", readDecimalFile(dir / "busnum"),
                      readDecimalFile(dir / "devnum"));
        paths.emplace_back(path);
    }
    return paths;
}

std::optional<std::string> findDevice(unsigned productId) {
    auto paths = findDevices(productId);
    if (paths.empty()) return std::nullopt;
    return paths.front();
}

const std::string udevRuleFile = "/etc/udev/rules.d/50-alphasmart.rules";

const char *const udevHelp =
    "Run tools/install_udev_rule.sh (from the matneo source folder), or by hand:\n"
    "add a udev rule for both of the Neo's identities (keyboard mode BD04, direct mode BD01),\n"
    "for example /etc/udev/rules.d/50-alphasmart.rules with\n"
    "  SUBSYSTEMS==\"usb\", ATTRS{idVendor}==\"081e\", ATTRS{idProduct}==\"bd01\", MODE=\"0660\", GROUP=\"plugdev\"\n"
    "  SUBSYSTEMS==\"usb\", ATTRS{idVendor}==\"081e\", ATTRS{idProduct}==\"bd04\", MODE=\"0660\", GROUP=\"plugdev\"\n"
    "(or TAG+=\"uaccess\" instead of MODE and GROUP on systemd desktops), make sure you are in the\n"
    "plugdev group, run 'sudo udevadm control --reload', then unplug and plug the Neo.";

// Opens a device node. Right after a re-enumeration udev may not have set the
// permissions yet, so EACCES is retried for up to `patience`.
int openDevice(const std::string &path, std::chrono::milliseconds patience = std::chrono::milliseconds{0}) {
    const auto deadline = std::chrono::steady_clock::now() + patience;
    for (;;) {
        const int fd = ::open(path.c_str(), O_RDWR | O_CLOEXEC);
        if (fd >= 0) return fd;
        if (errno == EACCES && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            continue;
        }
        if (errno == EACCES) {
            // With the rule in place, the Neo was most likely connected before udev
            // had it (rule installed while plugged in, or just plugged in).
            if (std::filesystem::exists(udevRuleFile)) {
                throw NeoProtocolError{"no permission for " + path + " yet, although " + udevRuleFile +
                                       " exists. Unplug the Neo, plug it in again, wait 5 s and retry."};
            }
            throw NeoProtocolError{"no permission for " + path + ". " + udevHelp};
        }
        throw NeoProtocolError{"cannot open " + path + ": " + std::strerror(errno)};
    }
}

void detachKernelDriver(int fd, unsigned interface) {
    usbdevfs_ioctl command{};
    command.ifno = static_cast<int>(interface);
    command.ioctl_code = USBDEVFS_DISCONNECT;
    command.data = nullptr;
    ::ioctl(fd, USBDEVFS_IOCTL, &command); // fails harmlessly when no driver is bound
}

} // namespace

UsbfsTransport::UsbfsTransport() {
    const auto all = findDevices(0);
    if (all.empty()) throw NeoProtocolError{"no AlphaSmart Neo found on USB (vendor 081e)"};
    if (all.size() > 1) throw NeoProtocolError{"more than one AlphaSmart device on USB; plug in only one"};
    if (!findDevice(directProductId)) {
        const auto keyboard = findDevice(keyboardProductId);
        if (!keyboard) throw NeoProtocolError{"the AlphaSmart device on USB is neither a Neo in keyboard nor in direct mode"};
        _wasKeyboardMode = true;
        switchToDirectMode(*keyboard);
    }
    openDirectMode();
}

UsbfsTransport::~UsbfsTransport() {
    if (_fd >= 0) {
        unsigned interface = 0;
        ::ioctl(_fd, USBDEVFS_RELEASEINTERFACE, &interface);
        ::close(_fd);
    }
}

void UsbfsTransport::switchToDirectMode(const std::string &path) {
    // The OS ignores direct mode for its first seconds after being plugged in:
    // its USB keyboard loop has a start-up phase (about 3 s, $41D34E in OS 3.14)
    // that drops a direct session when it ends (found in the emulator,
    // docs/usb.md). We cannot tell how long ago the Neo was plugged in, so wait.
    std::fprintf(stderr, "Neo in keyboard mode; switching to direct mode (about 8 s)\n");
    std::this_thread::sleep_for(std::chrono::seconds(4));
    // The same steps as neotools (device.py), which works on real Neos:
    // detach the kernel's usbhid driver, SET_CONFIGURATION, then NEO Manager's
    // five SET_REPORT requests (output report 0, one byte E0..E4, wIndex 1).
    // bmRequestType 0x20 (class, recipient device) as in neotools' bus trace;
    // the emulated OS accepts 0x20 and 0x21 alike. The Neo re-enumerates as
    // BD01 after about 2.6 s; neotools retries the switch once after 4 s.
    for (int attempt = 0; attempt < 2; ++attempt) {
        const int fd = openDevice(path, std::chrono::milliseconds{3000}); // udev may still be busy
        detachKernelDriver(fd, 0);
        detachKernelDriver(fd, 1);
        unsigned configuration = 1;
        ::ioctl(fd, USBDEVFS_SETCONFIGURATION, &configuration); // EBUSY if a driver still holds an interface
        int sent = 0;
        int lastError = 0;
        for (uint8_t value : {0xe0, 0xe1, 0xe2, 0xe3, 0xe4}) {
            uint8_t data = value;
            usbdevfs_ctrltransfer control{};
            control.bRequestType = 0x20;
            control.bRequest = 9; // SET_REPORT
            control.wValue = 0x0200;
            control.wIndex = 1;
            control.wLength = 1;
            control.timeout = 1000;
            control.data = &data;
            if (::ioctl(fd, USBDEVFS_CONTROL, &control) >= 0) ++sent;
            else lastError = errno;
        }
        ::close(fd);
        if (sent == 0) {
            // The device may have gone already (the last request can race its disconnect).
            if (!findDevice(keyboardProductId) && findDevice(directProductId)) return;
            throw NeoProtocolError{std::string{"the Neo refused the switch to direct mode: "} + std::strerror(lastError)};
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(4);
        while (std::chrono::steady_clock::now() < deadline) {
            if (findDevice(directProductId)) return; // openDirectMode waits for udev's permissions
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        if (!findDevice(keyboardProductId)) break; // gone, but not back as BD01
    }
    throw NeoProtocolError{"the Neo did not switch to direct mode (unplug it, plug it in, wait 5 s and try again)"};
}

void UsbfsTransport::openDirectMode() {
    const auto path = findDevice(directProductId);
    if (!path) throw NeoProtocolError{"the Neo disappeared from USB"};
    _fd = openDevice(*path, std::chrono::milliseconds{3000});

    // The usbfs file starts with the device descriptor and the configuration
    // descriptors; take the first bulk IN and OUT endpoints of interface 0.
    uint8_t descriptors[1024];
    const ssize_t length = ::read(_fd, descriptors, sizeof descriptors);
    for (ssize_t offset = 0; offset + 2 <= length && descriptors[offset] > 0; offset += descriptors[offset]) {
        if (descriptors[offset + 1] != 5 || offset + 7 > length) continue; // endpoint descriptor
        const unsigned address = descriptors[offset + 2];
        const unsigned attributes = descriptors[offset + 3];
        if ((attributes & 3) != 2) continue; // bulk
        if ((address & 0x80) && !_endpointIn) _endpointIn = address;
        if (!(address & 0x80) && !_endpointOut) _endpointOut = address;
    }
    if (!_endpointIn || !_endpointOut) throw NeoProtocolError{"no bulk endpoints on the Neo"};

    detachKernelDriver(_fd, 0);
    unsigned interface = 0;
    if (::ioctl(_fd, USBDEVFS_CLAIMINTERFACE, &interface) < 0) {
        throw NeoProtocolError{std::string{"cannot claim the Neo's interface: "} + std::strerror(errno)};
    }
}

// Bulk transfers of at most 8 bytes each way, as neotools does on real Neos.
// (The emulated OS also takes a 1 KiB block in 64-byte packets, as NEO
// Manager is said to send it; 8 bytes is the proven choice here.)
void UsbfsTransport::send(std::span<const uint8_t> data) {
    for (size_t offset = 0; offset < data.size(); offset += 8) {
        uint8_t packet[8];
        const size_t size = std::min<size_t>(8, data.size() - offset);
        std::memcpy(packet, data.data() + offset, size);
        usbdevfs_bulktransfer bulk{};
        bulk.ep = _endpointOut;
        bulk.len = static_cast<unsigned>(size);
        bulk.timeout = 1000;
        bulk.data = packet;
        if (::ioctl(_fd, USBDEVFS_BULK, &bulk) < 0) {
            throw NeoProtocolError{std::string{"USB write failed: "} + std::strerror(errno)};
        }
    }
}

std::vector<uint8_t> UsbfsTransport::receive(size_t length, int timeoutMs) {
    std::vector<uint8_t> data;
    while (data.size() < length) {
        uint8_t packet[64];
        usbdevfs_bulktransfer bulk{};
        bulk.ep = _endpointIn;
        bulk.len = static_cast<unsigned>(std::min<size_t>(8, length - data.size()));
        bulk.timeout = static_cast<unsigned>(timeoutMs);
        bulk.data = packet;
        const int received = ::ioctl(_fd, USBDEVFS_BULK, &bulk);
        if (received <= 0) break; // timeout or error: the caller decides
        data.insert(data.end(), packet, packet + received);
        if (received < 8) break; // short packet ends the transfer
    }
    return data;
}

} // namespace matneo
