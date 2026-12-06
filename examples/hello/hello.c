/* Hello: the matneo SDK example applet (docs/applet-sdk.md). Shows text when
 * it is opened and counts the typed characters. Uses an initialized global, a
 * table of pointers in RAM and a constant string, so the GOT and the fixups
 * are exercised. */
#include <neo/applet.h>
#include <neo/syscalls.h>

NEO_APPLET(0xA1F0, "Hello matneo", "matneo SDK example", 1, 0);

static int opened = 0;
int step = 1;                /* initialized data (global, so it stays in RAM) */
static int keys = 0;
const char *greetings[] = {"Hello from matneo!", "Written in C, built with gcc."};
static const char *const footer = "Applets key to leave."; /* read-only data */

static void putNumber(int value) {
    char text[12];
    int i = sizeof text - 1;
    text[i] = 0;
    do {
        text[--i] = (char)('0' + value % 10);
        value /= 10;
    } while (value && i > 0);
    PutStringRaw(&text[i]);
}

/* The system font shows four text rows. */
static void draw(void) {
    ClearScreen();
    for (int i = 0; i < 2; ++i) PutStringCentered(1 + i, greetings[i]);
    SetCursor(3, 1, NEO_CURSOR_HIDE);
    PutStringRaw("Opened ");
    putNumber(opened);
    PutStringRaw(", keys typed: ");
    putNumber(keys);
    PutStringCentered(4, footer);
    SetCursorMode(NEO_CURSOR_HIDE);
}

void ProcessMessage(uint32_t message, uint32_t param, uint32_t *status) {
    (void)param;
    *status = 0;
    switch (message) {
    case MSG_SETFOCUS:
        opened += step;
        draw();
        break;
    case MSG_CHAR:
        keys += step;
        draw();
        break;
    default:
        break;
    }
}
