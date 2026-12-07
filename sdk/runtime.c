/* Helper functions gcc calls for the 68000, which has no 32-bit multiply or
 * divide instruction. The toolchain's libgcc is built for the 68040 (it uses
 * bsr.l), so the SDK brings its own. Also memcpy, memmove, memset and memcmp,
 * which gcc may call for structure copies. See docs/applet-sdk.md.
 * Built with -fno-tree-loop-distribute-patterns so the loops below do not
 * turn into calls to themselves. */
#include <stddef.h>
#include <stdint.h>

#include <neo/applet.h>
#include <neo/syscalls.h>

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

/* Whether OS service `slot` (the A-line word 0xA000 + 4 x slot) is
 * implemented on the running OS (docs/applet-api.md). The OS dispatches
 * A-line words through the Line-A vector (RAM $28). In the Neo's OS 3.x that
 * handler is
 *     movea.l 2(sp),a0; move.w (a0),d0; andi.l #MASK,d0; lea TABLE.l,a0; ...
 * (OS 3.14: $4266D8, table $44F092; AS3000 3.01 uses the mask $3FC), and an
 * unused slot holds 0 (betawise: RasterOp, slot 19, in the Neo 3.01 image).
 * Anything that does not look exactly like that answers "not available". */
int neo_syscall_available(uint32_t slot) {
    uint32_t vector = 0x28; /* the Line-A vector; hidden from gcc, which treats low addresses as null */
    __asm__("" : "+d"(vector));
    const uint32_t handler = *(const volatile uint32_t *)vector;
    const uint32_t flashStart = 0x00400000u;
    const uint32_t flashEnd = 0x00800000u;
    if ((handler & 1) || handler < flashStart || handler >= flashEnd - 18) return 0;
    const volatile uint16_t *code = (const volatile uint16_t *)handler;
    if (code[0] != 0x206F || code[1] != 0x0002 || code[2] != 0x3010 || code[3] != 0x0280 || code[4] != 0x0000 ||
        (code[5] != 0x07FC && code[5] != 0x03FC) || code[6] != 0x41F9) {
        return 0;
    }
    const uint32_t mask = code[5];
    const uint32_t table = (uint32_t)code[7] << 16 | code[8];
    if (4 * slot > mask || (table & 1) || table < flashStart || table + mask + 4 > flashEnd) return 0;
    const uint32_t entry = ((const volatile uint32_t *)table)[slot];
    return entry != 0 && !(entry & 1) && entry >= flashStart && entry < flashEnd;
}

/* AppletGetName copies the name from the applet's header (offset 0x18) and
 * leaves A0 on the name's end (OS 3.14 at $439B4C; betawise found the same in
 * Neo 3.01 and 3.21). Taken back by the name's length and checked. */
const struct NeoAppletHeader *neo_applet_header(uint32_t index) {
    char name[40];
    for (int i = 0; i < 40; ++i) name[i] = 0;
    const uint32_t end = _neo_AppletGetNameEnd(index, name);
    if (!end) return 0;
    uint32_t length = 0;
    while (length < 36 && name[length]) ++length;
    const uint32_t address = end - length - 0x18;
    if ((address & 1) || address < 0x00400000u || address >= 0x00800000u) return 0;
    const struct NeoAppletHeader *header = (const struct NeoAppletHeader *)address;
    if (header->signature != 0xC0FFEEADu) return 0;
    for (uint32_t i = 0; i < length; ++i) {
        if (header->name[i] != name[i]) return 0;
    }
    return header;
}
