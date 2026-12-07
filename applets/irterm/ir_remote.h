#ifndef IR_REMOTE_H
#define IR_REMOTE_H

/* Consumer infrared (TV remote) frames as UART 2 bytes (docs/ir-hardware.md).
 * With IrDA off and TXPOL set the TX line idles low (LED off) and a 0 bit
 * drives it high. At 76762 baud (UBAUD2 $0026) the byte $55 then gives five
 * 13 us pulses 26 us apart: a 38.4 kHz carrier. A mark of N bit times (odd)
 * is full $55 bytes plus one shorter last byte; spaces are the idle line,
 * timed by the sender. Portable C: the applet and a host test share it. */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    irRemoteBaud = 76762, /* 33161216 / 16 / 27 */
    irRemoteUbaud = 0x0026,
    irRemoteMaxSteps = 34, /* an NEC frame: header, 32 bits, the final burst */
};

typedef struct IrRemoteStep {
    uint32_t markMicros;  /* carrier on */
    uint32_t spaceMicros; /* carrier off after it (0 = end) */
} IrRemoteStep;

/* Bit times for a mark of `micros`, rounded to the nearest odd count (a
 * mark always ends with a lit bit). */
uint32_t irRemoteMarkBits(uint32_t micros);
/* The bytes for a mark of `bits` (odd); returns their count (at most
 * capacity). */
int irRemoteMarkBytes(uint32_t bits, uint8_t *out, int capacity);
/* Unlit bit times at the end of the mark's last byte (part of the space). */
uint32_t irRemoteTailBits(uint32_t bits);

/* NEC: 9 ms burst, 4.5 ms space, then address, ~address (or the high
 * address byte when extended), command, ~command, LSB first: 562.5 us bursts
 * with 562.5 us (0) or 1687.5 us (1) spaces; a final burst. Returns the step
 * count. */
int irRemoteNecFrame(uint16_t address, int extended, uint8_t command, IrRemoteStep *steps);
/* The NEC repeat code: 9 ms burst, 2.25 ms space, a final burst. */
int irRemoteNecRepeat(IrRemoteStep *steps);

#ifdef __cplusplus
}
#endif

#endif
