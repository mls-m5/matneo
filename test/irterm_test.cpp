#include "../applets/irterm/received_text.h"
#include "mls-unit-test/unittest.h"

#include <string>

namespace {

struct Rows {
    std::string older;
    std::string newest;
};

Rows layout(const uint8_t *ring, uint32_t capacity, uint32_t count) {
    char rows[2][receivedColumns + 1];
    int lengths[2];
    receivedTextRows(ring, capacity, count, rows, lengths);
    return {std::string(rows[0], static_cast<size_t>(lengths[0])), std::string(rows[1], static_cast<size_t>(lengths[1]))};
}

} // namespace

TEST_SUIT_BEGIN(IrTerminal)

TEST_CASE("received text: CR LF, CR and LF start one row each") {
    const std::string bytes = "ab\r\ncd\ref\ngh";
    const auto rows = layout(reinterpret_cast<const uint8_t *>(bytes.data()), 256, static_cast<uint32_t>(bytes.size()));
    EXPECT_EQ(rows.older, std::string("ef"));
    EXPECT_EQ(rows.newest, std::string("gh"));
}

TEST_CASE("received text: control bytes show as dots, long rows wrap") {
    std::string bytes(45, 'x');
    bytes += "\x01\x7f";
    const auto rows = layout(reinterpret_cast<const uint8_t *>(bytes.data()), 256, static_cast<uint32_t>(bytes.size()));
    EXPECT_EQ(rows.older, std::string(41, 'x'));
    EXPECT_EQ(rows.newest, std::string("xxxx.."));
}

TEST_CASE("received text: after the ring wraps the rows match an unwrapped buffer") {
    // A ring of 8 holding bytes 2..9 of "ab\ncdefg\r": the oldest byte is an
    // LF and the ring place before it holds the newest byte, a CR. The LF is
    // not taken as the end of a CR LF. (Taking it so only skipped a shift of
    // the still empty rows: the screen was the same either way.)
    const std::string sent = "ab\ncdefg\r";
    uint8_t ring[8];
    for (size_t i = 0; i < sent.size(); ++i) ring[i % 8] = static_cast<uint8_t>(sent[i]);
    const std::string fresh = "\ncdefg\r"; // what a big enough buffer gives for the same bytes
    const auto wrapped = layout(ring, 8, 9);
    const auto expected = layout(reinterpret_cast<const uint8_t *>(fresh.data()), 256, 7);
    EXPECT_EQ(wrapped.older, expected.older);
    EXPECT_EQ(wrapped.newest, expected.newest);
    EXPECT_EQ(wrapped.older, std::string("cdefg"));
}

TEST_SUIT_END
