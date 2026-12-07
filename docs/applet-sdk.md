# Applet SDK

The reference of every service and message, with how each was checked, is
[applet-api.md](applet-api.md); it also has "Making a new applet".

Our own SmartApplets for the Neo, built with a stock m68k gcc (no patched
binutils or compiler). `sdk/` holds the headers, start-up code, OS service
stubs, a small runtime and the linker script; `tools/neo_applet_pack.py` turns
the linked ELF into an `.os3kapp` image; `examples/hello` is the example.

## Building

The toolchain is the bootlin m68k-68xxx uclibc gcc 14.3 in `/pis/tools/m68k`
(CMake cache variable `MATNEO_M68K_PREFIX`, default
`/pis/tools/m68k/bin/m68k-buildroot-linux-uclibc-`). When it is found, the
normal build makes the applets:

```sh
cmake --preset native && cmake --build --preset native      # also builds build/applets/hello.os3kapp
```

In a CMakeLists.txt:

```cmake
include(sdk/neo-applet.cmake)
matneo_add_applet(myapplet src/a.c src/b.c)     # -> .tmp/build/myapplet.os3kapp
```

Try it in the emulator (the applet is appended to the applet area of the
flash image):

```sh
build/matneo-check --applet build/applets/hello.os3kapp --seconds 19 --press 2:Y --press 3:Enter \
    --press 13:Applets --press 14:Down --press 14.4:Down --press 14.8:Down --press 15.2:Down \
    --press 15.6:Down --press 16.4:Enter --type 17.5:abc --screen hello.png
```

The ctest `applet_hello` does exactly this and compares the screen with
`test/expected/applet-hello.png` (skipped without the firmware dumps).

## Writing an applet

```c
#include <neo/applet.h>
#include <neo/syscalls.h>

NEO_APPLET(0xFF70, "Hello matneo", "matneo SDK example", 1, 0);   /* id, name, info, version */

void ProcessMessage(uint32_t message, uint32_t param, uint32_t *status) {
    *status = 0;
    if (message == MSG_SETFOCUS) {
        ClearScreen();
        PutStringCentered(1, "Hello!");
    }
}
```

- The OS calls the applet with messages (`MSG_INIT` once, `MSG_SETFOCUS` when
  it is opened, `MSG_CHAR` per typed character, `MSG_KEY`, `MSG_KILLFOCUS`);
  `ProcessMessage` writes a reply (normally 0) to `*status` and returns. The
  applet is left with the Applets key.
- With the system font the screen shows 4 text rows of 42 columns; rows and
  columns are one-based. See [editor.md](editor.md) for display details.
- Files: `sdk/include/neo/syscalls.h` declares the file services
  (`FileCreate`, `FileFindByTag`, `FileOpen`, `FileReadBuffer`,
  `FileWriteBuffer`, ...). Each applet has its own folder in the OS's RAM file
  system; [editor.md](editor.md) shows how matneo Edit uses them like
  AlphaWord and how the OS stores them.
- Hardware: applets may use the DragonBall registers directly (as
  `volatile` pointers to `$FFFFFxxx`); [ir-terminal.md](ir-terminal.md)
  drives UART 2 that way and explains how to poll without losing keys (the
  OS scans the keyboard in its main loop and sends `MSG_IDLE` only about six
  times a second).
- Raw key events: `SetKeyReleaseEvents(1)` makes the OS pass every key press
  and release as `MSG_KEY` (key code and modifier bits) instead of
  translating typing keys to `MSG_CHAR`. Writing `NEO_REPLY_LEAVE` (7) to
  `*status` leaves the applet. Both are used by matneo Edit.
- Globals, initialized data, pointer tables and string constants work as in
  normal C. There is no libc: the SDK runtime has `memcpy`, `memmove`,
  `memset`, `memcmp` and 32-bit multiply/divide. No 64-bit integer division and
  no floating point (they would need more runtime; the link fails with an
  undefined `__...` symbol).
- Applet ids: use the private range `$FF00`-`$FFFE` from the community
  registry (betawise `applets/REGISTRY.md`; betawise's own local ids end at
  `$FF60`). matneo uses `$FF70` (hello) and `$FF71` (matneo Edit).

## OS services

