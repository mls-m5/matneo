#include "../applets/irterm/ir_remote.h"
#include "consumer_ir.h"
#include "mls-unit-test/unittest.h"

#include <vector>

namespace {
using namespace matneo;

// What IR Terminal's remote mode sends, with ideal timing: a mark's bytes back
// to back, then the space measured from the end of its last lit bit.
std::vector<IrUartByte> transmit(const IrRemoteStep *steps, int count) {
    const double bit = 1.0 / static_cast<double>(irRemoteBaud);
    std::vector<IrUartByte> out;
    double time = 0.001;
    for (int s = 0; s < count; ++s) {
        uint8_t bytes[128];
        const uint32_t bits = irRemoteMarkBits(steps[s].markMicros);
        const int n = irRemoteMarkBytes(bits, bytes, 128);
        for (int i = 0; i < n; ++i) {
            time += 10 * bit;
            out.push_back({time, bytes[i], bit, true});
        }
        time += steps[s].spaceMicros * 1e-6 - irRemoteTailBits(bits) * bit;
    }
    return out;
}

} // namespace

TEST_SUIT_BEGIN(ConsumerIr)

TEST_CASE("mark lengths round to odd bit counts at 76762 baud") {
    EXPECT_EQ(irRemoteMarkBits(9000), 691u);
    EXPECT_EQ(irRemoteMarkBits(562), 43u);
    uint8_t bytes[80];
    EXPECT_EQ(irRemoteMarkBytes(43, bytes, 80), 5);
    EXPECT_EQ(bytes[0], 0x55);
    EXPECT_EQ(bytes[4], 0xFD); // 3 bit times: start bit, data bit 0 (1), data bit 1 (0)
    EXPECT_EQ(irRemoteTailBits(43), 7u);
    EXPECT_EQ(irRemoteMarkBytes(691, bytes, 80), 70);
    EXPECT_EQ(bytes[69], 0xFF); // only the start bit lit
}

TEST_CASE("a carrier of 0x55 bytes is one mark with 5 pulses per byte") {
    const double bit = 1.0 / static_cast<double>(irRemoteBaud);
    std::vector<IrUartByte> bytes{{10 * bit, 0x55, bit, true}, {20 * bit, 0x55, bit, true}};
    const auto marks = irMarks(bytes);
    EXPECT_EQ(marks.size(), 1u);
    EXPECT_EQ(marks[0].pulses, 10);
}

TEST_CASE("an NEC frame survives the byte encoding") {
    IrRemoteStep steps[irRemoteMaxSteps];
    const int count = irRemoteNecFrame(0x04, 0, 0x08, steps);
    EXPECT_EQ(count, 34);
    const auto frames = decodeNec(irMarks(transmit(steps, count)));
    EXPECT_EQ(frames.size(), 1u);
    EXPECT_EQ(describe(frames[0]), "NEC address 04 command 08");
}

TEST_CASE("extended address and the repeat code") {
    IrRemoteStep steps[irRemoteMaxSteps];
    int count = irRemoteNecFrame(0x1234, 1, 0xA5, steps);
    auto bytes = transmit(steps, count);
    count = irRemoteNecRepeat(steps);
    auto repeat = transmit(steps, count);
    const double shift = bytes.back().end + 0.040;
    for (auto &byte : repeat) {
        byte.end += shift;
        bytes.push_back(byte);
    }
    const auto frames = decodeNec(irMarks(bytes));
    EXPECT_EQ(frames.size(), 2u);
    EXPECT_EQ(describe(frames[0]), "NEC address 1234 command A5");
    EXPECT_EQ(describe(frames[1]), "NEC repeat");
}

TEST_SUIT_END
