#include "neo_protocol.h"

#include <algorithm>
#include <cstdio>

namespace matneo {

using namespace neo;

namespace {

enum Command : uint8_t {
    requestVersion = 0x00,
    requestBlockWrite = 0x02,
    requestListApplets = 0x04,
    requestRemoveApplet = 0x05,
    requestWriteApplet = 0x06,
    requestFinalizeApplet = 0x07,
    requestProgramAppletBlock = 0x0b,
    requestRestart = 0x08,
    requestBlockRead = 0x10,
    requestReadFile = 0x12,
    requestFileAttributes = 0x13,
    requestWriteFile = 0x14,
    requestConfirmWrite = 0x15,
    requestReadRawFile = 0x1c,
    requestWriteRawFile = 0x1f,
    responseVersion = 0x40,
    responseBlockWrite = 0x42,
    responseBlockWriteDone = 0x43,
    responseListApplets = 0x44,
    responseRemoveApplet = 0x45,
    responseWriteApplet = 0x46,
    responseProgramAppletBlock = 0x47,
    responseFinalizeApplet = 0x48,
    responseBlockRead = 0x4d,
    responseBlockReadEmpty = 0x4e,
    responseWriteFile = 0x50,
    responseConfirmWrite = 0x51,
    responseRestart = 0x52,
    responseReadFile = 0x53,
    responseFileAttributes = 0x5a,
    errorParameter = 0x90,
};

// File key codes stored in the attributes, index = file key 0..8.
constexpr uint8_t spaceCodes[] = {0xff, 0x2d, 0x2c, 0x04, 0x0f, 0x0e, 0x0a, 0x01, 0x27};

// Windows-1252 0x80..0x9F (0 = undefined there).
constexpr uint16_t cp1252High[32] = {
    0x20ac, 0,      0x201a, 0x0192, 0x201e, 0x2026, 0x2020, 0x2021, 0x02c6, 0x2030, 0x0160,
    0x2039, 0x0152, 0,      0x017d, 0,      0,      0x2018, 0x2019, 0x201c, 0x201d, 0x2022,
    0x2013, 0x2014, 0x02dc, 0x2122, 0x0161, 0x203a, 0x0153, 0,      0x017e, 0x0178,
};

void appendUtf8(std::string &out, uint32_t codepoint) {
    if (codepoint < 0x80) {
        out += static_cast<char>(codepoint);
    }
    else if (codepoint < 0x800) {
        out += static_cast<char>(0xc0 | (codepoint >> 6));
        out += static_cast<char>(0x80 | (codepoint & 0x3f));
    }
    else {
        out += static_cast<char>(0xe0 | (codepoint >> 12));
        out += static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f));
        out += static_cast<char>(0x80 | (codepoint & 0x3f));
    }
}

} // namespace

// ------------------------------------------------------------------- blocks

Block Block::command(uint8_t code) {
    Block block;
    block.bytes[0] = code;
    block.sealChecksum();
    return block;
}

Block &Block::argument(int offset, int width, uint32_t value) {
    for (int i = width - 1; i >= 0; --i) {
        bytes[static_cast<size_t>(offset + i)] = static_cast<uint8_t>(value);
        value >>= 8;
    }
    sealChecksum();
    return *this;
}

uint32_t Block::argument(int offset, int width) const {
    uint32_t value = 0;
    for (int i = 0; i < width; ++i) value = value << 8 | bytes[static_cast<size_t>(offset + i)];
    return value;
}

void Block::sealChecksum() {
    unsigned sum = 0;
    for (int i = 0; i < 7; ++i) sum += bytes[static_cast<size_t>(i)];
    bytes[7] = static_cast<uint8_t>(sum);
}

bool Block::checksumValid() const {
    unsigned sum = 0;
    for (int i = 0; i < 7; ++i) sum += bytes[static_cast<size_t>(i)];
    return static_cast<uint8_t>(sum) == bytes[7];
}

uint16_t neo::dataChecksum(std::span<const uint8_t> data) {
    unsigned sum = 0;
    for (auto byte : data) sum += byte;
    return static_cast<uint16_t>(sum);
}

