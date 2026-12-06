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

// /dev/bus/usb path of the first Neo with this product ID.
std::optional<std::string> findDevice(unsigned productId) {
    std::error_code error;
    for (const auto &entry : std::filesystem::directory_iterator{"/sys/bus/usb/devices", error}) {
        const auto dir = entry.path();
        if (!std::filesystem::exists(dir / "idVendor")) continue;
        if (readHexFile(dir / "idVendor") != vendorId || readHexFile(dir / "idProduct") != productId) continue;
        char path[64];
        std::snprintf(path, sizeof path, "/dev/bus/usb/%03u/%03u", readDecimalFile(dir / "busnum"),
                      readDecimalFile(dir / "devnum"));
        return std::string{path};
    }
    return std::nullopt;
}

int openDevice(const std::string &path) {
    const int fd = ::open(path.c_str(), O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        if (errno == EACCES) {
            throw NeoProtocolError{
                "no permission for " + path +
                ". Add a udev rule, for example /etc/udev/rules.d/50-alphasmart.rules with\n"
                "  SUBSYSTEMS==\"usb\", ATTRS{idVendor}==\"081e\", MODE=\"0660\", GROUP=\"plugdev\"\n"
                "and make sure you are in the plugdev group (then unplug and plug the Neo)."};
        }
        throw NeoProtocolError{"cannot open " + path + ": " + std::strerror(errno)};
    }
    return fd;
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
    if (!findDevice(directProductId)) {
        const auto keyboard = findDevice(keyboardProductId);
        if (!keyboard) throw NeoProtocolError{"no AlphaSmart Neo found on USB (vendor 081e)"};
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
    const int fd = openDevice(path);
    detachKernelDriver(fd, 0);
    detachKernelDriver(fd, 1);
    unsigned configuration = 1;
    ::ioctl(fd, USBDEVFS_SETCONFIGURATION, &configuration);
    // NEO Manager's switch: HID SET_REPORT (output report 0) with E0..E4 to
    // interface 1. The Neo then re-enumerates as BD01 after about 2.6 s.
    for (uint8_t value : {0xe0, 0xe1, 0xe2, 0xe3, 0xe4}) {
        uint8_t data = value;
        usbdevfs_ctrltransfer control{};
        control.bRequestType = 0x20; // class, host to device, as in a bus trace of NEO Manager
        control.bRequest = 9;        // SET_REPORT
        control.wValue = 0x0200;
        control.wIndex = 1;
        control.wLength = 1;
        control.timeout = 1000;
        control.data = &data;
        ::ioctl(fd, USBDEVFS_CONTROL, &control);
    }
    ::close(fd);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
    while (std::chrono::steady_clock::now() < deadline) {
        if (findDevice(directProductId)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(300)); // let udev set the permissions
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    throw NeoProtocolError{"the Neo did not switch to direct mode (try again, or unplug and plug it)"};
}

void UsbfsTransport::openDirectMode() {
    const auto path = findDevice(directProductId);
    if (!path) throw NeoProtocolError{"the Neo disappeared from USB"};
    _fd = openDevice(*path);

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
