#ifndef NEO_SYSCALLS_H
#define NEO_SYSCALLS_H

/* OS services. Each one is a two-byte stub `.word 0xA000 + 4 * n` (an A-line
 * trap the OS dispatches by n), called with the C arguments on the stack.
 * Numbers and meanings are from betawise (os3k/syscall.c and headers, MIT).
 * Rows and columns are one-based; the Neo screen has 8 text rows.
 *
 * ABI note: this gcc (m68k Linux ABI) expects pointer results in A0, the OS
 * returns everything in D0, so services returning pointers need a wrapper.
 * Small results are declared as uint32_t and masked in inline wrappers.
 */

#include <stdint.h>

enum { NEO_CURSOR_HIDE = 0x0c, NEO_CURSOR_SHOW = 0x0f };

void ClearScreen(void);                                   /* 0: clear, cursor to row 1 column 1 */
void SetCursor(uint32_t row, uint32_t column, uint32_t cursorMode); /* 1 */
void GetCursorPos(uint8_t *row, uint8_t *column);         /* 2 */
void PutStringCentered(uint32_t row, const char *text);   /* 3 */
void PutChar(uint32_t c);                                 /* 4 */
void PutStringRaw(const char *text);                      /* 5: each byte through PutChar */
void SetCursorMode(uint32_t cursorMode);                  /* 6 */
void ClearRowCols(uint32_t row, uint32_t firstColumn, uint32_t lastColumn); /* 8 */
void ClearRows(uint32_t firstRow, uint32_t lastRow);      /* 9 */
void SaveScreen(void);                                    /* 10 */
void RestoreScreen(void);                                 /* 11 */
void PutString(const char *text);                         /* 12: handles '\n' */
uint32_t _neo_WaitForKey(void);                           /* 34 */
uint32_t _neo_GetKey(uint32_t processSpecialKeys);        /* 37 */
void DrainKeyBuffer(void);                                /* 38 */
uint32_t _neo_IsKeyReady(void);                           /* 39 */
uint32_t _neo_GetKeyReleaseEvents(void);                  /* 51 */
/* 52: with release events on, the OS also queues key releases (event |
 * NEO_KEY_UP) and its event loop passes every key event to the applet as
 * MSG_KEY instead of translating typing keys to MSG_CHAR (OS 3.14 at
 * $417C4C: the loop tests this flag before translating). */
void SetKeyReleaseEvents(uint32_t enabled);
void SleepCentiseconds(uint32_t centiseconds);            /* 53 */
uint32_t GetUptimeCentiseconds(void);                     /* 56 */
uint32_t GetUptimeMilliseconds(void);                     /* 57 */

/* Waits for a key event: key code in the low byte, modifier bits above. */
static inline uint16_t WaitForKey(void) { return (uint16_t)_neo_WaitForKey(); }
/* The oldest key event, or 0 when none is queued. */
static inline uint16_t GetKey(int processSpecialKeys) { return (uint16_t)_neo_GetKey(processSpecialKeys != 0); }
static inline int IsKeyReady(void) { return (uint8_t)_neo_IsKeyReady() != 0; }
static inline int GetKeyReleaseEvents(void) { return (uint8_t)_neo_GetKeyReleaseEvents() != 0; }

#endif
