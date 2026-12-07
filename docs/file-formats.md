# File formats and protocols

Formats needed to load firmware and applets into the emulator, and the protocol used to move
them over USB. All multi-byte values are **big-endian** (68000). Status labels as in
[hardware.md](hardware.md): verified = checked in `alphasmart-neo-backup/`, reported = from
the sources at the end.

## Overview

| Extension | Content | Load address |
|---|---|---|
| `smallos3kneorom.os3kos` | Small ROM, raw image, no header | `0x00400000` |
| `os3kneorom.os3kos` | System 3 Neo **updater package** (header + 3 segments) | segments, see below |
| `*.os3kapp` / `*.OS3KApp` | SmartApplet image (`C0FFEEAD` … `CAFEFEED`) | anywhere in the applet chain from `0x00470000` |
| `romdump.os3kos` | "applet 0" read back via USB: System applet header and data, **not** the OS code | none (reference only) |
| `appletlist.json` | neotools `applet list` output: the applet headers as JSON | none |
| `*.acf`, `*.acf1` | NEO Manager factory default settings (`factorydefaultneo2.acf`) | **open**, not analysed |

How NEO Manager and neotools tell the ROM types apart:
- An applet has `C0FFEEAD` at offset 0 and `CAFEFEED` at the end.
- Otherwise the 18 bytes at file offset `0x400` name the ROM type (neotools
  `classify_applet`): "System 3          " (AS3000 OS), "OS 3000 Small ROM ",
  "AlphaSmart Updater", "System 3 Neo      ", "OS 3KNeo Small ROM".
- Verified: `smallos3kneorom.os3kos` has "OS 3KNeo Small ROM" at `0x400`, followed by
  `00 00 01 05` (Small ROM version 1.05?).
- `os3kneorom.os3kos` does **not** have the name at `0x400`; it has it at offset 6, see below.

## Small ROM image

Raw bytes for flash offset 0 (`0x00400000`), 22,554 bytes in our copy (verified).

| Offset | Value | Meaning |
|---|---|---|
| `0x000` | `0x0007FFF0` | reset SSP (top of 512 KiB SRAM) |
| `0x004` | `0x0040042A` | reset PC |
| `0x008..0x3FF` | | rest of the exception vector table (most point into the Small ROM) |
| `0x400` | "OS 3KNeo Small ROM" | type string |
| `0x42A` | | reset code |
| `0x5540` (runtime `0x00405540`) | "System 3 Neo      " | name the OS block at `0x005FFFC6` must match |

## OS updater package (`os3kneorom.os3kos`)

Verified header (2012 UK image, 395,264 = `0x60800` bytes):

