// matneo-dis: disassembles a binary file (for example an .os3kos image).
//
//   matneo-dis FILE BASE [START] [COUNT]
//
// BASE is the address of the first byte of FILE, START the first address to
// disassemble (default BASE), COUNT the number of instructions (default: up to
// the end of the file). Numbers may be decimal or hex (0x... or $...).

#include "disassembler.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {

bool parseNumber(const char *text, uint64_t &value) {
    std::string s = text;
    int base = 10;
    if (s.starts_with("$")) {
        s.erase(0, 1);
        base = 16;
    }
    else if (s.starts_with("0x") || s.starts_with("0X")) {
        s.erase(0, 2);
        base = 16;
    }
    if (s.empty()) return false;
    char *end = nullptr;
    value = std::strtoull(s.c_str(), &end, base);
    return *end == 0;
}

} // namespace

int main(int argc, char **argv) {
    uint64_t base = 0;
    uint64_t start = 0;
    uint64_t count = UINT64_MAX;
    if (argc < 3 || argc > 5 || !parseNumber(argv[2], base) || (argc > 3 && !parseNumber(argv[3], start)) ||
        (argc > 4 && !parseNumber(argv[4], count))) {
        std::fprintf(stderr, "usage: matneo-dis FILE BASE [START] [COUNT]\n");
        return 2;
    }
    if (argc <= 3) start = base;
    std::ifstream file(argv[1], std::ios::binary);
    if (!file) {
        std::fprintf(stderr, "matneo-dis: cannot read %s\n", argv[1]);
        return 1;
    }
    const std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    if (start < base || start >= base + bytes.size()) {
        std::fprintf(stderr, "matneo-dis: START is outside the file\n");
        return 1;
    }
    const std::span<const uint8_t> span(bytes);
    uint32_t address = static_cast<uint32_t>(start & ~uint64_t{1});
    const uint64_t end = base + bytes.size();
    for (uint64_t n = 0; n < count && address < end; ++n) {
        const auto at = matneo::disassemble(span.subspan(address - base), address);
        std::string words;
        for (uint32_t i = 0; i < at.length; i += 2) {
            const uint32_t offset = address - static_cast<uint32_t>(base) + i;
            char buffer[8];
            const unsigned word = offset + 1 < bytes.size() ? (bytes[offset] << 8 | bytes[offset + 1]) : 0;
            std::snprintf(buffer, sizeof buffer, "%04x ", word);
            words += buffer;
        }
        std::printf("%08x  %-30s %s\n", address, words.c_str(), at.text().c_str());
        address += at.length;
    }
    return 0;
}
