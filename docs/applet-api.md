# Applet API

Everything the matneo SDK offers to your own SmartApplets, grouped by area.
How to build is in [applet-sdk.md](applet-sdk.md); examples are
`examples/hello`, `examples/bounce` (graphics and timing), `applets/editor`
(matneo Edit: text, keys, files, clipboard, USB) and `applets/irterm` (IR
Terminal: the UART).

OS services are A-line traps: `.word 0xA000 + 4 * n` (`sdk/syscalls.S`),
called with the C arguments on the stack. Numbers and meanings come from
betawise (`os3k/syscall.c` and headers, MIT). The **Checked** column says how
matneo verified a service on the 2012 OS (System 3.14) in the emulator:

- a ctest name: the service is used there and the result is compared
  (screen or text),
- "betawise": declared from betawise's documentation, not yet exercised by a
  matneo test.

Addresses like `$417C4C` are in OS 3.14.

## Rules

- **The entry point** is `void ProcessMessage(uint32_t message, uint32_t
  param, uint32_t *status)`. Write a reply to `*status` (normally 0) and
  return; the OS calls again with the next message.
- **A5** holds the applet's RAM (GOT, data, bss) on every call; gcc
  `-msep-data` uses it. Never change A5. The RAM survives leaving and opening
  the applet; `MSG_INIT` comes once (after installing or a cold start).
- **No libc.** `sdk/runtime.c` has `memcpy`, `memmove`, `memset`, `memcmp` and
  32-bit multiply/divide; no floating point, no 64-bit division.
- **Arguments** are passed as 32-bit values (C promotion). Pointer results:
  the OS returns them in D0, this gcc expects A0, so such services get a
  wrapper (`FileAccessName`). Small results are masked in inline wrappers.
- **Text grid**: the system font gives 4 rows × 42 columns of 6 × 16 pixels,
  column 1 at x = 12. Writing column 42 moves the OS cursor to the next row
  (after row 4: row 1), so draw at most 41 columns. Hiding the cursor
  restores the cell under it: hide first, draw, show last.
- **Pixels**: the LCD is 264 × 64 (the 65th row is the status icon row).
  Text calls and pixel calls draw on the same screen.
- **Characters**: the font has Latin-1 letters (å `$E5`, ä `$E4`, ö `$F6`).
- **Applet ids**: private range `$FF00`-`$FFFE` (betawise
  `applets/REGISTRY.md`). Ours: `$FF70` hello, `$FF71` matneo Edit, `$FF72` IR
  Terminal, `$FF73` Bounce, `$FF7F` SDK check.

## Messages

| Message | Value | When | param | Checked |
|---|---|---|---|---|
| `MSG_INIT` | `$18` | once, before the first focus (crt0 sets up the RAM first) | 0 | `applet_hello` |
| `MSG_SETFOCUS` | `$19` | the applet is opened from the menu | | `applet_hello` |
| `MSG_KILLFOCUS` | `$1A` | the applet is left (Applets key, reply 7, power) | 0 | `--messages` (matneo Edit, IR Terminal, Bounce) |
| `MSG_REFRESH` | `$1B` | redraw after the OS drew over the screen | reason | betawise |
| `MSG_CHAR` | `$20` | a typed character, translated by the OS's layout | character | `applet_hello` |
| `MSG_KEY` | `$21` | other keys (arrows, Esc, …); every key and release with release events on | key event | `applet_editor` |
| `MSG_IDLE` | `$00` | about six times a second while nothing happens | 0 | `applet_irterm`, `applet_bounce` |
| `MSG_LOW_BATTERY` | `$25` | after the OS's low-battery warning | | `--messages` at 3.4 V (to AlphaWord) |
| `MSG_USB_*` | `$300xx` | USB keyboard mode, see below | `NeoUsbRequest *` | `applet_editor_send_*` |

