/* SDK check: calls OS services and prints what they return, so a screen test
 * (ctest applet_sdk_check) verifies them in the emulator. Not an example. */
#include <neo/applet.h>
#include <neo/syscalls.h>

NEO_APPLET(0xFF7F, "SDK check", "matneo SDK service test", 0, 1);

static char line[42];
static int at;

static void put(const char *text) {
    while (*text && at < 41) line[at++] = *text++;
}

static void putNumber(uint32_t value) {
    char digits[11];
    int count = 0;
    do {
        digits[count++] = (char)('0' + value % 10);
        value /= 10;
    } while (value);
    while (count && at < 41) line[at++] = digits[--count];
}

static void show(int row) {
    line[at] = 0;
    SetCursor((uint32_t)row, 1, NEO_CURSOR_HIDE);
    PutStringRaw(line);
    at = 0;
}

/* A 16 x 16 checkerboard of 4-pixel squares: two bands of 16 bytes. */
static const uint8_t checker[32] = {
    0x0F, 0x0F, 0x0F, 0x0F, 0xF0, 0xF0, 0xF0, 0xF0, 0x0F, 0x0F, 0x0F, 0x0F, 0xF0, 0xF0, 0xF0, 0xF0,
    0x0F, 0x0F, 0x0F, 0x0F, 0xF0, 0xF0, 0xF0, 0xF0, 0x0F, 0x0F, 0x0F, 0x0F, 0xF0, 0xF0, 0xF0, 0xF0,
};

static void draw(void) {
    ClearScreen();
    RefreshBatteryMeasurements();
    put("battery ");
    putNumber(100 - GetBatteryDischargePercent());
    put("% ");
    putNumber(GetBatteryMillivolts());
    put(" mV, off after ");
    putNumber((uint32_t)GetAutoPowerOffMinutes());
    put(IsAutoPowerOffEnabled() ? " min" : " min (off)");
    show(1);
    const uint32_t before = GetUptimeMilliseconds();
    SleepCentiseconds(10);
    put("sleep 10 cs = ");
    putNumber(GetUptimeMilliseconds() - before);
    put(" ms, idle sleep ");
    put(IsIdleSleepEnabled() ? "on" : "off");
    show(2);
    put("file space ");
    putNumber(FileGetFreeSpace() / 1024);
    put(" KiB");
    show(3);
    put("bitmap, inverted bar:");
    show(4);
    DrawBitmap(200, 36, 16, 16, checker);
    RasterOp(224, 36, 32, 16, 0, NEO_ROP_BLACK);
    RasterOp(228, 40, 24, 8, 0, NEO_ROP_INVERT);
}

void ProcessMessage(uint32_t message, uint32_t param, uint32_t *status) {
    *status = 0;
    if (message == MSG_SETFOCUS) {
        draw();
    }
    else if (message == MSG_KEY || message == MSG_CHAR) {
        put("key ");
        putNumber(param & 0xffff);
        put(", Left held: ");
        put(IsMatrixKeyDown(5, 7) ? "yes" : "no");
        put("           ");
        show(4);
    }
}
