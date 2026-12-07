#include "received_text.h"

static char printable(uint8_t c) {
    if (c < 0x20 || c == 0x7f) return '.';
    return (char)c;
}

void receivedTextRows(const uint8_t *ring, uint32_t capacity, uint32_t count, char rows[2][receivedColumns + 1],
                      int lengths[2]) {
    const uint32_t first = count < capacity ? 0 : count - capacity;
    lengths[0] = lengths[1] = 0;
    for (uint32_t index = first; index < count; ++index) {
        const uint8_t byte = ring[index % capacity];
        /* The LF of a CR LF; the byte before the oldest one is gone (its
         * place in the ring holds the newest byte). */
        if (byte == '\n' && index > first && ring[(index - 1) % capacity] == '\r') continue;
        if (byte == '\r' || byte == '\n' || lengths[1] == receivedColumns) {
            for (int i = 0; i < lengths[1]; ++i) rows[0][i] = rows[1][i];
            lengths[0] = lengths[1];
            lengths[1] = 0;
            if (byte == '\r' || byte == '\n') continue;
        }
        rows[1][lengths[1]++] = printable(byte);
    }
}
