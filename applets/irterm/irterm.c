/* IR Terminal: sends typed text over the Neo's infrared port and shows what
 * arrives, as text or hex (docs/ir-terminal.md). It drives UART 2 of the
 * DragonBall VZ directly, in IrDA SIR mode like the OS, polling it on the OS's
 * idle messages, and puts the OS's register values back when it is left. */
#include "../editor/keyboard_layout.h"
#include "ir_remote.h"
#include "received_text.h"

#include <neo/applet.h>
#include <neo/syscalls.h>

NEO_APPLET(0xFF72, "IR Terminal", "Send and receive bytes over infrared", 0, 1);

/* UART 2 registers (MC68VZ328UM chapter 14). */
#define REG16(address) (*(volatile uint16_t *)(address))
#define USTCNT2 REG16(0xFFFFF910)
#define UBAUD2 REG16(0xFFFFF912)
#define URX2 REG16(0xFFFFF914)
#define UTX2 REG16(0xFFFFF916)
#define UTX2_DATA (*(volatile uint8_t *)0xFFFFF917)
#define UMISC2 REG16(0xFFFFF918)
#define NIPR2 REG16(0xFFFFF91A)
/* Timer 2 (MC68VZ328UM chapter 12): read only, as a time base for remote mode. */
#define TCTL2 REG16(0xFFFFF610)
#define TPRER2 REG16(0xFFFFF612)
#define TCMP2 REG16(0xFFFFF614)
#define TCN2 REG16(0xFFFFF618)

enum {
    /* USTCNT: UART, receiver and transmitter on, 8 data bits, no interrupts. */
    ustcntOn = 0xE100,
    urxDataReady = 0x2000,
    utxFifoEmpty = 0x8000,
    utxAvailable = 0x2000,
    utxBusy = 0x0400,
    /* UMISC, as the OS sets it for IrDA: RTSCONT, IRDAEN, RXPOL; RTS, TXPOL clear. */
    umiscRts = 0x0080,
    umiscRtsControl = 0x0040,
    umiscIrda = 0x0020,
    umiscRxPolarity = 0x0008,
    umiscTxPolarity = 0x0004,
    niprValue = 0x0320, /* as the OS (PRESEL off) */
};

/* UBAUD for each rate at the 33.16 MHz system clock:
 * clock / (65 - prescaler) / 2^divide / 16 (all within 0.1 %). */
static const struct {
    uint16_t ubaud;
    const char *name;
} rates[] = {
    {0x0326, "9600"}, {0x0226, "19200"}, {0x0126, "38400"}, {0x001D, "57600"}, {0x002F, "115200"},
};
enum { rateCount = sizeof rates / sizeof rates[0] };

enum {
    columns = receivedColumns, /* see docs/editor.md: the 42nd column moves the OS cursor */
    inputCapacity = 120,
    receiveCapacity = 256,
    transmitCapacity = 256,
};

/* Settings and buffers live in the applet RAM, so they survive leaving. */
static int rate = 0;
static int keyMode = 0;   /* 0: send a line on Enter, 1: send every key */
static int hexView = 0;   /* show received bytes as hex */
static int hexInput = 0;  /* line mode: the line is hex digits */
static int raw = 0;       /* IrDA framing off (NRZ) */
static int crlf = 1;      /* line mode: append CR LF */
static int remote = 0;    /* Cmd-R: lines are NEC remote codes (docs/ir-hardware.md) */
static char remoteMessage[24];
static KeyboardLayout layout = LAYOUT_US;

static char input[inputCapacity + 1];
static int inputLength = 0;
static uint8_t received[receiveCapacity]; /* ring buffer */
static uint32_t receivedCount = 0;        /* total, the ring holds the last ones */
static uint8_t transmitQueue[transmitCapacity];
static int transmitHead = 0;
static int transmitLength = 0;
static uint32_t sentCount = 0;
static const char *message = 0;

static uint16_t savedUstcnt, savedUbaud, savedUmisc, savedNipr;
static int savedReleaseEvents = 0;
static int active = 0;

/* --------------------------------------------------------------- UART */

