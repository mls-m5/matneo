/* Helper functions gcc calls for the 68000, which has no 32-bit multiply or
 * divide instruction. The toolchain's libgcc is built for the 68040 (it uses
 * bsr.l), so the SDK brings its own. Also memcpy, memmove, memset and memcmp,
 * which gcc may call for structure copies. See docs/applet-sdk.md.
 * Built with -fno-tree-loop-distribute-patterns so the loops below do not
 * turn into calls to themselves. */
#include <stddef.h>
#include <stdint.h>

uint32_t __mulsi3(uint32_t a, uint32_t b);
uint32_t __udivsi3(uint32_t a, uint32_t b);
uint32_t __umodsi3(uint32_t a, uint32_t b);
int32_t __divsi3(int32_t a, int32_t b);
int32_t __modsi3(int32_t a, int32_t b);

uint32_t __mulsi3(uint32_t a, uint32_t b) {
    /* Three 16 x 16 -> 32 multiplies (mulu.w); the high halves' product
     * falls out of 32 bits. */
    const uint16_t aLow = (uint16_t)a, aHigh = (uint16_t)(a >> 16);
    const uint16_t bLow = (uint16_t)b, bHigh = (uint16_t)(b >> 16);
    const uint32_t cross = (uint32_t)(uint16_t)((uint32_t)aHigh * bLow) + (uint32_t)(uint16_t)((uint32_t)aLow * bHigh);
    return (uint32_t)aLow * bLow + (cross << 16);
}

/* Shift-and-subtract division; *remainder receives a % b. Division by zero
 * gives 0xFFFFFFFF with remainder a. */
static uint32_t divide(uint32_t a, uint32_t b, uint32_t *remainder) {
    uint32_t quotient = 0;
    uint32_t rest = 0;
    if (b == 0) {
        *remainder = a;
        return 0xffffffffu;
    }
    for (int bit = 31; bit >= 0; --bit) {
        rest = (rest << 1) | ((a >> bit) & 1u);
        if (rest >= b) {
            rest -= b;
            quotient |= 1u << bit;
        }
    }
    *remainder = rest;
    return quotient;
}

uint32_t __udivsi3(uint32_t a, uint32_t b) {
    uint32_t rest;
    return divide(a, b, &rest);
}

uint32_t __umodsi3(uint32_t a, uint32_t b) {
    uint32_t rest;
    divide(a, b, &rest);
    return rest;
}

int32_t __divsi3(int32_t a, int32_t b) {
    uint32_t rest;
    const uint32_t quotient = divide(a < 0 ? 0u - (uint32_t)a : (uint32_t)a, b < 0 ? 0u - (uint32_t)b : (uint32_t)b, &rest);
    return (a < 0) != (b < 0) ? (int32_t)(0u - quotient) : (int32_t)quotient;
}

int32_t __modsi3(int32_t a, int32_t b) {
    uint32_t rest;
    divide(a < 0 ? 0u - (uint32_t)a : (uint32_t)a, b < 0 ? 0u - (uint32_t)b : (uint32_t)b, &rest);
    return a < 0 ? (int32_t)(0u - rest) : (int32_t)rest;
}

void *memcpy(void *destination, const void *source, size_t count) {
    uint8_t *to = destination;
    const uint8_t *from = source;
    while (count--) *to++ = *from++;
    return destination;
}

void *memmove(void *destination, const void *source, size_t count) {
    uint8_t *to = destination;
    const uint8_t *from = source;
    if (to < from) {
        while (count--) *to++ = *from++;
    }
    else {
        while (count--) to[count] = from[count];
    }
    return destination;
}

void *memset(void *destination, int value, size_t count) {
    uint8_t *to = destination;
    while (count--) *to++ = (uint8_t)value;
    return destination;
}

int memcmp(const void *a, const void *b, size_t count) {
    const uint8_t *x = a;
    const uint8_t *y = b;
    for (; count; --count, ++x, ++y) {
        if (*x != *y) return *x < *y ? -1 : 1;
    }
    return 0;
}
