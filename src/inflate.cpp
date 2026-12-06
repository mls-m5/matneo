#include "inflate.h"

#include <array>
#include <stdexcept>
#include <vector>

// RFC 1951 deflate and RFC 1950 zlib, dependency-free (moved here from the
// PNG reader so the zip reader shares it).
namespace matneo {
namespace {
[[noreturn]] void fail(const std::string &message) { throw std::invalid_argument(message); }

class BitReader {
public:
    explicit BitReader(std::string_view data) : _data(data) {}
    unsigned bits(int count) {
        while (_count < count) {
            if (_pos >= _data.size()) fail("deflate stream ends early");
            _buffer |= static_cast<uint32_t>(static_cast<uint8_t>(_data[_pos++])) << _count;
            _count += 8;
        }
        const unsigned value = _buffer & ((1u << count) - 1u);
        _buffer >>= count;
        _count -= count;
        return value;
    }
    void alignToByte() { _buffer = 0; _count = 0; } // Fewer than 8 bits are ever buffered.
    uint8_t byte() {
        if (_pos >= _data.size()) fail("deflate stream ends early");
        return static_cast<uint8_t>(_data[_pos++]);
    }
    std::size_t position() const { return _pos; }
private:
    std::string_view _data;
    std::size_t _pos = 0;
    uint32_t _buffer = 0;
    int _count = 0;
};

// Canonical Huffman table in the style of zlib's "puff" reference decoder.
struct Huffman {
    std::array<uint16_t, 16> count{};
    std::vector<uint16_t> symbol;
    Huffman(const uint8_t *lengths, unsigned n) : symbol(n) {
        for (unsigned i = 0; i < n; ++i) ++count[lengths[i]];
        count[0] = 0;
        int left = 1;
        for (int len = 1; len < 16; ++len) {
            left = left * 2 - count[len];
            if (left < 0) fail("over-subscribed Huffman code");
        }
        std::array<uint16_t, 16> offset{};
        for (int len = 1; len < 15; ++len) offset[len + 1] = static_cast<uint16_t>(offset[len] + count[len]);
        for (unsigned i = 0; i < n; ++i) {
            if (lengths[i] != 0) symbol[offset[lengths[i]]++] = static_cast<uint16_t>(i);
        }
    }
    unsigned decode(BitReader &in) const {
        int code = 0, first = 0, index = 0;
        for (int len = 1; len < 16; ++len) {
            code |= static_cast<int>(in.bits(1));
            const int n = count[len];
            if (code - n < first) return symbol[static_cast<std::size_t>(index + (code - first))];
            index += n;
            first += n;
            first <<= 1;
            code <<= 1;
        }
        fail("invalid Huffman code");
    }
};

constexpr std::array<uint16_t, 29> lengthBase = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
                                                 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
constexpr std::array<uint8_t, 29> lengthExtra = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                                 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
constexpr std::array<uint16_t, 30> distanceBase = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129,
                                                   193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097,
                                                   6145, 8193, 12289, 16385, 24577};
constexpr std::array<uint8_t, 30> distanceExtra = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6,
                                                   6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

void inflateBlock(BitReader &in, std::string &out, const Huffman &lengths, const Huffman &distances,
                  std::size_t maxOutput) {
    while (true) {
        const unsigned symbol = lengths.decode(in);
        if (symbol < 256) {
            out.push_back(static_cast<char>(symbol));
        } else if (symbol == 256) {
            return;
        } else {
            const unsigned index = symbol - 257;
            if (index >= 29) fail("invalid deflate length symbol");
            const unsigned length = lengthBase[index] + in.bits(lengthExtra[index]);
            const unsigned distanceSymbol = distances.decode(in);
            if (distanceSymbol >= 30) fail("invalid deflate distance symbol");
            const std::size_t distance = distanceBase[distanceSymbol] + in.bits(distanceExtra[distanceSymbol]);
            if (distance > out.size()) fail("deflate distance before start of output");
            for (unsigned i = 0; i < length; ++i) out.push_back(out[out.size() - distance]);
        }
        if (out.size() > maxOutput) fail("inflated data exceeds " + std::to_string(maxOutput) + " bytes");
    }
}

uint32_t readBig32(std::string_view data, std::size_t at) {
    return (static_cast<uint32_t>(static_cast<uint8_t>(data[at])) << 24) |
           (static_cast<uint32_t>(static_cast<uint8_t>(data[at + 1])) << 16) |
           (static_cast<uint32_t>(static_cast<uint8_t>(data[at + 2])) << 8) |
           static_cast<uint32_t>(static_cast<uint8_t>(data[at + 3]));
}
} // namespace

