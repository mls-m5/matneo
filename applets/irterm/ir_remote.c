#include "ir_remote.h"

uint32_t irRemoteMarkBits(uint32_t micros) {
    /* The nearest odd number to x = micros x baud / 1e6 is 2 floor(x / 2) + 1;
     * micros x baud fits 32 bits up to 55 ms. */
    const uint32_t bits = micros * irRemoteBaud / 1000000;
    return 2 * (bits / 2) + 1;
}

int irRemoteMarkBytes(uint32_t bits, uint8_t *out, int capacity) {
    /* Last byte by the bit time of its last lit bit (start bit = 0, data bit
     * n = n + 1; lit = a 0 bit): 1 -> FF, 3 -> FD, 5 -> F5, 7 -> D5, 9 -> 55. */
    static const uint8_t last[5] = {0xFF, 0xFD, 0xF5, 0xD5, 0x55};
    if (!(bits & 1)) ++bits;
    const uint32_t full = (bits - 1) / 10;
    const uint32_t rest = bits - 10 * full; /* 1, 3, 5, 7 or 9 */
    int count = 0;
    for (uint32_t i = 0; i < full && count < capacity; ++i) out[count++] = 0x55;
    if (count < capacity) out[count++] = last[rest / 2];
    return count;
}

uint32_t irRemoteTailBits(uint32_t bits) {
    if (!(bits & 1)) ++bits;
    return 10 - (bits - 10 * ((bits - 1) / 10));
}

int irRemoteNecFrame(uint16_t address, int extended, uint8_t command, IrRemoteStep *steps) {
    const uint32_t low = (uint8_t)address;
    const uint32_t high = extended ? (uint8_t)(address >> 8) : (uint8_t)~low;
    const uint32_t data = low | high << 8 | (uint32_t)command << 16 | (uint32_t)(uint8_t)~command << 24;
    int n = 0;
    steps[n].markMicros = 9000;
    steps[n++].spaceMicros = 4500;
    for (int bit = 0; bit < 32; ++bit) {
        steps[n].markMicros = 562;
        steps[n++].spaceMicros = (data >> bit) & 1 ? 1687 : 562;
    }
    steps[n].markMicros = 562;
    steps[n++].spaceMicros = 0;
    return n;
}

int irRemoteNecRepeat(IrRemoteStep *steps) {
    steps[0].markMicros = 9000;
    steps[0].spaceMicros = 2250;
    steps[1].markMicros = 562;
    steps[1].spaceMicros = 0;
    return 2;
}