static void uartSetup(void) {
    USTCNT2 = 0;
    UBAUD2 = rates[rate].ubaud;
    NIPR2 = niprValue;
    uint16_t misc = (uint16_t)(savedUmisc & ~(umiscRts | umiscTxPolarity | umiscIrda | umiscRxPolarity));
    misc |= umiscRtsControl;
    if (!raw) misc |= umiscIrda | umiscRxPolarity;
    UMISC2 = misc;
    USTCNT2 = ustcntOn;
    while (URX2 & urxDataReady) {
    } /* drop old bytes */
}

static void uartWaitSent(void) {
    const uint32_t start = GetUptimeMilliseconds();
    while ((transmitLength || !(UTX2 & utxFifoEmpty) || (UTX2 & utxBusy)) &&
           GetUptimeMilliseconds() - start < 500) {
        while (transmitLength && (UTX2 & utxAvailable)) {
            UTX2_DATA = transmitQueue[transmitHead];
            transmitHead = (transmitHead + 1) % transmitCapacity;
            --transmitLength;
            ++sentCount;
        }
    }
}

static void uartRestore(void) {
    uartWaitSent();
    USTCNT2 = 0;
    UBAUD2 = savedUbaud;
    NIPR2 = savedNipr;
    UMISC2 = savedUmisc;
    USTCNT2 = savedUstcnt;
}

/* Moves bytes between the queues and the FIFOs; true when something arrived. */
static int uartPoll(void) {
    int arrived = 0;
    for (int i = 0; i < 64; ++i) {
        const uint16_t word = URX2; /* reading the data byte takes it */
        if (!(word & urxDataReady)) break;
        received[receivedCount % receiveCapacity] = (uint8_t)word;
        ++receivedCount;
        arrived = 1;
    }
    while (transmitLength && (UTX2 & utxAvailable)) {
        UTX2_DATA = transmitQueue[transmitHead];
        transmitHead = (transmitHead + 1) % transmitCapacity;
        --transmitLength;
        ++sentCount;
    }
    return arrived;
}

static void queueByte(uint8_t byte) {
    if (transmitLength >= transmitCapacity) {
        message = "Send queue full";
        return;
    }
    transmitQueue[(transmitHead + transmitLength) % transmitCapacity] = byte;
    ++transmitLength;
}

static int hexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void sendLine(void) {
    if (hexInput) {
        int high = -1;
        for (int i = 0; i < inputLength; ++i) {
            const int digit = hexDigit(input[i]);
            if (digit < 0) continue; /* spaces and other separators */
            if (high < 0) {
                high = digit;
            }
            else {
                queueByte((uint8_t)(high << 4 | digit));
                high = -1;
            }
        }
        if (high >= 0) queueByte((uint8_t)high);
    }
    else {
        for (int i = 0; i < inputLength; ++i) queueByte((uint8_t)input[i]);
        if (crlf) {
            queueByte('\r');
            queueByte('\n');
        }
    }
    inputLength = 0;
}

/* ---------------------------------------------------------- remote mode */

/* Timer 2 as the time base for the spaces: the OS runs it on CLK32 (TCTL2
 * $0099, TPRER2 0, TCMP2 $3FFF in OS 3.14), so TCN2 counts every 30.5 us; it
 * is only read. 0 when it is set up differently (then the millisecond uptime
 * is used, rounded up). */
static uint32_t clock32Period(void) {
    const uint16_t control = TCTL2;
    if (!(control & 0x0001) || !(control & 0x0008) || (TPRER2 & 0xFF)) return 0;
    return (control & 0x0100) ? 0x10000u : (uint32_t)TCMP2 + 1;
}

/* Sends marks and spaces: UART 2 in NRZ with TXPOL set (idle low = LED off,
 * a 0 bit lights it) at 76762 baud, so $55 is a 38.4 kHz carrier; a space is
 * the idle line, timed from the end of the mark's last lit bit. Everything is
 * computed first: a software division on the 68000 takes tens of
 * microseconds. Depends on the Neo's transceiver passing 13 us pulses
 * (docs/ir-hardware.md). */