FileAttributes neo::parseFileAttributes(int index, std::span<const uint8_t> raw) {
    if (raw.size() < 40) throw NeoProtocolError{"file attributes too short"};
    const auto get32 = [&](size_t offset) {
        return uint32_t{raw[offset]} << 24 | uint32_t{raw[offset + 1]} << 16 | uint32_t{raw[offset + 2]} << 8 |
               raw[offset + 3];
    };
    FileAttributes attributes;
    attributes.index = index;
    for (size_t i = 0; i < 16 && raw[i]; ++i) attributes.name += static_cast<char>(raw[i]);
    attributes.minimumSize = get32(0x18);
    attributes.allocatedSize = get32(0x1c);
    attributes.flags = get32(0x20);
    const auto *code = std::find(std::begin(spaceCodes), std::end(spaceCodes), raw[0x25]);
    attributes.space = code == std::end(spaceCodes) ? 0 : static_cast<int>(code - std::begin(spaceCodes));
    return attributes;
}

// --------------------------------------------------------------------- text

std::string neo::neoTextToUtf8(std::span<const uint8_t> text) {
    const auto literal = [](std::string &out, uint8_t c) {
        if (c >= 0x80 && c < 0xa0) appendUtf8(out, cp1252High[c - 0x80] ? cp1252High[c - 0x80] : '?');
        else appendUtf8(out, c);
    };
    std::string out;
    for (size_t i = 0; i < text.size(); ++i) {
        const uint8_t c = text[i];
        if (c == 0x0d) out += '\n';
        else if (c == 0x81) out += ' ';
        else if (c == 0x8d) out += '\t';
        else if (c == 0xad) out += '-'; // line-breaking hyphen
        else if (c == 0x8f) continue;
        else if (c == 0xb0 && i + 2 < text.size() && text[i + 2] == 0xb0) {
            // B0 x B0: x taken literally (NEO Manager's escape; the OS 3.14
            // shows B0 A3 B0 as £). Any other B0 is a typed degree sign.
            literal(out, text[i + 1]);
            i += 2;
        }
        else literal(out, c);
    }
    return out;
}

std::vector<uint8_t> neo::utf8ToNeoText(const std::string &text) {
    std::vector<uint8_t> out;
    for (size_t i = 0; i < text.size();) {
        const auto c = static_cast<uint8_t>(text[i]);
        uint32_t codepoint = c;
        size_t length = 1;
        if (c >= 0xf0) length = 4, codepoint = c & 0x07;
        else if (c >= 0xe0) length = 3, codepoint = c & 0x0f;
        else if (c >= 0xc0) length = 2, codepoint = c & 0x1f;
        for (size_t k = 1; k < length && i + k < text.size(); ++k) {
            codepoint = codepoint << 6 | (static_cast<uint8_t>(text[i + k]) & 0x3f);
        }
        i += length;
        if (codepoint == '\r') continue;
        if (codepoint == '\n') {
            out.push_back(0x0d);
            continue;
        }
        if (codepoint == 0xb0) {
            // As the escape B0 B0 B0: a raw B0 would read as an escape before "x°".
            out.insert(out.end(), {0xb0, 0xb0, 0xb0});
            continue;
        }
        if (codepoint >= 0xa0 && codepoint <= 0xff) {
            out.push_back(static_cast<uint8_t>(codepoint));
            continue;
        }
        if (codepoint < 0x80) {
            out.push_back(static_cast<uint8_t>(codepoint));
            continue;
        }
        uint8_t mapped = '?';
        for (int k = 0; k < 32; ++k) {
            if (cp1252High[k] == codepoint && k != 1 && k != 0x0d && k != 0x0f) mapped = static_cast<uint8_t>(0x80 + k);
        }
        out.push_back(mapped);
    }
    return out;
}

// ------------------------------------------------------------------ session

std::vector<uint8_t> NeoProtocol::receiveExactly(size_t length, int timeoutMs) {
    std::vector<uint8_t> data;
    while (data.size() < length) {
        auto part = _transport.receive(length - data.size(), timeoutMs);
        if (part.empty()) throw NeoProtocolError{"timeout waiting for the Neo"};
        data.insert(data.end(), part.begin(), part.end());
    }
    return data;
}

Block NeoProtocol::exchange(const Block &request, int timeoutMs) {
    _transport.send(request.bytes);
    const auto reply = receiveExactly(8, timeoutMs);
    Block response;
    std::copy(reply.begin(), reply.end(), response.bytes.begin());
    if (!response.checksumValid()) throw NeoProtocolError{"bad response checksum"};
    return response;
}