| Offset | Size | Value in our file | Meaning |
|---|---|---|---|
| `0x00` | 4 | `FFFFFFFF` | marker |
| `0x04` | 2 | `0x0001` | **open** (package version/type?) |
| `0x06` | 18 | "System 3 Neo      " | ROM type name, space padded |
| `0x18` | 1 | `0` | |
| `0x19` | ≈27 | "May 23 2012, 13:21:34" | build date, NUL terminated |
| `0x34..0x3F` | 12 | `FF…` | |
| `0x40..0x47` | 8 | `0` | |
| `0x48` | 4 | `0x0003953E` | file offset of the embedded **System applet header** (`C0FFEEAD`, "System UK", version bytes 3, `$14`, ' ' ([hardware.md](hardware.md#os-version-numbers)), rom_size `0x62000`, settings_offset `0x395C6`, flags `0x11`). At runtime it is at `0x0044953E`. Not a checksum: byte sums were tested. |
| `0x4C` | 4 | `0` | |
| `0x50` | 3 × 8 | (addr, len) pairs | segment table |
| `0x68..0x6F` | 8 | `0` | |
| `0x70` | | `movea.l #$7FFF0,a7 …` | first code; it runs at `0x00410070` |

Segment table and how the file maps to flash:
- The rule was checked byte for byte by asneo-emu R6.
- Lengths are rounded up to `0x400` blocks in the file.
- The header itself is part of segment 1. **Do not** strip the first `0x70` bytes; doing so
  shifts every absolute address.

| Segment entry | File bytes | Flash address | Contents |
|---|---|---|---|
| `0x00410000`, `0x00060000` | `0x00000..0x5FFFF` | `0x00410000..0x0046FFFF` | OS code and data (header included) |
| `0x00406000`, `0x00000014` | `0x60000..0x603FF` | `0x00406000..0x004063FF` | identity block "System 3 Neo      \0N" |
| `0x005FFC00`, `0x00000400` | `0x60400..0x607FF` | `0x005FFC00..0x005FFFFF` | top block: OS entry stubs at `0x005FFF80` and the OS ID at `0x005FFFC0` |

OS ID block at `0x005FFFC0` (verified, read by the Small ROM at `0x00401446`):

| Address | Value | Meaning |
|---|---|---|
| `0x005FFFC0` | `FFFFFFFF` | |
| `0x005FFFC4` | `0x0304` | OS version word; the Small ROM requires > `0x0300` |
| `0x005FFFC6` | "System 3 Neo      " | must equal the Small ROM's copy |
| `0x005FFFD9` | "May 23 2012, 13:21:34" | build date |

The user's 2006 romdump has the same stub-and-ID structure ending at file offset `0x11E45`, with
`08 0B 03 01` before the name instead of `FFFFFFFF 0304`. **Open**: how those bytes relate to
the version check.

When NEO Manager updates the OS:
- It erases and programs these segments through the Small ROM Updater: commands `0x16` clear
  segment map and `0x17` erase segments, below.
- It writes the 22,554-byte Small ROM image only when that also needs updating.

## SmartApplet image (`.os3kapp`)

Verified on all 43 applets in the backup: the signature, the `CAFEFEED` footer, `rom_size` =
file size, and the `magic` words. The field layout is from betawise
`os3k/os3k_applet.h` and neotools `applet/constants.py`.

| Offset | Size | Field | Notes |
|---|---|---|---|
| `0x00` | 4 | signature | `0xC0FFEEAD` |
| `0x04` | 4 | rom_size | total image size including header and footer = file size |
| `0x08` | 4 | ram_size | RAM the applet needs (data + bss), allocated by the OS |
| `0x0C` | 4 | settings_offset | applet-relative offset of the settings/resource stream, 0 = none |
| `0x10` | 4 | flags | high byte always `0xFF`. Low bits: `0x01` hidden (spell checker, thesaurus, fonts, System), `0x10` / `0x20` together = font (`0x31`), `0x80` Control Panel. AlphaWord = `0xCE`. Others unresolved. |
| `0x14` | 2 | applet_id | `0x0000` System, `0xA000` AlphaWord, `0xA002` Calculator, `0xA006` Beamer, `0xA007` Control Panel, `0xAF00..` fonts. Registry: betawise `applets/REGISTRY.md`. |
| `0x16` | 1 | header_version | 1 |
| `0x17` | 1 | file_count | number of files the applet owns (KAZ: 8) |
| `0x18` | 36 | name | NUL padded |
| `0x3C` | 1 | version_major | |
| `0x3D` | 1 | version_minor | |
| `0x3E` | 1 | version_revision | an ASCII character, e.g. `'2'` = 0x32 or `' '` = 0x20 |
| `0x3F` | 1 | language_id | 1 en-US, 2 en-UK, 3 fr, 4 fr-CA, 5 it, 6 de, 7 es, 8 nl … |
| `0x40` | 60 | info | copyright text |
| `0x7C` | 4 | min_asm_version | minimum NEO Manager version |
| `0x80` | 4 | file_space | file storage the applet requests |
| `0x84` | 4 | entry_point | offset from the header to the message handler (`0x94` for most; Calculator `0x168`) |
| `0x88` | 12 | magic | always `0, 1, 2` |
| `0x94` | | body | code, read-only data, initial data image, relocation list |
| end − 4 | 4 | footer | `0xCAFEFEED` |

- neotools and the USB `list applets` command use only the first `0x84` bytes (the header
  without the entry point). That is what `appletlist.json` contains. Our JSON has 14 entries,
  which match the files.
- The System applet (ID 0) uses the same first `0x84` bytes, but its data after `0x80` is a
  language table, not an entry point. It is never loaded as an applet image.

### Settings stream

At `settings_offset` (reported, neotools `AppletSettingsType`):
- A list of items `{u16 type, u16 ident, u16 length, data[length]}`, ended by type `0`.
- Types:
  - `0x0001` label
  - `0x0102` range32 `{default, min, max}`
  - `0x0103` option list `{default, a, b, …}`
  - `0x0105` password (6 chars)
  - `0x0106` description
  - `0x8002` applet ID
  - `0xC001` file password
- Ident bit 31 = applet-local, bit 30 = file password.
- Well-known idents: `0x1001/0x1002` on/off, `0x100C/0x100D` yes/no, `0x400B` master password.
- The OS reads and writes this through applet messages `0x1C`/`0x1D`.

### How the OS loads and calls an applet

Reported: betawise crt0/linker script; neo-re memory map.

1. At boot (`0x004130FC` in the 2012 OS) the OS walks the chain from `0x00470000`. Each image
   is `rom_size` bytes long. It stops at the first word that is not `C0FFEEAD` or past the
   CFI-derived end. Each valid header pointer goes into the slot table at `0x00000E0A`, the ID
   into `0x00000E92`, and an A5 value into `0x0000355E`. Applets are executed **in place in
   flash** (position independent code).
2. The OS calls the applet at `header + entry_point` with the C calling convention:
   `entry(u32 message, u32 param, u32 *status)`, arguments on the stack, A5 = the applet's RAM
   block. On the first call (`MSG_INIT` = `0x18`), betawise's crt0 does three things:
   - copies its initial data image to A5
   - clears bss
   - applies a list of 32-bit fixups: positive values are relative to the image, values with
     bit 31 set are relative to A5
3. Main messages:

| Message | Meaning |
|---|---|
| `0x00` | idle |
| `0x18` | init |
| `0x19` | set focus (the applet runs) |
| `0x1A` | kill focus |
| `0x1B` | refresh |
| `0x1C` | settings read |
| `0x1D` | settings write |
| `0x20` | character |
| `0x21` | raw key word |
| `0x25` | low battery |
| `0x26` | get ID |
| `0x300xx` | USB keyboard session |
| `0x400xx` | USB direct session |
| `0x10xxx`, `0x20xxx` | ADB/PS-2 (AS3000 heritage) |
| `0x500xx` | AlphaHub |

   The full list is in betawise `os3k/os3k_applet.h`.

### OS services (syscalls)

- Applets call the OS through **Line-A opcodes**. A two-byte `0xA000 + 4 × n` is placed where a
  function would be, and the applet calls it with `jsr`.
- The Line-A exception (vector 10, RAM `0x00000028` → `0x00426768` in the 2012 OS) then does
  three things:
  - reads the opcode at the stacked PC
  - indexes the OS jump table with `(opcode & 0x0FFF) / 4`
  - jumps there with the caller's stack arguments intact
- Results come back in D0. Some services return a pointer in A0; betawise bridges A0 ↔ A1 for
  its C wrappers.
- Table size:
  - Neo 3.21: 285 slots, `0xA000..0xA470`
  - Neo 3.01 and AS3000 3.01: 237 slots, up to `0xA3B0`
- Examples:
  - `0xA000` ClearScreen, `0xA010` PutChar, `0xA030` PutString
  - `0xA048` DrawBitmap, `0xA04C` RasterOp
  - `0xA094` GetKey, `0xA0D4` SleepCentiseconds
  - `0xA288..0xA2B0` IrDA, `0xA2B8` CallSysInt
- Names, arguments and per-ROM addresses: betawise `os3k/syscall.c`,
  `research/syscalls/rom-availability.md` and `research/abi-audit/slots.tsv`.

For the emulator this means:
- **No high-level emulation is needed**. The real OS handles every trap if the CPU core
  implements Line-A (vector 10) and Line-F (vector 11) exceptions correctly.
- The `m68000` Rust crate neo-re uses does not do this by itself; neo-re added it.

## Font applets

- Font applets have flags `0xFF000031` and IDs `0xAFxx` (stock) or `0x71xx` (third party,
  in `extra-fonts/`).
- The name starts with "Neo Font - ".
- The image holds a font header and glyph tables:
  - betawise `fonts/FontApplet.c` and `fontgen.py` write this format
  - `os3k_display.h` has the `FontHeader_t` layout
  - the ROM system fonts are returned by `CallSysInt(0x0700/0x4000)`
- Layout, found in all 19 font applets of the backup and in what the user's
  [neofontlib](https://github.com/mls-m5/neofontlib) (used by their `neo-font-editor`)
  writes; `tools/neo_font.py` reads it:
  - The 16-byte **font information block**: height, maximum width and maximum glyph bytes
    (= maximum width × bytes per column; one byte each), a pad byte, then three long words:
    the file offsets of the width table, the offset table and the bitmap.
  - It sits directly in front of the footer `CAFEFEED`, except in Extra Large, which has
    two bytes of padding first. (Earlier versions of this page took the last word of the
    block, the bitmap offset `$000002xx`, for a separate `02 xx` word.)
  - Where it is: every font applet has the same loader code. It finds the block with
    `movea.l #x,a0` at `$142` and `lea (-2,pc,a0.l),a0` at `$148`, so the block is at
    `$14A − 2 + x`. neofontlib finds it the same way, and so does `neo_font.py`, which falls
    back to the footer if the code differs.
  - At `MSG_INIT` the loader (e.g. `$0138`) copies the block to its A5 data and adds the
    applet's address to the three offsets.
  - neofontlib writes a new font from that fixed loader code (taken from a stock font) plus
    the font name at `$1F2`, the bitmap, the width table, the offset table and the block,
    and patches the loader's `movea.l` operands to the new block.
  - Width table: 256 bytes, one per character code. Offset table: 256 big-endian words,
    each glyph's offset into the bitmap. It starts right after the widths or, when they
    begin at an odd offset (Medium), one pad byte later.
  - A glyph of width w is stored like the LCD's RAM: for each band of 8 rows, w column
    bytes, bit 0 on top.
  - Messages: 1 returns the name (e.g. "Custom Font 1"), 2 the header in A5, and 6 the
    height (the header's first byte).

## NEO Manager USB protocol

Direct mode, PID `0xBD01`, one bulk OUT and one bulk IN endpoint, all transfers in 8-byte
packets (reported, neotools `device.py`/`message.py`, neo-re `docs/2026-03-31-direct-usb-driver-notes.md`).

### Session

| Step | PC sends | Neo answers |
|---|---|---|
| hello / ping | 1 byte `0x01` | 2 bytes: protocol version, big-endian (must be ≥ `0x0220`) |
| reset | 8 bytes `"?\xFF\x00reset"` | nothing |
| switch applet | `"?Swtch"` + applet ID (u16) | 8 bytes `"Switched"` |
| commands | 8-byte command blocks, see below | 8-byte response blocks |
| end | reset again | |

neotools wraps every command in hello → reset → switch to applet 0 (System) or the target
applet → command → reset.

### Command block

Eight bytes:
- byte 0: command
- bytes 1..6: arguments (big-endian fields of 1–4 bytes at fixed positions)
- byte 7: checksum = sum of bytes 0..6, mod 256

Responses have the same layout. A wrong checksum or command gives `0x8F`.

Bulk data after a command is sent in blocks of up to 1 KiB:
- sender announces `(len32, sum16)`, where sum16 = sum of all data bytes mod 65536
- the data follows in 8-byte USB packets

| Cmd | Arguments | Response | Use |
|---|---|---|---|
| `0x00` | — | `0x40` (len32, sum16) + data | OS version: name at +6, build date at +0x19 |
| `0x02` | len32, sum16 | `0x42`, then data, then `0x43` | write one block (≤ `0x400`) |
| `0x04` | first32, count16 | `0x44` (len32, sum16) + `count × 0x84` header bytes | list applets. Ask for at most 7 at a time; more can crash some Neos. |
| `0x05` | `5`, applet16 | `0x45` | remove applet |
| `0x06` | size32, ram16 | `0x46` | begin applet write; then per block: `0x02` + data + `0x0B` (`0x47`); finally `0x07` (`0x48`, slow) |
| `0x08` | — | `0x52` | restart (back to HID keyboard mode) |
| `0x09` | baud32 | `0x4A` / `0x86` | set baud rate (serial/AlphaHub heritage) |
| `0x0C` / `0x0D` | flags, applet16 | `0x4B` | get / set applet settings |
| `0x0F` | 0, applet16 | `0x53` (len32) | read applet image (ID 0 = System → `romdump.os3kos`) |
| `0x10` | — | `0x4D` (len32, sum16) + data, or `0x4E` empty | read the next block of a pending read |
| `0x11` | — | `0x4F` | erase all applets (slow) |
| `0x12` | index32, applet16 | `0x53` | read file (text) |
| `0x13` | index, applet16 | `0x5A` + 40 bytes | file attributes, below; `0x90` = no such file |
| `0x14` | index8, len24, applet16 | `0x50` | write file; data via `0x02`; confirm with `0x15` (`0x51`) |
| `0x16` | — | `0x54` | clear segment map (OS update) |
| `0x17` | ? | `0x55` | erase segments (OS update) |
| `0x18` | — | `0x56` | enter Small ROM updater |
| `0x1A` | — | `0x58` (flash32, ram16 × 256) | free space. Small ROM answers `0x92`. |
| `0x1B` | select32, applet16 | `0x59` (ram32, files16) | space used by an applet |
| `0x1C` / `0x1F` | as `0x12` / `0x14` | | raw file read / write (no text conversion) |
| `0x1D` / `0x1E` | index, applet16 | `0x5B` / `0x5C` | set file attributes / commit |

Error responses:

| Code | Meaning |
|---|---|
| `0x86` | bad baud rate |
| `0x8A` | unknown applet |
| `0x8F` | protocol/checksum |
| `0x90` | parameter error (error32) |
| `0x91` | out of memory |

### File attributes (40 bytes)

| Offset | Size | Field |
|---|---|---|
| `0x00` | 16 | name (NUL terminated) |
| `0x10` | 8 | password (≤ 6 chars) |
| `0x18` | 4 | minimum size |
| `0x1C` | 4 | allocated size |
| `0x20` | 4 | flags: `0x02` = current file, `0x04` = set once opened |
| `0x25` | 1 | file space code |
| `0x26` | 2 | unknown |

The file space code maps to AlphaWord's file keys with this table, index = space 0..8:
`FF 2D 2C 04 0F 0E 0A 01 27`. The codes are hard-wired.

### AlphaWord text encoding

The Neo's own 8-bit character set plus soft-break codes (neotools `text_file.py`, character
maps in `neotools/character_map/`):

| Code | Meaning |
|---|---|
| `0x0D` | newline |
| `0x81` (`0xA1` in old versions) | soft line-break space |
| `0x8D` (`0xA3` old) | soft tab |
| `0xAD` | line-breaking hyphen (exported as `-`) |
| `0x8F` | invisible break marker |
| `0xB0 x 0xB0` | escape: x is a literal character (NEO Manager writes these; OS 3.14 shows `B0 A3 B0` as £) |
| `0xB0` alone | ° (AlphaWord stores a typed ° as a raw `B0`) |
| `0xA1..0xBF` | Latin-1, stored raw by AlphaWord on OS 3.14 (£ = `A3`, § = `A7`). neotools calls `A4`/`A7` unused and `A3` an old tab, which is not what OS 3.14 does |

Checked in matneo (OS 3.14, reading the bytes over USB): typing `a°bc` stores `61 B0 62 63`;
`£` and `§` are `A3` and `A7`; a hyphen or space at a line wrap stays `2D`/`20`. matneo
writes ° as `B0 B0 B0` so that "°x°" cannot read as an escape (`neo_protocol_test`).

## The user's `appletlist.json`

These are the 14 applets on the user's Neo (verified against the files):

| ID | Name |
|---|---|
| `0x0000` | System UK 3.2 (rom_size `0x42000`, settings at `0x2E242`) |
| `0xA000` | AlphaWord Plus UK 3.1 |
| `0xA003` | KAZ |
| `0xA002` | Calculator |
| `0xA007` | Control Panel UK |
| `0xAF00` | Small |
| `0xAF75` | Medium |
| `0xAF02` | Large |
| `0xAF73` | Very Large |
| `0xAF03` | Extra Large |
| `0xA006` | Beamer |
| `0xA005` | SpellCheck UK |
| `0xA017` | Thesaurus UK |

The UK NEO Manager package has more applets: AcceleratedReader, KeyWords Wireless,
MathsFacts, Responder, Text2Speech update, Wireless File Transfer, Wireless Update.

## Sources

- betawise: [`os3k/os3k_applet.h`](https://github.com/betawise/betawise/blob/main/os3k/os3k_applet.h)
  (header, messages, USB request record), `os3k/crt0.S`, `os3k/os3k.lds`, `os3k/syscall.c`,
  `research/syscalls/`, `research/usb/native-usb.md`.
- lykahb/neotools: [`neotools/message.py`](https://github.com/lykahb/neotools/blob/master/neotools/message.py),
  `device.py`, `file.py`, `applet/constants.py`, `applet/manager.py`, `text_file.py`.
- ioma8/neo-re: `docs/2026-03-31-direct-usb-driver-notes.md`, `docs/2026-03-31-smartapplets-dataflow.md`,
  `docs/2026-04-20-alpha-emu-memory-map.md`.
- isotherm/asneo-emu: `src/mame/skeleton/neo_firmware.h`, `docs/R6_FLASH_SEGMENT_ALIGNMENT_20261114.md`.
- Own checks: `tools/research/dis68k.py`; the applet header table above was verified with a
  short script over `alphasmart-neo-backup/**/*.os3kapp`.
