#include "consumer_ir.h"

#include <cmath>
#include <cstdio>

namespace matneo {

std::vector<IrMark> irMarks(const std::vector<IrUartByte> &bytes, double maxGap) {
    std::vector<IrMark> marks;
    for (const auto &byte : bytes) {
        // start bit 0, data bits LSB first, stop bit 1
        const double start = byte.end - 10 * byte.bitSeconds;
        for (int bit = 0; bit < 10; ++bit) {
            const int level = bit == 0 ? 0 : bit == 9 ? 1 : (byte.value >> (bit - 1)) & 1;
            if ((level == 0) != byte.ledOnForZero) continue;
            const double on = start + bit * byte.bitSeconds;
            const double off = on + byte.bitSeconds;
            if (!marks.empty() && on - marks.back().end <= maxGap) {
                marks.back().end = off;
                ++marks.back().pulses;
            } else {
                marks.push_back({on, off, 1});
            }
        }
    }
    return marks;
}

namespace {

bool near(double value, double target) {
    return std::fabs(value - target) <= 0.25 * target;
}

} // namespace

std::vector<NecFrame> decodeNec(const std::vector<IrMark> &marks) {
    std::vector<NecFrame> frames;
    for (size_t i = 0; i < marks.size(); ++i) {
        const double mark = marks[i].end - marks[i].start;
        if (!near(mark, 9e-3) || i + 1 >= marks.size()) continue;
        const double space = marks[i + 1].start - marks[i].end;
        if (near(space, 2.25e-3) && near(marks[i + 1].end - marks[i + 1].start, 562.5e-6)) {
            NecFrame frame;
            frame.repeat = true;
            frames.push_back(frame);
            ++i;
            continue;
        }
        if (!near(space, 4.5e-3) || i + 33 >= marks.size()) continue;
        uint32_t data = 0;
        bool ok = true;
        for (int bit = 0; bit < 32 && ok; ++bit) {
            const IrMark &burst = marks[i + 1 + static_cast<size_t>(bit)];
            const IrMark &next = marks[i + 2 + static_cast<size_t>(bit)];
            const double gap = next.start - burst.end;
            ok = near(burst.end - burst.start, 562.5e-6);
            if (near(gap, 1687.5e-6)) data |= 1u << bit;
            else ok = ok && near(gap, 562.5e-6);
        }
        const IrMark &last = marks[i + 33];
        ok = ok && near(last.end - last.start, 562.5e-6);
        if (!ok) continue;
        NecFrame frame;
        const uint8_t low = static_cast<uint8_t>(data);
        const uint8_t high = static_cast<uint8_t>(data >> 8);
        frame.command = static_cast<uint8_t>(data >> 16);
        if (static_cast<uint8_t>(data >> 24) != static_cast<uint8_t>(~frame.command)) continue;
        frame.extended = high != static_cast<uint8_t>(~low);
        frame.address = frame.extended ? static_cast<uint16_t>(low | high << 8) : low;
        frames.push_back(frame);
        i += 33;
    }
    return frames;
}

std::string describe(const NecFrame &frame) {
    if (frame.repeat) return "NEC repeat";
    char text[64];
    std::snprintf(text, sizeof text, frame.extended ? "NEC address %04X command %02X" : "NEC address %02X command %02X",
                  frame.address, frame.command);
    return text;
}

} // namespace matneo
