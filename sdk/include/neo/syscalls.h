#ifndef NEO_SYSCALLS_H
#define NEO_SYSCALLS_H

/* OS services. Each one is a two-byte stub `.word 0xA000 + 4 * n` (an A-line
 * trap the OS dispatches by n), called with the C arguments on the stack.
 * Numbers and meanings are from betawise (os3k/syscall.c and headers, MIT);
 * docs/applet-api.md says which ones matneo has checked and how. Rows and
 * columns are one-based; the system font gives 4 rows of 42 columns.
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
/* 18: copies a one-bit bitmap to the LCD at pixel (x, y): `width` bytes per
 * 8-pixel band, bit 0 = top, a set bit is black; set and clear pixels are
 * both written. */
void DrawBitmap(uint32_t x, uint32_t y, uint32_t width, uint32_t height, const uint8_t *bitmap);
/* 19: a one-bit raster operation on an LCD rectangle (pixels, 264 x 64).
 * NEO_ROP_INVERT needs no bitmap (pass 0). The system font's text cells are
 * 6 x 16 pixels, column 1 at x = 12 (matneo Edit draws selections this way). */
enum { NEO_ROP_INVERT = 2, NEO_ROP_WHITE = 5, NEO_ROP_BLACK = 6 };
/* RasterOp is not in every OS: slot 19 is empty in the Neo 3.01 (2006-era)
 * image. Check with neo_syscall_available(NEO_SYSCALL_RASTER_OP) first. */
enum { NEO_SYSCALL_DRAW_BITMAP = 18, NEO_SYSCALL_RASTER_OP = 19 };
void RasterOp(uint32_t x, uint32_t y, uint32_t width, uint32_t height, uint8_t *bitmap, uint32_t rop);
uint32_t _neo_WaitForKey(void);                           /* 34 */
uint32_t _neo_GetKey(uint32_t processSpecialKeys);        /* 37 */
void DrainKeyBuffer(void);                                /* 38 */
uint32_t _neo_IsKeyReady(void);                           /* 39 */
void ScanKeyboard(void); /* 41: one pass of the OS's keyboard scan; can take up to 0.5 s */
uint32_t _neo_IsKeyDownNow(void);                         /* 44 */
uint32_t _neo_IsMatrixKeyDown(uint32_t position);         /* 45 */
uint32_t _neo_GetKeyReleaseEvents(void);                  /* 51 */
/* 52: with release events on, the OS also queues key releases (event |
 * NEO_KEY_UP) and its event loop passes every key event to the applet as
 * MSG_KEY instead of translating typing keys to MSG_CHAR (OS 3.14 at
 * $417C4C: the loop tests this flag before translating). */
void SetKeyReleaseEvents(uint32_t enabled);
void SleepCentiseconds(uint32_t centiseconds);            /* 53 */
uint32_t GetUptimeSeconds(void);                          /* 55: from the RTC */
uint32_t GetUptimeCentiseconds(void);                     /* 56 */
uint32_t GetUptimeMilliseconds(void);                     /* 57: the OS tick (about 1 ms) */

/* Battery and power (docs/hardware.md, Power). */
void RefreshBatteryMeasurements(void);                    /* 72: measure now */
uint32_t GetBatteryDischargePercent(void);                /* 74: 0 = full, 100 = empty */
uint32_t GetBatteryMillivolts(void);                      /* 75 */
uint32_t _neo_IsIdleSleepEnabled(void);                   /* 93 */
void SetIdleSleepEnabled(uint32_t enabled);               /* 94: CPU stop when idle */
uint32_t _neo_IsAutoPowerOffEnabled(void);                /* 95 */
void SetAutoPowerOffEnabled(uint32_t enabled);            /* 96 */
uint32_t _neo_GetAutoPowerOffMinutes(void);               /* 97 */

/* Files (services 100-127). Each applet has its own folder of files in the
 * OS's RAM file system; the OS selects it while the applet runs. Ids are
 * 1..127, results below 0 are errors. Lengths in bytes. See betawise
 * os3k/os3k_file.h for the details and docs/editor.md for how matneo Edit
 * uses them (like AlphaWord: eight files tagged with the File 1-8 key codes). */
enum { NEO_FILE_SEEK_START = 0, NEO_FILE_SEEK_CURRENT = 1, NEO_FILE_SEEK_END = 2 };
enum { NEO_FILE_WRITE_APPEND = 1, NEO_FILE_WRITE_INSERT = 2, NEO_FILE_WRITE_OVERWRITE = 3 };
enum { NEO_FILE_OPEN_KEEP_POSITION = 0, NEO_FILE_OPEN_REWIND = 1 };
/* FileSetCurrentLength selector: make the current length the saved length. */
#define NEO_FILE_LENGTH_SAVE_CURRENT (-3)

int32_t FileSeek(uint32_t fileId, int32_t offset, uint32_t origin);                       /* 100 */
int32_t FileTell(uint32_t fileId);                                                      /* 101 */
int32_t FileWriteBuffer(uint32_t fileId, const void *source, uint32_t count, uint32_t mode); /* 102 */
int32_t FileReadBuffer(uint32_t fileId, void *destination, uint32_t count);             /* 103 */
int32_t FileGetCurrentId(void);                                                         /* 106 */
uint32_t FileGetFreeSpace(void);                                                        /* 107 */
int32_t FileQuerySize(uint32_t fileId);                                                 /* 109 */
int32_t FileSetCurrentLength(int32_t lengthOrSelector);                                 /* 110: the current (opened) file */
int32_t FileGetCapacity(uint32_t fileId);                                               /* 111 */
int32_t FileOpen(uint32_t fileId, uint32_t mode);                                       /* 114: makes it current */
void FileClose(void);                                                                   /* 115 */
int32_t FileCreate(uint32_t group, const char *name, uint32_t reserved, uint32_t capacity); /* 122: new id */
int32_t FileDelete(uint32_t fileId);                                                    /* 123 */
uint32_t _neo_FileAccessName(uint32_t fileId, char *name, uint32_t rename);             /* 124 */
int32_t FileAccessTag(uint32_t fileId, uint32_t tag, uint16_t *output);                 /* 125: output 0 sets the tag */
int32_t FileFindByTag(uint32_t tag);                                                    /* 126 */
int32_t FileResolveId(uint32_t idLow, uint32_t idHigh);                                 /* 127 */

