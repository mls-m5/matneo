#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace matneo {
// RFC 1951 raw deflate stream (zip entries). Throws std::invalid_argument on a
// corrupt stream or when the output would exceed maxOutput bytes (zip bombs).
// consumed, if given, receives the number of input bytes used.
std::string inflateRaw(std::string_view data, std::size_t maxOutput, std::size_t *consumed = nullptr);

// RFC 1950 zlib stream (PNG): header, deflate data (at most 64 MiB), Adler-32.
std::string inflateZlib(std::string_view stream);
} // namespace matneo
