#pragma once

// The Neo's direct-mode USB protocol (NEO Manager's "ASM" protocol), host
// side: 8-byte command blocks with a checksum and data blocks with a 16-bit
// sum, over a bulk IN/OUT endpoint pair. See docs/file-formats.md and
// docs/usb-transfer.md. The transport is abstract so the same code talks to a
// real Neo (usbfs_transport.h) and, later, to the emulated one.

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace matneo {

class INeoTransport {
public:
    virtual ~INeoTransport() = default;
    // Bulk OUT; the transport splits into 8-byte packets.
    virtual void send(std::span<const uint8_t> data) = 0;
    // Bulk IN: up to `length` bytes; fewer on a short packet or timeout.
    virtual std::vector<uint8_t> receive(size_t length, int timeoutMs) = 0;
};

class NeoProtocolError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

namespace neo {

constexpr uint16_t appletSystem = 0x0000;
constexpr uint16_t appletAlphaWord = 0xa000;

// One 8-byte command or response: command byte, six argument bytes, checksum.
struct Block {
    std::array<uint8_t, 8> bytes{};

    static Block command(uint8_t code);
    Block &argument(int offset, int width, uint32_t value); // big-endian at offset 1..6
    uint32_t argument(int offset, int width) const;
    uint8_t code() const { return bytes[0]; }
    bool checksumValid() const;
    void sealChecksum();
};

uint16_t dataChecksum(std::span<const uint8_t> data);

struct FileAttributes {
    int index = 0;
    std::string name;
    uint32_t minimumSize = 0;
    uint32_t allocatedSize = 0;
    uint32_t flags = 0;
    int space = 0; // the file key, 1..8 (0 = none)
};

FileAttributes parseFileAttributes(int index, std::span<const uint8_t> raw);

// AlphaWord text (the Neo's 8-bit character set) to UTF-8 and back. The
// upper half is Windows-1252; 0x0D is a new line, 0x81/0x8D are soft line
// break space and tab, 0xAD a soft hyphen and 0x8F an invisible marker.
std::string neoTextToUtf8(std::span<const uint8_t> text);
std::vector<uint8_t> utf8ToNeoText(const std::string &text);

} // namespace neo

class NeoProtocol {
public:
    explicit NeoProtocol(INeoTransport &transport) : _transport(transport) {}

    // Start of every exchange: protocol version ping, reset, select applet.
    uint16_t hello();
    void reset();
    void switchApplet(uint16_t applet);

    std::string osVersion();
    // Applet headers (0x84 bytes each).
    std::vector<std::vector<uint8_t>> listApplets();
    std::optional<neo::FileAttributes> fileAttributes(uint16_t applet, int index);
    std::vector<neo::FileAttributes> listFiles(uint16_t applet);
    std::vector<uint8_t> readFile(uint16_t applet, const neo::FileAttributes &file, bool raw = false);
    void writeFile(uint16_t applet, int index, std::span<const uint8_t> data, bool raw = false);
    // Installs a SmartApplet image (.os3kapp) as NEO Manager does; the OS
    // erases and programs the flash itself (docs/usb.md). Throws on any error.
    void installApplet(std::span<const uint8_t> image);
    // Command 0x05: removes an applet. The argument is the OS's internal applet
    // slot, not the applet ID (see docs/usb.md); experimental.
    void removeApplet(uint16_t slot);
    // Back to keyboard mode.
    void restart();

private:
    neo::Block exchange(const neo::Block &request, int timeoutMs = 2000);
    neo::Block expect(const neo::Block &request, uint8_t response, int timeoutMs = 2000);
    std::vector<uint8_t> receiveExactly(size_t length, int timeoutMs);
    std::vector<uint8_t> readBlocks(size_t size);
    void writeBlocks(std::span<const uint8_t> data);

    INeoTransport &_transport;
};

} // namespace matneo