/* The OS clipboard, shared with AlphaWord (services 131, 132, 135). Mode 1 =
 * the bytes as stored; 3 = plain text (formatting codes removed). */
enum { NEO_CLIPBOARD_RAW = 1, NEO_CLIPBOARD_PLAIN = 3 };
int32_t ClipboardSet(const void *source, uint32_t count, uint32_t format); /* format: nonzero */
int32_t ClipboardGet(void *destination, uint32_t count, uint32_t mode);
uint32_t ClipboardGetLength(uint32_t mode);

/* Other applets (services 143-145). An applet's index is its place in the
 * OS's applet table (1..31; 0 is the System); it stays the same until the
 * applets change (installing restarts the Neo). */
uint32_t AppletFindById(uint32_t id);                                       /* 143: the index, 0 = not installed */
uint32_t _neo_AppletGetName(uint32_t index, char *name);                    /* 144 */
uint32_t _neo_AppletSendMessage(uint32_t index, uint32_t message, uint32_t param, uint32_t *status); /* 145 */
uint32_t _neo_AppletGetNameEnd(uint32_t index, char *name);

/* Copies applet `index`'s name (name: at least 40 bytes); 0 if there is none. */
static inline int AppletGetName(uint32_t index, char *name) { return (uint8_t)_neo_AppletGetName(index, name) != 0; }
/* Calls applet `index`'s ProcessMessage with its own RAM (the OS sets bit 24
 * of most messages, so a font applet's 2 arrives as 0x01000002). Returns 0 if
 * the applet was not called. */
static inline int AppletSendMessage(uint32_t index, uint32_t message, uint32_t param, uint32_t *status) {
    return (uint8_t)_neo_AppletSendMessage(index, message, param, status) != 0;
}

/* Font applets (docs/file-formats.md#font-applets): message 2 writes a
 * pointer to the font's header to the uint32_t cell that param points to. */
enum { NEO_FONT_MESSAGE_GET = 2 };
struct NeoFontHeader {
    uint8_t height;          /* pixels */
    uint8_t maxWidth;
    uint8_t maxBytes;        /* bytes of the widest glyph */
    uint8_t padding;
    const uint8_t *widths;   /* 256 widths, or 0: every glyph is maxWidth wide */
    const uint16_t *offsets; /* 256 offsets into bitmap, or 0: code x maxBytes */
    const uint8_t *bitmap;   /* glyph of width w: per band of 8 rows w column bytes, bit 0 on top */
};

/* Reads (rename 0, name: 16 bytes) or sets (rename 1) a file's name; 0 on failure. */
static inline int FileAccessName(uint32_t fileId, char *name, int rename) {
    return _neo_FileAccessName(fileId, name, rename != 0) != 0;
}

/* Waits for a key event: key code in the low byte, modifier bits above. */
static inline uint16_t WaitForKey(void) { return (uint16_t)_neo_WaitForKey(); }
/* The oldest key event, or 0 when none is queued. */
static inline uint16_t GetKey(int processSpecialKeys) { return (uint16_t)_neo_GetKey(processSpecialKeys != 0); }
static inline int IsKeyReady(void) { return (uint8_t)_neo_IsKeyReady() != 0; }
/* True while any key is held, read from the matrix (fast, no queue). */
static inline int IsKeyDownNow(void) { return (uint8_t)_neo_IsKeyDownNow() != 0; }
/* A matrix position held now: row (0-15, as in src/keymap.cpp) in the low
 * nibble, column (0-7) in the high one; e.g. Left = row 5 column 7 = 0x75. */
static inline int IsMatrixKeyDown(int row, int column) {
    return (uint8_t)_neo_IsMatrixKeyDown((uint32_t)(column << 4 | row)) != 0;
}
static inline int IsAutoPowerOffEnabled(void) { return (uint8_t)_neo_IsAutoPowerOffEnabled() != 0; }
static inline int IsIdleSleepEnabled(void) { return (uint8_t)_neo_IsIdleSleepEnabled() != 0; }
static inline int GetAutoPowerOffMinutes(void) { return (uint8_t)_neo_GetAutoPowerOffMinutes(); }
static inline int GetKeyReleaseEvents(void) { return (uint8_t)_neo_GetKeyReleaseEvents() != 0; }

/* Whether OS service `slot` exists on the running OS: checks the OS's own
 * dispatch table through the Line-A vector (sdk/runtime.c). 0 when the slot
 * is empty or the dispatcher is not the one it knows. Cheap; call it once. */
int neo_syscall_available(uint32_t slot);

/* The header of installed applet `index` (1..31), or 0. Found through where
 * AppletGetName leaves A0 and checked (signature, name), so an OS that
 * behaves otherwise gives 0 (sdk/runtime.c). */
struct NeoAppletHeader;
const struct NeoAppletHeader *neo_applet_header(uint32_t index);
/* Whether the header's flags mark a font applet (0x30 set, e.g. 0xFF000031). */
enum { NEO_APPLET_FLAGS_FONT = 0x30 };

#endif