Block NeoProtocol::expect(const Block &request, uint8_t code, int timeoutMs) {
    const Block response = exchange(request, timeoutMs);
    if (response.code() != code) {
        char text[96];
        std::snprintf(text, sizeof text, "command $%02X: expected response $%02X, got $%02X", request.code(), code,
                      response.code());
        throw NeoProtocolError{text};
    }
    return response;
}

uint16_t NeoProtocol::hello() {
    for (int attempt = 0; attempt < 10; ++attempt) {
        const uint8_t ping = 0x01;
        _transport.send({&ping, 1});
        const auto reply = _transport.receive(8, 200);
        if (reply.size() == 2) return static_cast<uint16_t>(reply[0] << 8 | reply[1]);
        reset();
    }
    throw NeoProtocolError{"the Neo does not answer the protocol ping"};
}

void NeoProtocol::reset() {
    static const uint8_t command[8] = {'?', 0xff, 0x00, 'r', 'e', 's', 'e', 't'};
    _transport.send(command);
}

void NeoProtocol::switchApplet(uint16_t applet) {
    const uint8_t command[8] = {'?', 'S', 'w', 't', 'c', 'h', static_cast<uint8_t>(applet >> 8),
                                static_cast<uint8_t>(applet)};
    _transport.send(command);
    const auto reply = receiveExactly(8, 2000);
    if (std::string(reply.begin(), reply.end()) != "Switched") throw NeoProtocolError{"applet switch refused"};
}

std::vector<uint8_t> NeoProtocol::readBlocks(size_t size) {
    std::vector<uint8_t> data;
    while (data.size() < size) {
        const Block response = exchange(Block::command(requestBlockRead));
        if (response.code() == responseBlockReadEmpty) break;
        if (response.code() != responseBlockRead) throw NeoProtocolError{"unexpected response to a block read"};
        const auto length = response.argument(1, 4);
        const auto block = receiveExactly(length, static_cast<int>(length * 10 + 600));
        if (dataChecksum(block) != response.argument(5, 2)) throw NeoProtocolError{"data block checksum"};
        data.insert(data.end(), block.begin(), block.end());
    }
    return data;
}

void NeoProtocol::writeBlocks(std::span<const uint8_t> data) {
    for (size_t offset = 0; offset < data.size(); offset += 0x400) {
        const auto block = data.subspan(offset, std::min<size_t>(0x400, data.size() - offset));
        expect(Block::command(requestBlockWrite)
                   .argument(1, 4, static_cast<uint32_t>(block.size()))
                   .argument(5, 2, dataChecksum(block)),
               responseBlockWrite);
        _transport.send(block);
        const auto reply = receiveExactly(8, 2000);
        if (reply[0] != responseBlockWriteDone) throw NeoProtocolError{"block write not confirmed"};
    }
}

std::string NeoProtocol::osVersion() {
    const Block response = expect(Block::command(requestVersion), responseVersion);
    const auto data = receiveExactly(response.argument(1, 4), 2000);
    std::string name, date;
    for (size_t i = 6; i < data.size() && i < 0x19 && data[i]; ++i) name += static_cast<char>(data[i]);
    for (size_t i = 0x19; i < data.size() && data[i]; ++i) date += static_cast<char>(data[i]);
    char version[16] = "";
    if (data.size() > 5) std::snprintf(version, sizeof version, "%d.%d", data[4], data[5]);
    return name + " " + version + " (" + date + ")";
}

std::vector<std::vector<uint8_t>> NeoProtocol::listApplets() {
    std::vector<std::vector<uint8_t>> headers;
    for (uint32_t first = 0;; first += 7) {
        const Block response =
            expect(Block::command(requestListApplets).argument(1, 4, first).argument(5, 2, 7), responseListApplets);
        const auto length = response.argument(1, 4);
        const auto data = receiveExactly(length, 2000);
        for (size_t offset = 0; offset + 0x84 <= data.size(); offset += 0x84) {
            headers.emplace_back(data.begin() + static_cast<long>(offset),
                                 data.begin() + static_cast<long>(offset + 0x84));
        }
        if (length < 7 * 0x84) break;
    }
    return headers;
}

