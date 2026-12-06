#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace matneo {

// 8-bit grayscale PNG with uncompressed deflate blocks (no compression
// library). `pixels` is width x height, row by row.
std::string encodeGrayPng(unsigned width, unsigned height, const std::vector<uint8_t> &pixels);
// Throws std::runtime_error when the file cannot be written.
void writeGrayPng(const std::string &path, unsigned width, unsigned height, const std::vector<uint8_t> &pixels);

// The LCD (1 = dark) as a PNG scaled by `scale`, dark pixels near black on a
// greenish-grey background like the Neo's panel.
std::vector<uint8_t> lcdToGray(const uint8_t *pixels, unsigned width, unsigned height, unsigned scale,
                               uint8_t dark = 0x20, uint8_t light = 0xc8);

} // namespace matneo