static void sendRemote(const IrRemoteStep *steps, int count) {
    static uint8_t bytes[400];
    int first[irRemoteMaxSteps + 1];
    uint32_t wait[irRemoteMaxSteps];
    const uint32_t period = clock32Period();
    int total = 0;
    for (int s = 0; s < count; ++s) {
        const uint32_t bits = irRemoteMarkBits(steps[s].markMicros);
        first[s] = total;
        total += irRemoteMarkBytes(bits, bytes + total, (int)sizeof bytes - total);
        /* The last byte's unlit bits after the mark are already part of the space. */
        const uint32_t tail = irRemoteTailBits(bits) * 1000000u / irRemoteBaud;
        const uint32_t micros = steps[s].spaceMicros > tail ? steps[s].spaceMicros - tail : 0;
        wait[s] = period ? (micros * 128 + 1953) / 3906 /* x 32768 / 1e6 */ : (micros + 999) / 1000;
    }
    first[count] = total;

    uartWaitSent();
    USTCNT2 = 0;
    UBAUD2 = irRemoteUbaud;
    NIPR2 = niprValue;
    UMISC2 = (uint16_t)((savedUmisc & ~(umiscRts | umiscTxPolarity | umiscIrda | umiscRxPolarity)) | umiscRtsControl |
                        umiscTxPolarity);
    USTCNT2 = 0xA100; /* UART and transmitter on, receiver off */
    for (int s = 0; s < count; ++s) {
        for (int i = first[s]; i < first[s + 1]; ++i) {
            while (!(UTX2 & utxAvailable)) {
            }
            UTX2_DATA = bytes[i];
        }
        if (!steps[s].spaceMicros) break;
        while (!(UTX2 & utxFifoEmpty) || (UTX2 & utxBusy)) {
        }
        if (period) {
            const uint32_t start = TCN2;
            for (;;) {
                const uint32_t now = TCN2;
                if ((now >= start ? now - start : now + period - start) >= wait[s]) break;
            }
        }
        else {
            const uint32_t start = GetUptimeMilliseconds();
            while (GetUptimeMilliseconds() - start < wait[s]) {
            }
        }
    }
    while (!(UTX2 & utxFifoEmpty) || (UTX2 & utxBusy)) {
    }
    uartSetup();
}

static void putHex(char *text, uint32_t value, int digits) {
    static const char hex[] = "0123456789ABCDEF";
    for (int i = digits - 1; i >= 0; --i) *text++ = hex[(value >> (4 * i)) & 15];
}

/* "AA CC" (address, command), "AAAA CC" (extended address) or empty (the
 * repeat code). */
static void sendRemoteLine(void) {
    uint32_t value = 0;
    int digits = 0;
    for (int i = 0; i < inputLength; ++i) {
        const int digit = hexDigit(input[i]);
        if (digit < 0) continue;
        value = value << 4 | (uint32_t)digit;
        ++digits;
    }
    IrRemoteStep steps[irRemoteMaxSteps];
    if (digits == 0) {
        sendRemote(steps, irRemoteNecRepeat(steps));
        message = "sent NEC repeat";
    }
    else if (digits == 4 || digits == 6) {
        const uint16_t address = (uint16_t)(value >> 8);
        const uint8_t command = (uint8_t)value;
        sendRemote(steps, irRemoteNecFrame(address, digits == 6, command, steps));
        char *text = remoteMessage;
        const char prefix[] = "sent NEC ";
        for (const char *c = prefix; *c; ++c) *text++ = *c;
        putHex(text, address, digits == 6 ? 4 : 2);
        text += digits == 6 ? 4 : 2;
        *text++ = ' ';
        putHex(text, command, 2);
        text[2] = 0;
        message = remoteMessage;
    }
    else {
        message = "type AA CC, AAAA CC or nothing";
        return;
    }
    inputLength = 0;
}

/* --------------------------------------------------------------- screen */

static int append(char *line, int at, const char *text) {
    while (*text && at < columns) line[at++] = *text++;
    return at;
}

static int appendNumber(char *line, int at, uint32_t value) {
    char digits[11];
    int count = 0;
    do {
        digits[count++] = (char)('0' + value % 10);
        value /= 10;
    } while (value);
    while (count && at < columns) line[at++] = digits[--count];
    return at;
}