std::optional<FileAttributes> NeoProtocol::fileAttributes(uint16_t applet, int index) {
    const Block response =
        exchange(Block::command(requestFileAttributes).argument(4, 1, static_cast<uint32_t>(index)).argument(5, 2, applet));
    if (response.code() == errorParameter) return std::nullopt;
    if (response.code() != responseFileAttributes) throw NeoProtocolError{"unexpected response to file attributes"};
    const auto data = receiveExactly(response.argument(1, 4), 2000);
    if (dataChecksum(data) != response.argument(5, 2)) throw NeoProtocolError{"file attributes checksum"};
    return parseFileAttributes(index, data);
}

std::vector<FileAttributes> NeoProtocol::listFiles(uint16_t applet) {
    std::vector<FileAttributes> files;
    for (int index = 1; index < 256; ++index) {
        auto attributes = fileAttributes(applet, index);
        if (!attributes) break;
        files.push_back(*attributes);
    }
    return files;
}

std::vector<uint8_t> NeoProtocol::readFile(uint16_t applet, const FileAttributes &file, bool raw) {
    const Block response = expect(Block::command(raw ? requestReadRawFile : requestReadFile)
                                      .argument(1, 3, file.allocatedSize)
                                      .argument(4, 1, static_cast<uint32_t>(file.index))
                                      .argument(5, 2, applet),
                                  responseReadFile);
    // The response carries the file's actual length (as neotools reads it); the
    // Neo does not answer block reads past it.
    return readBlocks(response.argument(1, 4));
}

void NeoProtocol::writeFile(uint16_t applet, int index, std::span<const uint8_t> data, bool raw) {
    expect(Block::command(raw ? requestWriteRawFile : requestWriteFile)
               .argument(1, 1, static_cast<uint32_t>(index))
               .argument(2, 3, static_cast<uint32_t>(data.size()))
               .argument(5, 2, applet),
           responseWriteFile);
    writeBlocks(data);
    expect(Block::command(requestConfirmWrite), responseConfirmWrite);
}

namespace neo {
namespace {
uint32_t be32(std::span<const uint8_t> data, size_t offset) {
    return static_cast<uint32_t>(data[offset]) << 24 | static_cast<uint32_t>(data[offset + 1]) << 16 |
           static_cast<uint32_t>(data[offset + 2]) << 8 | data[offset + 3];
}
} // namespace
} // namespace neo

void NeoProtocol::installApplet(std::span<const uint8_t> image) {
    // NEO Manager's UpdaterAddApplet, as recorded by ioma8/neo-re
    // (docs/2026-03-31-smartapplets-dataflow.md): begin with the size and the
    // RAM the applet needs, then per 1 KiB block a block write followed by a
    // "program" command, then finalize. The OS programs the flash itself.
    if (image.size() < 0x94 || neo::be32(image, 0) != 0xc0ffeead || neo::be32(image, 4) != image.size()) {
        throw NeoProtocolError{"not a SmartApplet image (header or size wrong)"};
    }
    if (neo::be32(image, image.size() - 4) != 0xcafefeed) throw NeoProtocolError{"SmartApplet image without footer"};
    const uint32_t memory = neo::be32(image, 0x08) + neo::be32(image, 0x80); // RAM + file space
    expect(Block::command(requestWriteApplet)
               .argument(1, 4, static_cast<uint32_t>(image.size()) | ((memory & 0xffff0000u) << 8))
               .argument(5, 2, memory & 0xffff),
           responseWriteApplet, 10000);
    for (size_t offset = 0; offset < image.size(); offset += 0x400) {
        const auto block = image.subspan(offset, std::min<size_t>(0x400, image.size() - offset));
        expect(Block::command(requestBlockWrite)
                   .argument(1, 4, static_cast<uint32_t>(block.size()))
                   .argument(5, 2, dataChecksum(block)),
               responseBlockWrite);
        _transport.send(block);
        const auto done = receiveExactly(8, 5000);
        if (done[0] != responseBlockWriteDone) throw NeoProtocolError{"applet block not confirmed"};
        expect(Block::command(requestProgramAppletBlock), responseProgramAppletBlock, 10000);
    }
    expect(Block::command(requestFinalizeApplet), responseFinalizeApplet, 30000);
}

void NeoProtocol::removeApplet(uint16_t value) {
    expect(Block::command(requestRemoveApplet).argument(1, 4, 5).argument(5, 2, value), responseRemoveApplet, 30000);
}

void NeoProtocol::restart() {
    expect(Block::command(requestRestart), responseRestart);
}

} // namespace matneo