std::string inflateRaw(std::string_view data, std::size_t maxOutput, std::size_t *consumed) {
    BitReader in(data);
    std::string out;
    bool last = false;
    while (!last) {
        last = in.bits(1) != 0;
        const unsigned type = in.bits(2);
        if (type == 0) {
            in.alignToByte();
            const unsigned length = in.byte() | (in.byte() << 8);
            const unsigned inverse = in.byte() | (in.byte() << 8);
            if ((length ^ 0xffffu) != inverse) fail("stored deflate block length check failed");
            for (unsigned i = 0; i < length; ++i) out.push_back(static_cast<char>(in.byte()));
            if (out.size() > maxOutput) fail("inflated data exceeds " + std::to_string(maxOutput) + " bytes");
        } else if (type == 1) {
            std::array<uint8_t, 288> fixedLengths{};
            for (unsigned i = 0; i < 288; ++i) fixedLengths[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
            std::array<uint8_t, 30> fixedDistances{};
            fixedDistances.fill(5);
            inflateBlock(in, out, Huffman(fixedLengths.data(), 288), Huffman(fixedDistances.data(), 30), maxOutput);
        } else if (type == 2) {
            const unsigned literalCount = in.bits(5) + 257;
            const unsigned distanceCount = in.bits(5) + 1;
            const unsigned codeCount = in.bits(4) + 4;
            if (literalCount > 286 || distanceCount > 30) fail("bad dynamic deflate counts");
            static constexpr std::array<uint8_t, 19> order = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
            std::array<uint8_t, 19> codeLengths{};
            for (unsigned i = 0; i < codeCount; ++i) codeLengths[order[i]] = static_cast<uint8_t>(in.bits(3));
            const Huffman codes(codeLengths.data(), 19);
            std::array<uint8_t, 316> lengths{};
            unsigned index = 0;
            while (index < literalCount + distanceCount) {
                const unsigned symbol = codes.decode(in);
                if (symbol < 16) {
                    lengths[index++] = static_cast<uint8_t>(symbol);
                    continue;
                }
                uint8_t repeated = 0;
                unsigned times = 0;
                if (symbol == 16) {
                    if (index == 0) fail("deflate repeat without previous length");
                    repeated = lengths[index - 1];
                    times = 3 + in.bits(2);
                } else if (symbol == 17) {
                    times = 3 + in.bits(3);
                } else {
                    times = 11 + in.bits(7);
                }
                if (index + times > literalCount + distanceCount) fail("deflate code lengths overflow");
                while (times-- != 0) lengths[index++] = repeated;
            }
            if (lengths[256] == 0) fail("deflate block lacks an end code");
            inflateBlock(in, out, Huffman(lengths.data(), literalCount), Huffman(lengths.data() + literalCount, distanceCount),
                         maxOutput);
        } else {
            fail("invalid deflate block type");
        }
    }
    in.alignToByte();
    if (consumed) *consumed = in.position();
    return out;
}

std::string inflateZlib(std::string_view stream) {
    if (stream.size() < 6) fail("zlib stream too short");
    const auto cmf = static_cast<uint8_t>(stream[0]);
    const auto flg = static_cast<uint8_t>(stream[1]);
    if ((cmf & 0x0f) != 8 || (cmf >> 4) > 7) fail("zlib stream is not deflate");
    if (((cmf << 8) | flg) % 31 != 0) fail("zlib header check failed");
    if ((flg & 0x20) != 0) fail("zlib preset dictionaries are not supported");
    std::size_t used = 0;
    std::string out = inflateRaw(stream.substr(2), 64u << 20, &used);
    const std::size_t trailer = 2 + used;
    if (trailer + 4 > stream.size()) fail("zlib stream lacks its Adler-32");
    uint32_t a = 1, b = 0;
    for (const char c : out) {
        a = (a + static_cast<uint8_t>(c)) % 65521u;
        b = (b + a) % 65521u;
    }
    if (((b << 16) | a) != readBig32(stream, trailer)) fail("zlib Adler-32 mismatch");
    return out;
}
} // namespace matneo