A key event is the logical key code (low byte, `applets/editor/keyboard_layout.h`)
with modifier bits: Ctrl `$8000`, Cmd `$4000`, Option `$1000`, Shift
`$0800`/`$0400`, Caps Lock `$0200`, key up `$0080`.

Replies (`*status`):

| Reply | Meaning | Checked |
|---|---|---|
| 0 | done | all |
| 7 (`NEO_REPLY_LEAVE`) | leave the applet (as Esc in AlphaWord; `$417B50`) | `applet_editor_reopen` |
| USB keyboard mode: `$11` | on `MSG_USB_PLUG`: no stock "Attached to…" screen | `applet_editor_send_swedish` |
| USB: 3 | the output holds 16-bit key events to type (by key position) | `applet_editor_send_swedish` |
| USB: 6 | the output holds text the OS types with its US tables | betawise |
| USB: 0 / 1 | on a key: pass it to the computer / swallow it (Cmd-K) | `applet_editor_send_us` |

### Event loop facts

- The OS translates typing keys into `MSG_CHAR` with its own layout. With
  `SetKeyReleaseEvents(1)` it passes every press and release as `MSG_KEY`
  instead (`$417C4C`); matneo Edit uses that for its own layouts.
- The OS scans the keyboard in its main loop, not in an interrupt. An
  applet that loops inside a message (games, polling) must return while keys
  are pressed and shortly after (IR Terminal returns for 100 ms after a key,
  `docs/ir-terminal.md`), or read the keys itself with `IsMatrixKeyDown`
  (Bounce).
- `MSG_IDLE` comes only about six times a second: for animation or polling,
  loop inside it with `GetUptimeMilliseconds` and return on a key.

### USB keyboard mode

