#ifndef NEO_APPLET_H
#define NEO_APPLET_H

/* Neo SmartApplet header, entry point and messages. See docs/applet-sdk.md.
 * Facts about the header and the messages are from betawise
 * (https://github.com/isotherm/betawise, os3k/os3k_applet.h, MIT).
 */

#include <stdint.h>

/* Messages passed to ProcessMessage (a subset). */
enum {
    MSG_IDLE = 0x00,
    MSG_INIT = 0x18,      /* first call: crt0 sets up the applet RAM first */
    MSG_SETFOCUS = 0x19,  /* the applet is opened */
    MSG_KILLFOCUS = 0x1a, /* the applet is left */
    MSG_REFRESH = 0x1b,
    MSG_CHAR = 0x20, /* param: translated character */
    MSG_KEY = 0x21,  /* param: 16-bit key event word */
    MSG_GET_ID = 0x26,
    /* USB keyboard mode (the cable to a computer); param is a NeoUsbRequest *.
     * From betawise research/usb/native-usb.md, checked in matneo. */
    MSG_USB_PLUG = 0x30001,      /* reply 0x11: no stock "Attached to..." screen */
    MSG_USB_SEND_POLL = 0x30007, /* the key queue drained: reply 3 with more keys */
    MSG_USB_SEND_DRAINED = 0x30008,
    MSG_USB_UNPLUG = 0x3000C,
    MSG_USB_KEY_DOWN = 0x3001E,  /* input: the key event; reply 0 passes it to the computer */
    MSG_USB_KEY_UP = 0x3001F,
};

/* Replies in USB keyboard mode: 3 = the output holds 16-bit key events
 * (logical key | modifiers) that the OS types as keyboard reports by key
 * position; 6 = the output is text the OS types with its US tables. */
enum { NEO_USB_REPLY_KEYS = 3, NEO_USB_REPLY_TEXT = 6, NEO_USB_REPLY_NO_SCREEN = 0x11 };

/* The request of the USB messages (20 bytes; the OS owns the buffers). */
struct NeoUsbRequest {
    uint32_t inputLength;
    const void *input; /* key messages: the big-endian 16-bit key event */
    uint32_t outputCapacity;
    uint32_t outputLength; /* set by the applet for replies 3 and 6 */
    void *output;
};

/* The applet's message handler, called by crt0 for every message. Write the
 * reply (normally 0) to *status. */
void ProcessMessage(uint32_t message, uint32_t param, uint32_t *status);

/* The 0x94-byte header at the start of the flash image. */
struct NeoAppletHeader {
    uint32_t signature;      /* 0x00 0xC0FFEEAD */
    uint32_t romSize;        /* 0x04 image size with header and footer (filled in by the pack tool) */
    uint32_t ramSize;        /* 0x08 applet RAM in bytes (filled in by the pack tool) */
    uint32_t settingsOffset; /* 0x0C */
    uint32_t flags;          /* 0x10 high byte 0xFF */
    uint16_t id;             /* 0x14 applet id */
    uint8_t headerVersion;   /* 0x16 1 */
    uint8_t fileCount;       /* 0x17 */
    char name[36];           /* 0x18 */
    uint8_t versionMajor;    /* 0x3C */
    uint8_t versionMinor;    /* 0x3D */
    char versionRevision;    /* 0x3E */
    uint8_t languageId;      /* 0x3F 1 = en-US, 2 = en-GB */
    char info[60];           /* 0x40 */
    uint32_t minManagerVersion; /* 0x7C */
    uint32_t fileSpace;         /* 0x80 */
    void (*entry)(void);        /* 0x84 offset of the entry point */
    uint32_t reserved[3];       /* 0x88 0, 1, 2 */
};

void _neo_entry(void);

#define NEO_APPLET_FLAG_HIDDEN 0x001

/* Replies written to *status. NEO_REPLY_LEAVE makes the OS's event loop leave
 * the applet (OS 3.14, reply 7 handled at $417B50), as Esc in AlphaWord. */
enum { NEO_REPLY_NONE = 0, NEO_REPLY_LEAVE = 7 };

/* Declares the applet header:
 *   NEO_APPLET(0xA180, "Hello", "matneo SDK example", 1, 0);
 */
#define NEO_APPLET(appletId, appletName, appletInfo, major, minor)                                                    \
    const struct NeoAppletHeader _neo_header __attribute__((section(".neo.header"), used)) = {                       \
        .signature = 0xC0FFEEAD,                                                                                     \
        .flags = 0xFF000000,                                                                                         \
        .id = (appletId),                                                                                            \
        .headerVersion = 1,                                                                                          \
        .name = appletName,                                                                                          \
        .versionMajor = (major),                                                                                     \
        .versionMinor = (minor),                                                                                     \
        .versionRevision = ' ',                                                                                      \
        .languageId = 1,                                                                                             \
        .info = appletInfo,                                                                                          \
        .entry = _neo_entry,                                                                                         \
        .reserved = {0, 1, 2},                                                                                       \
    }

#endif
