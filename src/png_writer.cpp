#include "png_writer.h"

#include <array>
#include <fstream>
#include <stdexcept>

namespace matneo {

namespace {

uint32_t crc32(const std::string &data, size_t begin) {
    static const auto table = [] {
        std::array<uint32_t, 256> values{};
        for (uint32_t n = 0; n < 256; ++n) {
            uint32_t c = n;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xedb88320u ^ (c >> 1) : c >> 1;
            values[n] = c;
        }
        return values;
    }();
    uint32_t crc = 0xffffffffu;
    for (size_t i = begin; i < data.size(); ++i) {
        crc = table[(crc ^ static_cast<uint8_t>(data[i])) & 0xff] ^ (crc >> 8);
    }
    return crc ^ 0xffffffffu;
}

void put32(std::string &out, uint32_t value) {
    for (int shift = 24; shift >= 0; shift -= 8) out.push_back(static_cast<char>((value >> shift) & 0xff));
}

void chunk(std::string &out, const char *type, const std::string &data) {
    put32(out, static_cast<uint32_t>(data.size()));
    const size_t begin = out.size();
    out.append(type, 4);
    out += data;
    put32(out, crc32(out, begin));
}

} // namespace

std::string encodeGrayPng(unsigned width, unsigned height, const std::vector<uint8_t> &pixels) {
    if (pixels.size() != size_t{width} * height) throw std::runtime_error{"PNG: wrong pixel count"};
    std::string raw;
    raw.reserve((size_t{width} + 1) * height);
    for (unsigned y = 0; y < height; ++y) {
        raw.push_back(0); // filter: none
        raw.append(reinterpret_cast<const char *>(pixels.data() + size_t{y} * width), width);
    }
    std::string zlib{"\x78\x01", 2};
    for (size_t offset = 0; offset < raw.size() || offset == 0; offset += 65535) {
        const size_t length = std::min<size_t>(65535, raw.size() - offset);
        const bool last = offset + length >= raw.size();
        zlib.push_back(last ? 1 : 0);
        zlib.push_back(static_cast<char>(length & 0xff));
        zlib.push_back(static_cast<char>(length >> 8));
        zlib.push_back(static_cast<char>(~length & 0xff));
        zlib.push_back(static_cast<char>((~length >> 8) & 0xff));
        zlib.append(raw, offset, length);
        if (last) break;
    }
    uint32_t a = 1, b = 0;
    for (char c : raw) {
        a = (a + static_cast<uint8_t>(c)) % 65521;
        b = (b + a) % 65521;
    }
    put32(zlib, (b << 16) | a);

    std::string out{"\x89PNG\r\n\x1a\n", 8};
    std::string header;
    put32(header, width);
    put32(header, height);
    header += std::string{"\x08\x00\x00\x00\x00", 5}; // 8-bit grayscale
    chunk(out, "IHDR", header);
    chunk(out, "IDAT", zlib);
    chunk(out, "IEND", {});
    return out;
}

void writeGrayPng(const std::string &path, unsigned width, unsigned height, const std::vector<uint8_t> &pixels) {
    const auto data = encodeGrayPng(width, height, pixels);
    std::ofstream file{path, std::ios::binary};
    if (!file.write(data.data(), static_cast<std::streamsize>(data.size()))) {
        throw std::runtime_error{"cannot write " + path};
    }
}

std::vector<uint8_t> lcdToGray(const uint8_t *pixels, unsigned width, unsigned height, unsigned scale, uint8_t dark,
                               uint8_t light) {
    std::vector<uint8_t> out(size_t{width} * scale * height * scale);
    for (unsigned y = 0; y < height * scale; ++y) {
        for (unsigned x = 0; x < width * scale; ++x) {
            out[size_t{y} * width * scale + x] = pixels[size_t{y / scale} * width + x / scale] ? dark : light;
        }
    }
    return out;
}

} // namespace matneo
