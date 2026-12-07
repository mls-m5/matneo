/* IR Terminal's text view of the received bytes (docs/ir-terminal.md),
 * portable C so the host tests can check it. */
#ifndef MATNEO_IRTERM_RECEIVED_TEXT_H
#define MATNEO_IRTERM_RECEIVED_TEXT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { receivedColumns = 41 };

/* Lays out the bytes still in the ring buffer `ring` (`capacity` bytes, of
 * `count` received in all; byte i is at ring[i % capacity]) as the last two
 * rows of text: CR, LF or CR LF start a new row, other control bytes show as
 * '.'. rows[1] is the newest row. Rows are not terminated. */
void receivedTextRows(const uint8_t *ring, uint32_t capacity, uint32_t count, char rows[2][receivedColumns + 1],
                      int lengths[2]);

#ifdef __cplusplus
}
#endif

#endif
