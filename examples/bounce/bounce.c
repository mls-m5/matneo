/* Bounce: the matneo SDK's pixel graphics and timing example
 * (docs/applet-api.md). Keep the ball in play with the paddle: Left and Right
 * move it while held, each catch makes the ball a little faster, Esc leaves.
 *
 * Shows: DrawBitmap and RasterOp on the 264 x 64 pixel LCD, a fixed frame
 * rate from GetUptimeMilliseconds, held keys from IsMatrixKeyDown, and an
 * animation loop that runs inside MSG_IDLE (the OS sends that only about six
 * times a second) and returns when a key the loop does not use is pressed. */
#include <neo/applet.h>
#include <neo/syscalls.h>

NEO_APPLET(0xFF73, "Bounce", "matneo SDK graphics example", 0, 1);

enum {
    width = 264,
    height = 64,
    fieldTop = 18, /* the first text row (pixels 0-15) shows the score */
    ballSize = 6,
    paddleWidth = 36,
    paddleHeight = 3,
    paddleY = height - paddleHeight - 1,
    frameMs = 20,
};

/* A 6 x 6 ball: one 8-pixel band, a byte per column, bit 0 at the top. */
static const uint8_t ballBitmap[ballSize] = {0x0C, 0x1E, 0x3F, 0x3F, 0x1E, 0x0C};

/* Positions in 1/16 pixel, so the speed can grow in small steps. */
static int32_t ballX, ballY, speedX, speedY;
static int paddleX;
static int catches, best;
static int drawnBallX = -1, drawnBallY = -1, drawnPaddleX = -1;

static void putNumber(char *text, int *at, int value) {
    char digits[11];
    int count = 0;
    do {
        digits[count++] = (char)('0' + value % 10);
        value /= 10;
    } while (value);
    while (count) text[(*at)++] = digits[--count];
}

static void drawScore(void) {
    char text[42];
    int at = 0;
    const char *label = "Bounce  caught ";
    while (*label) text[at++] = *label++;
    putNumber(text, &at, catches);
    label = "  best ";
    while (*label) text[at++] = *label++;
    putNumber(text, &at, best);
    label = "   Esc leaves";
    while (*label) text[at++] = *label++;
    text[at] = 0;
    SetCursor(1, 1, NEO_CURSOR_HIDE);
    PutStringRaw(text);
}

static void serve(void) {
    ballX = (width / 2) * 16;
    ballY = (fieldTop + 4) * 16;
    speedX = 24; /* 1.5 pixels per frame */
    speedY = 20;
    catches = 0;
}

/* Rectangles of at most 8 pixel rows: RasterOp when the OS has it (not Neo
 * OS 3.01), else DrawBitmap with an all-white or all-black band. */
static int hasRasterOp;
static const uint8_t whiteBand[width] = {0};
static const uint8_t blackBand[width] = {[0 ... width - 1] = 0xFF};

static void fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, int black) {
    if (hasRasterOp) RasterOp(x, y, w, h, 0, black ? NEO_ROP_BLACK : NEO_ROP_WHITE);
    else DrawBitmap(x, y, w, h, black ? blackBand : whiteBand);
}

/* Redraws what moved: erase with a white rectangle, draw with DrawBitmap. */
static void drawField(void) {
    const int x = (int)(ballX / 16);
    const int y = (int)(ballY / 16);
    if (x != drawnBallX || y != drawnBallY) {
        if (drawnBallX >= 0) fill((uint32_t)drawnBallX, (uint32_t)drawnBallY, ballSize, ballSize, 0);
        DrawBitmap((uint32_t)x, (uint32_t)y, ballSize, ballSize, ballBitmap);
        drawnBallX = x;
        drawnBallY = y;
    }
    if (paddleX != drawnPaddleX) {
        fill(0, paddleY, width, paddleHeight, 0);
        fill((uint32_t)paddleX, paddleY, paddleWidth, paddleHeight, 1);
        drawnPaddleX = paddleX;
    }
}

static void redrawAll(void) {
    ClearScreen();
    SetCursorMode(NEO_CURSOR_HIDE);
    drawnBallX = drawnBallY = drawnPaddleX = -1;
    hasRasterOp = neo_syscall_available(NEO_SYSCALL_RASTER_OP);
    fill(0, 16, width, 1, 1); /* a line under the score */
    drawScore();
    drawField();
}

/* One frame of 20 ms: move the paddle and the ball. */
static void step(void) {
    if (IsMatrixKeyDown(5, 7) && paddleX > 0) paddleX -= 4;                     /* Left */
    if (IsMatrixKeyDown(6, 7) && paddleX < width - paddleWidth) paddleX += 4;   /* Right */
    if (paddleX < 0) paddleX = 0;
    if (paddleX > width - paddleWidth) paddleX = width - paddleWidth;

    ballX += speedX;
    ballY += speedY;
    if (ballX < 0 || ballX > (width - ballSize) * 16) {
        speedX = -speedX;
        ballX += 2 * speedX;
    }
    if (ballY < fieldTop * 16) {
        speedY = -speedY;
        ballY += 2 * speedY;
    }
    const int x = (int)(ballX / 16);
    const int bottom = (int)(ballY / 16) + ballSize;
    if (speedY > 0 && bottom >= paddleY && bottom <= paddleY + paddleHeight + 2 && x + ballSize > paddleX &&
        x < paddleX + paddleWidth) {
        speedY = -(speedY + 2); /* caught: back up, a little faster */
        speedX += speedX > 0 ? 1 : -1;
        if (++catches > best) best = catches;
        drawScore();
    }
    else if (bottom > height) {
        serve(); /* missed */
        drawScore();
    }
    drawField();
}

/* Runs frames until a key other than Left and Right is down, then lets the
 * OS handle it (Esc comes back as MSG_KEY). */
static void play(void) {
    uint32_t next = GetUptimeMilliseconds();
    for (;;) {
        if (IsKeyDownNow() && !IsMatrixKeyDown(5, 7) && !IsMatrixKeyDown(6, 7)) return;
        while ((int32_t)(GetUptimeMilliseconds() - next) < 0) {
        }
        next += frameMs;
        step();
    }
}

void ProcessMessage(uint32_t message, uint32_t param, uint32_t *status) {
    *status = NEO_REPLY_NONE;
    switch (message) {
    case MSG_INIT:
        paddleX = (width - paddleWidth) / 2;
        serve();
        break;
    case MSG_SETFOCUS:
    case MSG_REFRESH:
        redrawAll();
        break;
    case MSG_IDLE:
        play();
        break;
    case MSG_KEY:
        if ((param & 0xff) == 0x48) *status = NEO_REPLY_LEAVE; /* Esc */
        break;
    default:
        break;
    }
}