With the cable in, the foreground applet gets `MSG_USB_PLUG` (`$30001`),
`MSG_USB_KEY_DOWN`/`UP` (`$3001E`/`$3001F`), `MSG_USB_SEND_POLL` (`$30007`)
and `MSG_USB_UNPLUG` (`$3000C`); `param` is a `struct NeoUsbRequest` (input
key event, output buffer and capacity). Reply 3 queues key events: the OS
holds each key until its release event (key | `$80`), ignores the modifier
bits (press the modifier keys: Left Shift `$08`, Ctrl `$4D`, Option `$26`,
Cmd `$0C`) and copies the events into a small stack queue (send at most 32
per reply). Details: [editor.md](editor.md#send-to-a-computer).

## Services

`sdk/include/neo/syscalls.h` and `sdk/include/neo/applet.h`.

### Is a service there?

Older OS builds lack some services: RasterOp (19) is empty in the Neo 3.01 image, which is
like the 2006 OS on the user's device ([real-neo.md](real-neo.md)). A call to an empty slot
jumps to address 0, and the OS shows "Illegal Instruction Error! Next Instruction At:
0x400" (seen in matneo with the slot emptied).

`int neo_syscall_available(uint32_t slot)` (`sdk/runtime.c`) answers that at run time:
- It reads the Line-A vector (RAM `$28`) and checks that it points at the OS's dispatcher:
  `movea.l 2(sp),a0; move.w (a0),d0; andi.l #$7FC (or $3FC),d0; lea TABLE.l,a0`
  (OS 3.14 at `$4266D8`, table `$44F092`).
- It then reads the slot's table entry: available when it is not zero and points into
  flash.
- Any other code at the vector, a table outside the flash, or a slot past the mask gives
  0 ("not available").
- Call it once (at `MSG_SETFOCUS`) and keep the answer.

| Applet | Without RasterOp |
|---|---|
| matneo Edit | the selection is underlined (DrawBitmap, the cells' bottom pixel row) instead of inverted |
| Bounce | white and black rectangles with DrawBitmap (all-0 / all-FF bands); the same picture |

Tests: `applet_editor_select_no_rasterop` and `applet_bounce_no_rasterop` run with
`matneo-check --flash-patch 44F0DE:00000000`, which empties OS 3.14's slot 19 the way Neo
3.01 has it.

### Text display

| Service | No. | What it does | Checked |
|---|---|---|---|
| `void ClearScreen(void)` | 0 | clears the screen, cursor to row 1 column 1 | `applet_hello` |
| `void SetCursor(row, column, cursorMode)` | 1 | moves the text cursor; mode `NEO_CURSOR_HIDE`/`SHOW` | `applet_editor` |
| `void GetCursorPos(uint8_t *row, uint8_t *column)` | 2 | reads the cursor position | betawise |
| `void PutStringCentered(row, const char *text)` | 3 | text centred on a row | `applet_hello` |
| `void PutChar(c)` | 4 | one character at the cursor | betawise (used by PutStringRaw) |
| `void PutStringRaw(const char *text)` | 5 | each byte through PutChar | `applet_editor` |
| `void SetCursorMode(mode)` | 6 | shows or hides the cursor | `applet_editor` |
| `void ClearRowCols(row, first, last)` | 8 | clears columns of a row | betawise |
| `void ClearRows(first, last)` | 9 | clears rows | betawise |
| `void SaveScreen(void)`, `void RestoreScreen(void)` | 10, 11 | one saved copy of the screen | betawise |
| `void PutString(const char *text)` | 12 | text with `'\n'` handling | betawise |

### Pixel graphics

| Service | No. | What it does | Checked |
|---|---|---|---|
| `void DrawBitmap(x, y, width, height, const uint8_t *bitmap)` | 18 | copies a one-bit bitmap to the LCD: `width` bytes per 8-pixel band, bit 0 at the top, set = black; set and clear pixels are both written | `applet_sdk_check`, `applet_bounce` |
| `void RasterOp(x, y, width, height, uint8_t *bitmap, rop)` | 19 | `NEO_ROP_INVERT` (2), `NEO_ROP_WHITE` (5), `NEO_ROP_BLACK` (6) need no bitmap (pass 0); also capture (1), copy, xor… (betawise `RopCode_e`). **Not in Neo OS 3.01**: check `neo_syscall_available(NEO_SYSCALL_RASTER_OP)` first; calling the empty slot shows "Illegal Instruction Error!" | `applet_editor_find`, `applet_bounce`, `applet_sdk_check`; fallback `applet_*_no_rasterop` |

Writing the ST7565 controllers directly (CSC, [lcd.md](lcd.md)) is possible
but fights the OS's own drawing and screen roll; use these two services.

### Keyboard

| Service | No. | What it does | Checked |
|---|---|---|---|
| `uint16_t WaitForKey(void)` | 34 | waits for a key event | betawise |
| `uint16_t GetKey(int processSpecialKeys)` | 37 | the oldest queued key event, 0 if none | betawise |
| `void DrainKeyBuffer(void)` | 38 | empties the key queue | betawise |
| `int IsKeyReady(void)` | 39 | a key event is queued | `applet_irterm` |
| `void ScanKeyboard(void)` | 41 | one pass of the OS's key scan; sometimes takes about 0.5 s | measured (IR Terminal) |
| `int IsKeyDownNow(void)` | 44 | any key held now (matrix) | `applet_irterm`, `applet_bounce` |
| `int IsMatrixKeyDown(row, column)` | 45 | one matrix position held now (rows/columns as `src/keymap.cpp`; Left = 5, 7) | `applet_sdk_check`, `applet_bounce` |
| `int GetKeyReleaseEvents(void)`, `void SetKeyReleaseEvents(enabled)` | 51, 52 | releases queued too; then every key comes as `MSG_KEY` | `applet_editor` |

Character layouts for key events: `applets/editor/keyboard_layout.c`
(`layoutCharacter`, and `layoutKeysFor` for the reverse).

### Timing

| Service | No. | What it does | Checked |
|---|---|---|---|
| `uint32_t GetUptimeMilliseconds(void)` | 57 | the OS tick (timer 1, about 1 ms) | `applet_sdk_check`, `applet_bounce` |
| `uint32_t GetUptimeCentiseconds(void)` | 56 | milliseconds / 10 | betawise |
| `uint32_t GetUptimeSeconds(void)` | 55 | from the RTC (days × 86400 + …) | betawise |
| `void SleepCentiseconds(uint32_t n)` | 53 | waits n × 10 ms (does not handle messages) | `applet_sdk_check` (10 cs = 104 ms) |

For a frame rate, busy-wait on `GetUptimeMilliseconds` (Bounce: 20 ms).

### Files

Each applet has its own folder in the OS's RAM file system (the OS selects
it during the applet's messages). Ids 1..127; results below 0 are errors.
How the OS stores them: [editor.md](editor.md#the-os-file-system-os-314).

| Service | No. | What it does | Checked |
|---|---|---|---|
| `int32_t FileCreate(group, const char *name, reserved, capacity)` | 122 | new file, returns its id | `applet_editor_files` |
| `int32_t FileFindByTag(tag)`, `int32_t FileAccessTag(id, tag, uint16_t *out)` | 126, 125 | find / set a file's 16-bit tag | `applet_editor_files` |
| `int32_t FileOpen(id, mode)`, `void FileClose(void)` | 114, 115 | make current (`NEO_FILE_OPEN_REWIND`) / release | `applet_editor_files` |
| `int32_t FileReadBuffer(id, void *to, count)` | 103 | read at the position | `applet_editor_reboot` |
| `int32_t FileWriteBuffer(id, const void *from, count, mode)` | 102 | append / insert / overwrite | `applet_editor_files` |
| `int32_t FileQuerySize(id)` | 109 | length | `applet_editor_reboot` |
| `int32_t FileSetCurrentLength(length)` | 110 | truncate the current file; `-3` = save the length | `applet_editor_files` |
| `int32_t FileGetCurrentId(void)` | 106 | the current file | `applet_editor_files` |
| `uint32_t FileGetFreeSpace(void)` | 107 | free file RAM | `applet_sdk_check` (361 KiB) |
| `FileSeek`, `FileTell`, `FileGetCapacity`, `FileDelete`, `FileAccessName`, `FileResolveId` | 100, 101, 111, 123, 124, 127 | as named | betawise |

### Clipboard (shared with AlphaWord)

| Service | No. | What it does | Checked |
|---|---|---|---|
| `int32_t ClipboardSet(const void *from, count, format)` | 131 | replaces the clipboard (format nonzero) | `applet_editor_clipboard` (editor to AlphaWord by hand) |
| `int32_t ClipboardGet(void *to, count, mode)` | 132 | `NEO_CLIPBOARD_RAW` (1) or `PLAIN` (3, AlphaWord's formatting removed) | `applet_editor_clipboard` |
| `uint32_t ClipboardGetLength(mode)` | 135 | length in that mode | `applet_editor_clipboard` |

### Other applets and fonts

| Service | No. | What it does | Checked |
|---|---|---|---|
| `uint32_t AppletFindById(id)` | 143 | the applet's index in the OS's applet table (1..31), 0 = not installed | `applet_editor_font_applet` |
| `int AppletGetName(index, char *name)` | 144 | copies the name (40-byte buffer) | `applet_editor_font_applet` (status "Font: Nano (8 lines)") |
| `int AppletSendMessage(index, message, param, uint32_t *status)` | 145 | runs that applet's ProcessMessage with its own A5; the OS sets bit 24 of most messages (2 arrives as `0x01000002`) | `applet_editor` (Small font) |
| `const struct NeoAppletHeader *neo_applet_header(index)` | SDK | the applet's header in flash, or 0 | `applet_editor_font_applet` |

- `neo_applet_header` uses where `AppletGetName` leaves A0: on the end of the name it copied
  from the header (OS 3.14 `$439B4C`, **verified**; betawise `os3k_applet.c` relies on the
  same in Neo 3.01 and 3.21). It goes back by the name's length and `$18`, and checks the
  signature and the name, so it answers 0 rather than a wrong header. The header gives the
  flags and the ID: font applets have `NEO_APPLET_FLAGS_FONT` (`0x30`) set.
- Font applets answer message 2 (`NEO_FONT_MESSAGE_GET`) by writing the address of their
  `struct NeoFontHeader` (height, widths, offsets, bitmap; see
  [file-formats.md](file-formats.md#font-applets)) to the cell `param` points to. matneo
  Edit draws its text with it (`applets/editor/font_view.c`, [editor.md](editor.md#fonts)).

### Power and battery

| Service | No. | What it does | Checked |
|---|---|---|---|
| `void RefreshBatteryMeasurements(void)` | 72 | measures the battery now | `applet_sdk_check` |
| `uint32_t GetBatteryDischargePercent(void)` | 74 | 0 = full, 100 = empty | `applet_sdk_check` (63 % left at 3.8 V) |
| `uint32_t GetBatteryMillivolts(void)` | 75 | voltage | `applet_sdk_check` |
| `int IsAutoPowerOffEnabled(void)`, `int GetAutoPowerOffMinutes(void)` | 95, 97 | auto power-off setting (4 minutes) | `applet_sdk_check` |
| `void SetAutoPowerOffEnabled(enabled)` | 96 | switch it off while a long task runs | betawise |
| `int IsIdleSleepEnabled(void)`, `void SetIdleSleepEnabled(enabled)` | 93, 94 | CPU stop when idle | `applet_sdk_check` (on) / betawise |

### IR and other hardware

There is no IR service in the SDK (the OS's IrDA stack is undocumented):
IR Terminal drives UART 2 at `$FFFFF910..` itself, in IrDA SIR mode like the
OS, and puts the OS's register values back when it is left
([ir-terminal.md](ir-terminal.md)). The same pattern (save, set, restore on
`MSG_KILLFOCUS`) applies to any DragonBall register; see
[hardware.md](hardware.md) for what the OS uses.

### Memory and strings

`memcpy`, `memmove`, `memset`, `memcmp` (`sdk/runtime.c`); write your own
string helpers (the examples have small `append`/`putNumber` functions).
Betawise lists OS string services (`strlen` 27, `FormatInt32` 31, …) that the
SDK does not declare yet.

## Making a new applet

1. Copy an example: `cp -r examples/bounce examples/myapplet` and rename the
   file.
2. Pick an id from the private range that is not used above, and a name:
   `NEO_APPLET(0xFF80, "My Applet", "what it does", 0, 1);`
3. Add it to `CMakeLists.txt` next to the others:
   `matneo_add_applet(myapplet examples/myapplet/myapplet.c)` and build
   (`cmake --build build`); you get `.tmp/build/myapplet.os3kapp`.
4. Try it in the emulator:
   - `build/matneo --applet .tmp/build/myapplet.os3kapp` (the desktop installs it,
     also into an existing state over the emulated USB cable), or
   - headless: `build/matneo-check --applet .tmp/build/myapplet.os3kapp --press
     2:Y --press 3:Enter --press 13:Applets --press 14:Down … --press
     16.4:Enter --screen out.png` (it is the sixth entry in the menu).
   - `--messages` and `--syscalls` show what the OS sends and what the applet
     calls ([debugging.md](debugging.md)).
5. Add a screen test: run once with `--screen test/expected/myapplet.png`,
   check the picture, then `--expect-screen` in an `add_test`.
6. Install on a real Neo: `build/matneo-usb install .tmp/build/myapplet.os3kapp
   --yes` ([usb.md](usb.md)), `neotools applets install`, or NEO Manager.
   None of these has been tried on a real Neo with our applets yet.