static void putRow(int row, char *line, int length) {
    while (length < columns) line[length++] = ' ';
    line[columns] = 0;
    SetCursor((uint32_t)row, 1, NEO_CURSOR_HIDE);
    PutStringRaw(line);
}

/* Rows 1-2: the received bytes, the newest at the end of row 2. */
static void drawReceived(void) {
    char rows[2][columns + 1];
    int lengths[2] = {0, 0};
    const uint32_t available = receivedCount < receiveCapacity ? receivedCount : receiveCapacity;
    if (hexView) {
        const uint32_t perRow = columns / 3; /* "41 " */
        uint32_t count = available < 2 * perRow ? available : 2 * perRow;
        uint32_t index = receivedCount - count;
        static const char digits[] = "0123456789ABCDEF";
        for (int row = 0; row < 2; ++row) {
            for (uint32_t i = 0; i < perRow && count; ++i, --count, ++index) {
                const uint8_t byte = received[index % receiveCapacity];
                rows[row][lengths[row]++] = digits[byte >> 4];
                rows[row][lengths[row]++] = digits[byte & 15];
                rows[row][lengths[row]++] = ' ';
            }
        }
    }
    else {
        receivedTextRows(received, receiveCapacity, receivedCount, rows, lengths);
    }
    putRow(1, rows[0], lengths[0]);
    putRow(2, rows[1], lengths[1]);
}

/* Row 3: "> " and the end of the input line. */
static void drawInput(int *cursorColumn) {
    char line[columns + 1];
    int at = append(line, 0, remote ? "nec>" : hexInput ? "x>" : ">");
    line[at++] = ' ';
    const int room = columns - at - 1;
    const int start = inputLength > room ? inputLength - room : 0;
    for (int i = start; i < inputLength; ++i) line[at++] = input[i];
    *cursorColumn = at + 1;
    putRow(3, line, at);
}

static void drawStatus(void) {
    char line[columns + 1];
    int at = append(line, 0, remote ? "NEC 38k" : rates[rate].name);
    at = append(line, at, remote ? " " : raw ? " raw " : " IrDA ");
    at = append(line, at, keyMode ? "keys " : "line ");
    at = append(line, at, layoutName(layout));
    at = append(line, at, " ");
    if (message) {
        at = append(line, at, message);
        message = 0;
    }
    else {
        at = append(line, at, "tx ");
        at = appendNumber(line, at, sentCount);
        at = append(line, at, " rx ");
        at = appendNumber(line, at, receivedCount);
    }
    putRow(4, line, at);
}

static void draw(void) {
    SetCursorMode(NEO_CURSOR_HIDE);
    int cursorColumn = 1;
    drawReceived();
    drawInput(&cursorColumn);
    drawStatus();
    SetCursor(3, (uint32_t)cursorColumn, NEO_CURSOR_SHOW);
}

/* The OS sends MSG_IDLE only about six times a second, while the receive
 * FIFO holds 64 bytes (67 ms at 9600 baud, 5.6 ms at 115200), so bytes would
 * be lost between two idle messages. The applet therefore keeps polling until
 * a key is held (read from the matrix; the OS's ScanKeyboard can take 0.5 s)
 * and gives the CPU back to the OS, which scans the keyboard in its own loop
 * and queues the key. It redraws
 * when the line has been quiet for 30 ms, so drawing does not hold up a
 * burst. While it polls, the OS's idle work (auto power-off) waits. */
static void pollWhileIdle(void) {
    /* While a key is held and for 100 ms after, return at once: the OS scans
     * the keyboard in its loop and must see the key go up, or a second press
     * of the same key looks like holding it. */
    static uint32_t lastKeyDown = 0;
    if (IsKeyDownNow()) {
        lastKeyDown = GetUptimeMilliseconds();
        if (!lastKeyDown) lastKeyDown = 1;
        uartPoll();
        return;
    }
    if (lastKeyDown) {
        if (GetUptimeMilliseconds() - lastKeyDown < 100) {
            uartPoll();
            return;
        }
        lastKeyDown = 0;
    }
    uint32_t lastArrival = 0;
    int changed = 0;
    while (!IsKeyDownNow() && !IsKeyReady()) {
        const uint32_t now = GetUptimeMilliseconds();
        if (uartPoll()) {
            changed = 1;
            lastArrival = now;
        }
        if (changed && now - lastArrival >= 30) {
            draw();
            changed = 0;
        }
    }
    if (changed) draw();
}