`sdk/include/neo/syscalls.h` declares a first set (display, keyboard, time).
Each is a two-byte stub `.word 0xA000 + 4 * n` in `sdk/syscalls.S`: calling it
executes an A-line trap and the OS's trap handler runs service `n` with the C
arguments on the stack and returns to the caller. Numbers and meanings come
from betawise (`os3k/syscall.c`, MIT), which documents about 300 services; add
more by adding a line to `syscalls.S` and a declaration.

ABI caveat: this gcc uses the m68k Linux ABI, which expects pointer results in
A0, but the OS returns results in D0. Declare services that return pointers as
returning `uint32_t` and cast. Byte and word results are declared `uint32_t`
and masked in inline wrappers (`GetKey`, `IsKeyReady`). Arguments are pushed
as 32-bit values (C promotion), as the OS expects.

## How it works

Compiler flags: `-m68000 -Os -msep-data -ffreestanding -fno-builtin
-ffunction-sections -fdata-sections`. With `-msep-data` gcc reaches every
global, string constant and function through a global offset table (GOT) at
A5: `movea.l sym@GOT(a5), a0` (relocation `R_68K_GOT16O`), calls as
`jsr (a0)`. The OS sets A5 to the applet's RAM on every call, so the GOT is
put at the start of that RAM.

Image layout (`sdk/neo-applet.ld`, flash part linked at 0, RAM part at
`$80000000`):

| Flash offset | Content |
|---|---|
| 0 | header, 0x94 bytes (`NEO_APPLET`; ROM and RAM size filled in by the pack tool) |
| 0x94 | `_neo_entry` (sdk/crt0.S), code, read-only data |
| | RAM image: GOT, then `.data` (initialized data, also pointer tables) |
| | fixup table: count, then the A5-relative offsets of pointers in `.data` |
| end - 4 | footer `$CAFEFEED` |

| RAM (A5 +) | Content |
|---|---|
| 0 | GOT |
| | `.data` |
| | `.bss` (cleared) |

On `MSG_INIT` (`$18`) crt0 copies the RAM image to A5, clears `.bss` and
rebases every GOT entry and every fixup: a value with bit 31 set is a RAM
address (`- $80000000 + A5`), any other value an offset in the image
(`+` the address of the image in flash, found with `lea _neo_entry(pc)`).
Then, and for every other message, it jumps to `ProcessMessage`.

The fixup table comes from the `R_68K_32` relocations that `ld
--emit-relocs` keeps for the RAM sections. The pack tool refuses every other
absolute address it cannot fix up: a pointer in code or read-only data (flash
is never patched; only the header and crt0's `_neo_entry` use link-time
offsets on purpose), and 8- or 16-bit absolute addresses in RAM data.
Relocations against absolute symbols (linker-script constants) are fine.
`const` pointer tables still work because gcc puts them in `.data.rel.ro`,
which goes to RAM; one forced into `.rodata` is refused (ctest
`applet_pack_rejects_rodata_pointer`, `test/applets/bad_rodata.c`).

The toolchain's libgcc is built for the 68040 (it uses `bsr.l`, an address
error on the 68000), so the applets are linked with `-nostdlib` and
`sdk/runtime.c` instead.

## Header

From betawise `os3k/os3k_applet.h` and checked against the installed applets
(`matneo-check` lists them):

| Offset | Field |
|---|---|
| 0x00 | signature `$C0FFEEAD` |
| 0x04 | image size including header and footer |
| 0x08 | RAM size |
| 0x0C | settings offset (0) |
| 0x10 | flags (`$FF000000`; bit 0 hides the applet) |
| 0x14 | applet id (16 bit) |
| 0x16 | header version 1, file count |
| 0x18 | name, 36 bytes |
| 0x3C | version major, minor, revision character, language (1 = en-US) |
| 0x40 | info text, 60 bytes |
| 0x7C | minimum NEO Manager version, file space |
| 0x84 | entry point offset (the OS adds the header address) |
| 0x88 | 0, 1, 2 |

## Open points

- Only a few OS services are declared; files, dialogs, serial (IR) and USB
  messages are next.
- The applet menu order puts a new applet after the installed ones; the test
  reaches it with five Down presses.