/* --------------------------------------------------------------- keys */

/* Cmd combinations; the letters by their logical key codes. */
enum { keyB = 0x4E, keyH = 0x11, keyI = 0x1C, keyL = 0x13, keyM = 0x46, keyN = 0x4F, keyX = 0x42, keyK = 0x12, keyR = 0x23 };

static uint32_t handleKey(uint16_t event) {
    if (event & NEO_MOD_KEY_UP) return NEO_REPLY_NONE;
    const uint8_t key = (uint8_t)event;
    if (event & NEO_MOD_CMD) {
        switch (key) {
        case keyB:
            rate = (rate + 1) % rateCount;
            uartWaitSent();
            uartSetup();
            break;
        case keyI:
            raw = !raw;
            uartWaitSent();
            uartSetup();
            break;
        case keyM:
            keyMode = !keyMode;
            break;
        case keyH:
            hexView = !hexView;
            break;
        case keyX:
            hexInput = !hexInput;
            break;
        case keyN:
            crlf = !crlf;
            message = crlf ? "lines end with CR LF" : "lines end without CR LF";
            break;
        case keyL:
            layout = (KeyboardLayout)((layout + 1) % LAYOUT_COUNT);
            break;
        case keyR:
            remote = !remote;
            inputLength = 0;
            message = remote ? "AA CC Enter; empty Enter: repeat" : 0;
            break;
        case keyK: /* clear the received bytes */
            receivedCount = 0;
            break;
        default:
            return NEO_REPLY_NONE;
        }
        draw();
        return NEO_REPLY_NONE;
    }
    if (key == NEO_KEY_ESC) return NEO_REPLY_LEAVE;
    if (key == NEO_KEY_BACKSPACE) {
        if (keyMode && !remote) queueByte(0x08);
        else if (inputLength) --inputLength;
    }
    else if (key == NEO_KEY_ENTER) {
        if (remote) {
            sendRemoteLine();
        }
        else if (keyMode) {
            queueByte('\r');
            if (crlf) queueByte('\n');
        }
        else {
            sendLine();
        }
    }
    else {
        const uint8_t c = layoutCharacter(layout, event);
        if (!c) return NEO_REPLY_NONE;
        if (keyMode && !remote) queueByte(c); /* hex input applies to line mode */
        else if (inputLength < inputCapacity) input[inputLength++] = (char)c;
    }
    uartPoll();
    draw();
    return NEO_REPLY_NONE;
}

void ProcessMessage(uint32_t messageCode, uint32_t param, uint32_t *status) {
    *status = NEO_REPLY_NONE;
    switch (messageCode) {
    case MSG_SETFOCUS:
        /* Save the OS's settings only once: a second SETFOCUS without a
         * KILLFOCUS would read our own values. */
        if (!active) {
            savedUstcnt = USTCNT2;
            savedUbaud = UBAUD2;
            savedUmisc = UMISC2;
            savedNipr = NIPR2;
            savedReleaseEvents = GetKeyReleaseEvents();
        }
        uartSetup();
        active = 1;
        SetKeyReleaseEvents(1);
        ClearScreen();
        draw();
        break;
    case MSG_KILLFOCUS:
        if (active) uartRestore();
        active = 0;
        SetKeyReleaseEvents((uint32_t)savedReleaseEvents);
        break;
    case MSG_IDLE:
        if (active) pollWhileIdle();
        break;
    case MSG_REFRESH:
        ClearScreen();
        draw();
        break;
    case MSG_KEY:
        if (!active) break;
        *status = handleKey((uint16_t)param);
        if (*status == NEO_REPLY_LEAVE) {
            uartRestore();
            active = 0;
        }
        break;
    default:
        break;
    }
}
