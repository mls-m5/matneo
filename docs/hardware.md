# AlphaSmart Neo / Neo 2 hardware

What an emulator has to model, collected from published reverse engineering and checked
against the dumps in `alphasmart-neo-backup/` where possible. Each section says how sure
we are:

- **verified**: checked in our own images with `tools/research/*.py`
- **reported**: taken from the sources at the end, not re-checked here
- **open**: unknown or contradictory

The images used:

| File | Size | What it is |
|---|---|---|
| `neo-manager-files-uk/applets/smallos3kneorom.os3kos` | 22,554 (`0x581A`) | Small ROM, raw flash image for `0x00400000`. Starts with the reset vectors. |
| `neo-manager-files-uk/applets/os3kneorom.os3kos` | 395,264 (`0x60800`) | Full "System 3 Neo" updater package, OS 3.14, built May 23 2012. Contains the OS code. |
| `applets-uk/romdump.os3kos` (= `osdump.os3kos`) | 270,336 (`0x42000`) | The user's own device read back as "applet 0" (System UK 3.2, Jul 25 2006). **Not a bootable OS**, see [The user's romdump](#the-users-romdump). |

Addresses in this document are 68k addresses. Unless a section says otherwise, they refer to
the 2012 OS (`os3kneorom.os3kos`).

### OS version numbers

The docs call the 2012 build **OS 3.14** and the device's 2006 build **OS 3.2**; the build
dates (May 23 2012, Jul 25 2006) are what tells them apart. The numbers come from different
version fields (**verified** in the files and with `matneo-usb --emulated info`):

| Field | 2012 OS | Device (2006) | Read as |
|---|---|---|---|
| System applet header, bytes `0x3C..0x3E` (major, minor, revision character) | 3, `$14`, ' ' | 3, `$02`, ' ' | "3.14" when the minor byte is read as hex (our name); "3.20" in decimal (`appletlist.json`, `matneo-usb` applet list) |
| OS ID block at `$5FFFC4`, checked by the Small ROM | `$0304` | not dumped | |
| OS ID block copies at `$44FFC4` and `$46FFC4` (in the OS segment), sent as the USB version reply | `$0311` | not dumped | `matneo-usb info` prints the bytes in decimal: "System 3 Neo 3.17" |

The boot screen shows no version. On a device, `matneo-usb info` (or Ctrl-Shift-Option-Cmd-B)
gives the build date, which is the reliable way to tell the builds apart
([real-neo.md](real-neo.md#1-which-os-the-device-runs)).

## CPU and clock

- CPU: **Motorola/Freescale DragonBall VZ, MC68VZ328**, a 68EC000 core plus on-chip peripherals
  (PLL, chip selects, GPIO ports, 2 timers, RTC, 2 UARTs, SPI, PWM, LCD controller, interrupt
  controller). Reported by every source. Verified indirectly: the Small ROM programs VZ-only
  registers (`PLLCR`, `CSGBA..CSGBD`, port J/K/M).
- On-chip registers are at `0xFFFFF000..0xFFFFFFFF`. The firmware reaches them almost always with
  absolute-short addressing (`$F419.w` = `0xFFFFF419`). Some emulators also mirror them at
  `0x0000F000`. That mirror is a convenience: the real chip only decodes the high window.
- Clock: 32.768 kHz crystal → PLL. Verified: the Small ROM writes `PLLCR = 0x2490` at
  `0x00400434` and never writes `PLLFSR`, so `PLLFSR` keeps its reset value `0x0347`.
  - VCO = 2 × (14 × (PC + 1) + QC + 1) × 32768 with PC = `0x47`, QC = 3 → 2 × 1012 × 32768 =
    **66.32 MHz**.
  - `PLLCR` bit 7 (PRESC1) halves it, and SYSCLKSEL = 4 (÷1) → **CPU clock 33.16 MHz**.
  - This matches the "33 MHz DragonBall VZ" in the product sheets and the Hackaday teardown.
  - The full OS writes `PLLCR = 0x2490` and `0x2498` around `0x004266A6`. Bit 3 is DISPLL, used
    when the OS sleeps.
  - Formula: asneo-emu `neo_vz_core.h`, from the MC68VZ328 manual.
- Idle: the OS executes `STOP` at `0x00426752` and continues at `0x00426756` after an
  interrupt (reported, neo-re). `STOP` must be a wait-for-IRQ, not a halt.

## Memory map

| Range | Chip select | Device | Status |
|---|---|---|---|
| `0x00000000..0x0007FFFF` | CSB (CSGBB = `0x0000`, CSB = `0x0085`) | 512 KiB SRAM, battery backed by the lithium coin cell | verified (CS values); reported (size) |
| `0x00400000..0x005FFFFF` | CSA (CSGBA = `0x0200`, CSA = `0x0189`: 2 MiB, 16-bit) | NOR flash as set by the Small ROM | verified |
| `0x00400000..0x007FFFFF` | CSA = `0x018B` (4 MiB), written by the OS at `0x004170BE` | NOR flash after the OS has probed it via CFI | verified (write); reported (chip) |
| `0x00FFF000..0x00FFFFFF` | — | Mirror of the registers `0xFFFFF000..` while `SCR` DMAP (bit 2) is set, as at reset and after the Small ROM's `SCR = 0x1C` (MC68VZ328UM 3.1, 5.2.1); emulated | verified (manual) |
| `0x01000000`, `0x01000001` | CSC (CSGBC = `0x0800`, CSC = `0x0011`: 8-bit bus) | Right LCD controller: command, data | verified |
| `0x01008000`, `0x01008001` | CSC | Left LCD controller: command, data | verified |
| `0x02000000..0x020000FF` | CSD (CSGBD = `0x1000`, CSD = `0x0081`: 16-bit) | USB controller (ISP1763A on later boards) | verified (CS values); reported (chip) |
| `0xFFFFF000..0xFFFFFFFF` | internal | MC68VZ328 registers | verified |

The chip-select values come from the Small ROM init at `0x00400542..0x00400572`:
`tools/research/vz_reg_writes.py smallos3kneorom.os3kos 400000`. Decoding, following
MC68VZ328UM chapter 6:

- Group base: CSGBx bits 15..1 are address bits 28..14, so base = `(CSGBx & 0xFFFE) << 13`
  (`0x0200 << 13 = 0x00400000`).
- CSx register:

| Bits | Field | Meaning |
|---|---|---|
| 0 | EN | enable |
| 3..1 | SIZ | size |
| 6..4 | WS | wait states |
| 7 | BSW | 1 = 16-bit bus |
| 8 | FLASH | flash write timing |
| 15 | RO | read only |

- SIZ for CSA/CSB: 2 = 512 KiB, 4 = 2 MiB, 5 = 4 MiB.
- SIZ for CSC/CSD: 0 = 32 KiB.
  - CSC = `0x0011`: 32 KiB, WS field 1, 8-bit. That covers both LCD controllers
    (`0x01000000` and `0x01008000`).
  - CSD = `0x0081`: 32 KiB, 16-bit, the USB controller.
- CSA and CSD have the FLASH bit set: `0x0189`/`0x018B` → bit 8.
- CSCTRL1 = `0x2700` (Small ROM `$400542`; MC68VZ328UM 6.3.5, table 6-12), **verified**:
  - bit 13 SR16: CSB is 16-bit SRAM with UB/LB byte strobes;
  - bits 10/9/8 CWS0/BWS0/AWS0: the low bit of the 4-bit wait-state values of CSC, CSB and
    CSA (DWS0 and EWS0 clear, no size extensions);
  - together with the CSx WS fields (table above: 000 = 0, 001 = 2, … plus the low bit):
    **CSA (flash) 1, CSB (SRAM) 1, CSC (LCD) 3, CSD (USB) 0 wait states**.
  - The emulator does not add wait states to its cycle counts, so code from flash and RAM
    accesses run a little faster than on the device (**not modelled**).

A fixed map like the table is enough. Both existing emulators use one.

### Flash layout

| Address | Contents |
|---|---|
| `0x00400000..0x0040581A` | Small ROM (vector table at `0x400000`, reset PC `0x0040042A`) |
| `0x00406000..0x00406013` | OS identity block "System 3 Neo" (updater segment 2) |
| `0x00410000..0x0046FFFF` | OS image (updater segment 1). The first `0x70` bytes are the updater header, kept in flash. |
| `0x00470000..` | SmartApplet chain: OS3KApp images back to back (`C0FFEEAD` … `CAFEFEED`) |
| `0x005FFC00..0x005FFFFF` | Updater segment 3. Its last `0x80` bytes are the OS entry stubs and version block. |

- The applet area starts at `0x00470000`: the OS stores it in RAM `0x00000E8A` at `0x0041709C`
  (reported, asneo-emu R8).
- The end of the applet area (`0x00000E8E`) is computed from the flash size found by a CFI query.
  The OS copies a probe routine to RAM `0x00000490`, writes `0x98` to byte address `0x004000AA`
  and reads "QRY" from `0x00400020+`.
- If the CFI query fails, the end bound becomes too small and the OS silently refuses to
  register any applet, including AlphaWord. The emulator then boots into "Updater Mode". An
  emulator must answer CFI (reported, asneo-emu R8/R9).
- Flash chip: ST M29W320EB (32 Mbit, 4 MiB, bottom boot) is the candidate asneo-emu models.
  Older boards and the updater also know Am29LV004B/008B/800B and M29W004/008/800 (betawise
  `research/flash-b3`). **Open** which chip our unit has: only the device's CFI/ID answers
  can tell (the OS probes them itself; no dump of them exists).
- `CallSysInt(0x0800)` (ROM size) returns `0x200000` or `0x400000` from the CSA encoding.
  So 2 MiB and 4 MiB variants both exist.

### Reset and boot

1. Reset: the VZ boot chip select (CSA0) answers every address, so the CPU reads the vectors from
   flash offset 0: SSP = `0x0007FFF0`, PC = `0x0040042A` (verified in `smallos3kneorom.os3kos`).
   - An emulator can mirror flash at address 0 until the first chip-select write, or map the
     Small ROM's first 8 bytes at 0.
   - The RAM vector table at `0x00000000..0x000003FF` is filled by the OS later. For example,
     vector 10 (Line-A, address `0x28`) = `0x004266D8` after boot (read in matneo). That is
     the syscall dispatcher: `andi.l #$7FC` of the A-line word indexes the table at `$44F092`
     ([real-neo.md](real-neo.md)).
2. Small ROM init (`0x0040042A`):
   - `SCR = 0x1C`, `PLLCR = 0x2490`
   - all GPIO ports, chip selects
   - `IVR = 0x40`, `IMR = 0xFFFFFF`
   - timer 2
3. The Small ROM checks whether the user holds the entry chord. The chord keys have encoded
   key bytes `0x6E`, `0x60`, `0x62`, `0x73` (raw scan bytes, not logical key codes); the check is
   at `0x00401378`. If the chord is held, it asks for the Small ROM password ("ernie", key table
   at `0x004053EE`) and runs the Small ROM Updater ("Waiting for USB or AlphaHub connection").
   Reported by neo-re. With the matrix table below the chord is **right Shift + `,` + `.` +
   `/`**; verified in matneo (ctest `small_rom_updater`).
4. Otherwise it validates the OS. Verified at `0x00401446`:
   - Read the block at `0x005FFFC0`: `FFFFFFFF`, a version word at `0x005FFFC4` (`0x0304` in
     the 2012 image), then the name at `0x005FFFC6`.
   - Compare the name with "System 3 Neo      " at `0x00405540`.
   - Require version > `0x0300`.
   - If the check passes, call the fixed stubs at the top of the 2 MiB window.

| Stub | Code (2012 image) |
|---|---|
| `0x005FFF80` | `movea.l #$7FFF0,a7; movea.l #0,a6; jmp $418A06` |
| `0x005FFF8C`/`0x005FFF92` | `jmp $418A06` / `jmp $418C8C` |
| `0x005FFF98` | `andi.w #$F0FF,sr` then `jmp $410082` (normal OS boot) |
| `0x005FFFA2` | `jmp $413406` (OS check, called by the Small ROM) |

The OS image itself has two entries:
- `0x00410070` (`jmp $417914`) goes to "Attempting to enter the Updater Mode".
- `0x00410082` (`jmp $417062`) is the normal System boot.

So an emulator needs only the two raw images loaded at the right places:
- `smallos3kneorom.os3kos` → `0x400000`
- `os3kneorom.os3kos` split into its three segments, see [file-formats.md](file-formats.md)

After that it can reset normally. No PC poking is needed.

### Important RAM locations (2012 OS)

All reported by neo-re and asneo-emu unless marked.

| Address | Use |
|---|---|
| `0x00000400` | "I am not corrupted!" marker. If it is missing, the OS shows "An unexpected data change occurred… lithium backup battery?" (Y/N). Answering Y + Enter formats the RAM file system. Fresh emulator RAM therefore always gets this question once. |
| `0x00000414` | `0xBDDF` here at boot (checked at `0x0041707A`) makes the OS clear `0x35F4/6/8` and register all applets again; the applets' files are re-created empty (verified in matneo). |
| `0x00000490` | RAM copy of the flash CFI/program routine |
| `0x00000E0A..0x00000E89` | 32 × `AppletHeader_t*` (slot 0 = System) |
| `0x00000E8A` / `0x00000E8E` | applet flash area start / end |
| `0x00000E92` | applet ID table |
| `0x00000FD2` | file system folder table, 8 bytes per applet index (`0x00000FDA` = AlphaWord's); file entries from `0x000010D2`, 0x48 bytes each (verified, see [editor.md](editor.md)) |
| `0x0000355E` | per-applet A5 table: `0x0007D800 − data_offset` |
| `0x00003E8A` | current applet entry pointer (header + `entryPoint`) |
| `0x00005D94` | high word of the 32-bit tick count; the low word is TCN1 |
| `0x0007FFF0` | initial supervisor stack (top of SRAM) |

## Timers and interrupts

- Timer 1 is the OS tick. The OS writes `TCTL1/TPRER1/TCMP1` at `0x00424DF0`:
  - `TPRER1 = 0x20`, `TCMP1 = 0xD6D8`, `TCTL1 = 0x19`
  - The clock source is CLK32 / (0x20 + 1) ≈ **993 Hz**, and TCN1 (`0xFFFFF608`) counts at that rate.
  - The OS combines TCN1 with RAM `0x5D94` as a 32-bit time base, so a wrong rate makes the
    cursor blink and key repeat too fast (reported, neo-re).
  - The Small ROM uses `TPRER1 = 0x20, TCMP1 = 0x1F4` at `0x0040207C` (verified).
- `PLLFSR` bit 15 (CLK32) is polled at `0x0042673C`. It must toggle at 32.768 kHz.
- RTC: the OS reads `0xFFFFFB00..` (hours/minutes/seconds, day counter) as an elapsed time base
  at `0x004247CA`. `0xFFFFFB1A` (stopwatch/low counter) must change (reported).
- Interrupt controller: `IVR = 0x40`, so the user vectors are 0x40.. (verified).
  - The USB chip is wired to INT5 (asneo-emu R16).
  - Port D keyboard interrupts (`PDKBEN`, `PDIRQEN`) wake the device on a key press.
    After boot the OS has `PDKBEN = FF`, `PDIRQEN = 0`, `ICR = 0` (read in matneo), so INT0-3
    and IRQ1/2/3/6 are unused.
  - Emulated as in MC68VZ328UM 9.6 and 10.4.5:
    - INT3..0 follow PD3..0 with `PDIRQEN`, `PDPOL` (0 = active high) and `PDIRQEG`.
    - IRQ1/2/3/6 are edge-triggered when `ICR` ET1/2/3/6 is set.
    - In edge mode, writing 1 to the `ISR` bit clears the request even while the pin stays
      asserted; in level mode the write has no effect.
  - `TPRER` uses bits 7..0 only (the upper byte is "not used").
  - The OS's interrupt handlers (vectors `$10C..$118`, callbacks at `$489A`, OS 3.14 at
    `$42022C..$4203CE`) serve only TMR1, TMR2, UART1/2, RTC, WDT, KB and IRQ5 (USB). No
    external IRQ pin is used for the power key or the battery (see Power below).

## LCD

- Panel: **264 × 65 pixels** visible, monochrome.
  - `CallSysInt(0x0500)` returns 264 and `0x0400` returns 65.
  - AlphaWord's sixth text line uses row 64 for descenders.
  - Most tools use 264×64 and drop the last row. Reported, betawise `research/bible-reader`.
- Two **ST7565R-compatible** controllers, each driving one half. The chips are under epoxy, so
  this is identified from the command set, not from a marking.
  - Left: command `0x01008000`, data `0x01008001`.
  - Right: command `0x01000000`, data `0x01000001`.
  - In the emulator models, the right controller's column 0 is screen x = 132.
- Byte-wide accesses only, on the 8-bit bus (CSC).
- Init sequence (verified, Small ROM `0x00400806..`). Each command goes to both controllers
  unless noted:

| Byte(s) | ST7565R meaning |
|---|---|
| `A3` | LCD bias 1/7 |
| `A0` | ADC (segment direction) normal |
| `C0` | COM output direction normal |
| `A6` | display normal (not inverted) |
| `F8 00` | booster ratio 4× (left only) |
| `22` | V0 regulator resistor ratio (left only) |
| `81 nn` | electronic volume = contrast, nn = 0..63 (left only) |
| `2F` / `28` | power control: all on (left) / all off (right). The right controller uses the left one's supply. |
| `40` | display start line 0 |
| `B0` | page 0 |
| `10 00` | column address 0 |

- Commands the OS uses at run time (reported, neo-re `lcd.rs`, asneo-emu `neo_lcd.h`):

| Command | Meaning |
|---|---|
| `B0+p` | page p (8 pixel rows; pages 0..7 plus page 8 = the 65th row) |
| `10+h`, `00+l` | column high/low nibble |
| `40+s` | display start line (hardware scroll). **Not** a column reset. |
| `AE`/`AF` | display off/on |
| `A6`/`A7` | normal/reverse |
| `E0` | start read-modify-write: data reads do not advance the column, writes do |
| `EE` | end read-modify-write: column restored to where `E0` was given |

- Data byte = 8 vertical pixels, bit 0 at the top. A data write or read advances the column.
- **Reads return display RAM**: the cursor code uses read-modify-write. A dummy read after
  setting the address is required on a real ST7565R. **Verified**: the OS does one
  (`$0042070A`: `tst.b (a0)` dummy, then `move.b (a0),d6`; [lcd.md](lcd.md)), and the emulator
  models the bus holder.
- A status read (command port read) returns bit 5 = display off, and busy = 0.
- Contrast:
  - `CallSysInt(0x0200)` adds the stored calibration bias and sends `81 nn` only if the result
    is below 64.
  - The bias is kept in flash with a 'Y' marker (betawise `os3k.h`).
- The OS caches no full frame buffer, so the emulator renders from controller RAM.

## Keyboard

80 keys in a **16 row × 8 column matrix**. Verified in the Small ROM (`0x00400694` row select,
row table at `0x00404D7E`):

- Columns are **port D**, `PDDATA` `0xFFFFF419`, read active-low (no key = `0xFF`).
  - Small ROM: `PDDIR = 0` (input), `PDPUEN = 0`. The pull-ups are external.
  - Wake-up, **verified** in OS 3.14:
    - `$4239B6` (called before the idle sleep at `$426A38`) drives every row low (PC, PK7..2,
      PB5), sets `PDKBEN = $FF` and unmasks the keyboard interrupt (bit 6, `$4200F0`).
    - The handler `$423A08` (registered at `$422E44`) masks it again, clears `PDKBEN` and sets
      RAM `$5D12`.
    - `PDPOL`, `PDIRQEN` and `PDIRQEG` are only cleared, by the Small ROM (`$40049A..$4004AC`).
      INT0-3 are unused.
- Rows are selected by making one pin an output. The data latch is already 0, so setting the
  direction bit drives the row low. All other row pins stay inputs.

| Row | Pin | Register / bit |
|---|---|---|
| 0..7 | PC7..PC0 | `PCDIR` `0xFFFFF410` bit 7..0 (row 0 = bit 7) |
| 8 | — | no keys |
| 9 | PB5 | `PBDIR` `0xFFFFF408` bit 5 |
| 10..15 | PK7..PK2 | `PKDIR` `0xFFFFF440` bit 7..2 (row 10 = bit 7) |

- "Any key down" sets all row pins as outputs at once (`0x0040073A`):
  - `PCDIR = 0xFF`, `PCDATA = 0`
  - `PKDIR |= 0xFC`, `PKDATA &= 3`
  - `PBDIR |= 0x20`, `PBDATA &= ~0x20`
- The OS scans the same way; asneo-emu emulates exactly these three direction registers.
- An emulator should return `PDDATA = AND over all selected rows of that row's column mask`.
  Two keys on different rows can then ghost, as on the real hardware.

Key encoding used by firmware tables: `scan byte = (column << 4) | row`.

- The firmware keeps two tables, found by `tools/research/neo_keymap.py`:
  - matrix → logical key code (0x00..0x50), stored column-major
  - logical → USB HID usage
- 2012 OS: matrix at `0x0044C2B4`, HID table at `0x0044C264`.
- The same tables are in the user's romdump at file offset `0x2FC0`/`0x2F70` and are identical.

| Row | col0 | col1 | col2 | col3 | col4 | col5 | col6 | col7 |
|---|---|---|---|---|---|---|---|---|
| 0 | `]` | F6 | K | I | `=` | 8 | `,` | |
| 1 | | | | | Option (LAlt) | | special¹ | |
| 2 | F7 | | L | O | F8 | 9 | `.` | |
| 3 | `[` | `'` | `;` | P | `-` | 0 | | `/` |
| 4 | | Cmd (LGUI) | | Home | | F12 | | Esc |
| 5 | | Down | | | | | End | Left |
| 6 | | | | | KP Enter | | | Right |
| 7 | | | | | special¹ | | F11 | Up |
| 9 | Backspace | F5 | Enter | | F9 | F10 | `\` | Space |
| 10 | F3 | F4 | D | E | F2 | 3 | C | |
| 11 | Caps Lock | | S | W | F1 | 2 | X | |
| 12 | Tab | | A | Q | `` ` `` | 1 | Z | Ctrl |
| 13 | T | G | F | R | 5 | 4 | V | B |
| 14 | LShift | | NonUS `\` (UK key) | | | | RShift | |
| 15 | Y | H | J | U | 6 | 7 | M | N |

- Names are the HID usages the UK firmware sends in keyboard mode.
- The Neo-specific keys (the top row, user manual p. 2: "on/off, the eight file keys, print,
  spell check, find, clear file, home, end, applets and send"), **verified** by pressing them
  in matneo with OS 3.14:

| Label | Position (row, col) | HID usage | What the OS does |
|---|---|---|---|
| File 1..8 | F1..F8 above | `0x3A..0x41` (F1..F8) | switch AlphaWord files |
| Print | 9, 4 | `0x42` (F9) | starts printing (direct USB host; see USB) |
| Spell Check | 9, 5 | `0x43` (F10) | "File spell check complete." |
| Find | 7, 6 | `0x44` (F11) | the Find prompt |
| Clear File | 4, 5 | `0x45` (F12) | "Are you sure you want to clear the contents of this file?" |
| Home / End | 4, 3 / 5, 6 | `0x4A` / `0x4D` | |
| Applets | 6, 4 | none (`keymap::usageApplets`) | the applet menu |
| Send | 7, 4 | none¹ | send / Beamer |

  ¹ Logical `0x2A` (row 7 col 4) and `0x50` (row 1 col 6) have no HID usage: they are Send and
  Delete (betawise `KEY_SEND`, `KEY_DELETE`). The on/off key is not in the matrix (see Power).
  `keymap::positionForName` also accepts the labels ("File 1", "Print", "Spell Check", "Find",
  "Clear File").
- **The tables are language specific.** The US 2013 OS used by asneo-emu has Enter at row 9
  col 6 and `\` at row 9 col 2. The UK images swap these two and add NonUS `\` at row 14 col 2.
  Emulate the physical matrix and let the firmware's own table do the translation.
- Small ROM password keys (verified with the table above): e = `0x3A`, r = `0x3D`,
  n = `0x7F`, i = `0x30`.

## USB

- Controller:
  - The 2013 firmware probes an **NXP ISP1763A** (DC_CHIPID `0x00176320`), memory-mapped at
    `0x02000000`, 16-bit, IRQ on INT5. It is used both as a device (PC link) and as a host
    (direct USB printing). Hard drives are not supported.
  - Helpers access offsets `0x18`, `0x70`, `0x7C`, `0xC4`, `0xC6`, `0xD4`, `0xD6`.
  - One board revision was reported with an **ISP1161A** instead.
  - The older AS3000 used a PDIUSBD11 over I²C on GPIO.
  - Reported, asneo-emu R12–R16 and betawise `research/usb`. **Open** which chip our unit has
    (the OS supports both: RAM `$41A` = 2 selects the ISP1161 functions, e.g. `$41FC4C`; only
    the device can tell).
  - **Print** (F9) runs the ISP1763's host side. No input tells the OS that a printer is
    attached: the root port always holds the chip's **internal hub** (datasheet 8.9.1), so
    PORTSC1 reads `$1803`, and the OS enumerates the hub and looks at its ports. Modelled
    with a virtual printer on hub port 2 (**verified** in matneo: the OS sends PCL;
    [usb.md](usb.md#printing-the-print-key)).
  - **USB power switch** (`$41FC4C` → `$4520E2` for the ISP1763, `$44137C` for the ISP1161;
    the same code in the Small ROM at `$4045DC`), **verified** code:
    - on: PK0 to its dedicated function **PWMO2**, PE3 high, PWM2 period `$FF`, width `$80`,
      control `$0010` (enabled, SYSCLK / 4): a **≈32.4 kHz square wave** on PK0;
    - off: PK0 GPIO low, PE3 low, PWM2 off.
    - Switched on from the USB code (`$41DA16`) and off at `$41DB12`. That suggests a charge
      pump or boost converter for the USB power (**guess**).
  - The 2012 OS we run (3.14) talks to an **ISP1161A**-style four-port interface (verified
    in the code at `0x0043FE80..0x0043FFAA`): `0x02000000` HC data, `0x02000002` HC command
    (register index), `0x02000004` DC data, `0x02000006` DC command (`0xF6` = reset device).
    The HC init writes HcFmInterval (`0x8D` ← `0x27782EDF`) and HcControl (`0x81`), as in
    the ISP1161A datasheet. Before that it pulses PG3 (`PGDATA` bit 3) low, probably the
    chip's reset. During a normal boot without a cable the emulator sees no USB access.
  - Which chip the OS drives is decided at boot by `0x0041F75E` from the **Small ROM
    version** bytes at `0x00400414/5` (`01 05` in our image): version × 10 + minor ≥ 14
    stores 1 in RAM `0x041A` (the newer controller, ISP1763A path), otherwise 2 and the
    ISP1161A init above runs. With the Small ROM 1.05 from NEO Manager 3.9 the OS therefore
    takes the ISP1763A path, so that is the chip to emulate.
  - ISP1763A path (verified in OS 3.14): register access is memory mapped at
    `0x02000000 + register` (word reads/writes, a 32-bit register as two words; helpers
    `0x004500B8` read and `0x004500FC` write). Boot (`0x00452218`, called from `0x0041FDAA`)
    only pulls PG3 low, sets PM0 and waits; it does not touch the chip. Cable detection
    (`0x0041FDD6`, called from `0x0041CCC4`, `0x0041D37E`, `0x0041D3F0`, `0x00440D40`,
    `0x00440EA2`) reads chip registers `0xD4` (2 bytes) and `0x18` (4 bytes); on the
    ISP1161A path it tests PB6 instead. USB start is `0x0045223E` (from `0x004401CC`), which
    writes `0x2C` and reads `0x28` first.
  - **Cable detection** (found in task U2): `0x004257BC` drives PF6/PB1 low, releases PB1 and
    reads it. PB1 high means a cable; then PF7 high = type 6, PM1 high = type 4, otherwise
    type 3 = USB to a PC. The type is kept at RAM `$5DAF`; `$417D0E` acts on it:
    - **3**: USB to a PC (`$41C9C2`). PE2 is cleared.
    - **4**: an **AlphaHub** connection. PE2 is set. `$424CC4` switches the OS tick timer to
      SYSCLK, and `$41994C` shows "Making AlphaHub connection..." (**verified**: matneo with
      the cable in and PM1 high). Neither UART nor the USB chip is touched in the first
      4 s, so the link is probably bit-banged GPIO (**open**).
    - **6**: ignored by the event loop (`$417D20`). PE2 is cleared. **Open**: which accessory
      pulls PF7 high (an AC adapter or the SmartOption cart are guesses). All pins read high in an unplugged emulator, so it reports type 6
    and nothing happens. The emulator plugs in with PF7 = PM1 = 0 and VBUS. The full USB
    model, the firmware's register use and the enumeration results are in [usb.md](usb.md).
- Two USB personalities, same vendor `0x081E`:
  - **Keyboard mode**, PID `0xBD04`: a HID keyboard. "Send" types the text into the PC as
    key presses. This is the default when plugged in.
  - **Direct mode**, PID `0xBD01`: vendor class with one bulk IN and one bulk OUT endpoint.
    Used by NEO Manager, neotools and neo-re.
    - To get there, the PC sends five HID SET_REPORT requests to keyboard mode:
      `bmRequestType = 0x21`, `bRequest = 9`, `wValue = 0x0200`, `wIndex = 1`, one data byte
      each: `E0 E1 E2 E3 E4`.
    - The Neo then re-enumerates as `BD01` after about 2.6 s.
    - Command `0x08` (restart) returns it to keyboard mode.
  - The protocol on the bulk endpoints is in [file-formats.md](file-formats.md#neo-manager-usb-protocol).
- Inside the firmware, applets see USB as messages (betawise `os3k_applet.h`):
  - `0x300xx` = keyboard session (plug, key down/up, send poll)
  - `0x400xx` = direct bulk session (`0x40002` receive, `0x40006` send poll)
  - The OS keeps the descriptors and EP0, so applets cannot change the device class.
- AlphaHub / NEO 2 wireless: the NEO 2 adds a 2.4 GHz radio module for the "Renaissance
  Responder"/KeyWords wireless system. Wireless syscalls exist (`CallSysInt 0x0900..0x0F00`).
  **Open**: the radio's protocol. No emulator models it. The OS probes it at boot by
  bit-banging Port E bits 1 (data) and 2 (clock), Port B bit 7 and Port M bit 3 (command
  `$68`, a 16-bit ID; at least `$8500` means a radio); details in
  [compatibility.md](compatibility.md#wireless-neo-2-radio) (found in the dump at `$43F652`-`$43F8D0`).

## IR (Beamer)

- The infrared port is **IrDA SIR on UART2** of the VZ. Verified writes in the OS at
  `0x004134B4..0x00413502` and `0x004135FE..`:
  - `UBAUD2 = 0x0126` (÷2, prescaler 38 → ≈38,400 baud) or `0x0326` (÷8 → ≈9,600 baud, the
    IrDA discovery rate)
  - `NIPR2 = 0x0320`, `USTCNT2 = 0xE100` (UART, RX and TX enabled)
  - Read-modify-write of `UMISC2` (`0xFFFFF918`). Bit names from MC68VZ328UM section 14.4.5:
    - clear RTS and set RTSCONT (bits 6/7): RTS is driven by the RX FIFO
    - set **IRDAEN** (bit 5): IrDA pulse mode instead of NRZ
    - set **RXPOL** (bit 3): received data inverted
    - clear TXPOL (bit 2)
- The transceiver part is unknown; what that means for other uses of the port (IrDA SIR
  to an ESP32 or MCP2122, a 38 kHz TV-remote carrier from the UART) is in
  [ir-hardware.md](ir-hardware.md).
- The firmware contains a full IrDA stack: IrLAP/IrLMP/IAS, TinyTP, IrCOMM and IrLPT, with
  syscalls `0xA288..0xA2B0` (betawise `os3k_irda.h`).
- The Beamer applet (ID `0xA006`) uses it to beam files to another Neo or a computer.
  Printing over IR also uses it.
- UART1 (`0xFFFFF900`), **verified** code:
  - The Small ROM sets it up only in the updater's wait loop (`$401730`): 9600 baud, PE7..4 to
    their UART function. It waits for USB (`$401594`) or a byte on URX1 (DATA READY → mode 5).
    So UART1 is the serial side of "Waiting for USB or AlphaHub connection."
  - The OS has the legacy serial services (slots 79-87, betawise `os3k_serial.h`) at
    `$424ECC..$4252F0`.
  - During normal use and during the OS's "AlphaHub connection" (connection type 4, below)
    UART1 is not touched (watched in matneo).
  - **Open**: where its pins go on the board.

## Other I/O

- Power (OS 3.14, verified in the code and in the emulator):
  - Three AA cells; the SRAM is kept alive by a lithium coin cell.
  - **On/off key**: not in the key matrix and not a CPU input. It drives the power circuit:
    pressing it powers the Neo up, which resets the CPU; the OS starts warm (RAM marker at
    `$400`) and AlphaWord comes back with its text. The Two-Button On check proves the key is
    not in the matrix: with the option on (RAM `$7DC0`, Control Panel), the power-on code
    at `$426786` counts the held matrix keys and goes on only if exactly one is held and it
    is position `$29` (selector 9, bit 2 = Enter); otherwise it shows "Two-button On Option
    is enabled…" and switches off again. The check is skipped on external power (below).
  - **Switching off**: the OS pulses **PG2** low for 100 ms (`PGDATA` bit 2, an output set
    high at `$426756`; pulse at `$426A9E` and `$426ADC`). That cuts the power.
  - **Auto power-off**: an RTC alarm (callback `$426A9E`, ISR bit 4) after the idle time,
    4 minutes by default (betawise `os3k_power.h`; matneo: 4 min after the last key).
  - **Power source** (`$4257BC`, called at power-on and from the main loop through
    `$4258A8`): pulses PB1 and returns 0 when PB1 stays low (batteries), else 6 if PF7 is
    high, 4 if PM1 is high, 3 otherwise. **PF6** high means external power: the charger logic
    in `$4258A8` (PE2, `$4273FC`) runs and the Two-Button On check is skipped. Meaning of the
    codes 3/4/6: **open** (probably USB and AC adapter). The emulator defaults to batteries:
    PB1 and PF6 low.
  - **Battery voltage**: an RC timing loop, no ADC (`$4271C2`): set PM4, wait 100 loops,
    mask interrupts, clear PM4, count `btst #5,PMDATA; dbne` passes (26 cycles each, at most
    `$FFFF`) until **PM5** goes high. Raw count at `$7DDC`; normalised
    `$7DE0 = $830 × raw / calibration` (calibration `$7DD8`, from flash `$4003F0` or `$830`);
    millivolts `= 7881064 / normalised + 997` (`$427382`). Discharge percent from a curve per
    battery type (`$7DD4`: 1 alkaline, table `$44C576`; 0 NiMH, `$44C5FA`): alkaline is 0 %
    below 2340 (4.36 V) and 100 % above 3284 (3.40 V).
  - **Low battery**: `$4273B0` measures every 10 minutes (every minute once low); at 98 %
    discharged or more the main loop shows "Low Battery. Install new batteries." and sends
    `MSG_LOW_BATTERY` (`$25`) to the applet. The Control Panel's "Display battery status"
    shows 100 minus the percentage with a battery icon.
  - The emulator: `Machine::setBatteryMillivolts` (default 4500 mV = full), PM5 rises
    (7881064 / (mV − 997)) × 26 cycles after PM4 falls; `matneo-check --battery MV`,
    `--battery-at T:MV`.
  - **RTC**: the OS uses it as an elapsed-time base and for the auto power-off alarm only;
    the Neo shows no clock or date (user manual), so the emulated RTC is not set from the
    host time.
    - A reset does not change `RTCTIME` and `DAYR` (MC68VZ328UM table 3-1: `0xXXXX00XX`,
      `0x0xxx`), and CLK32 runs on the backup supply. So the emulator keeps them across
      `reset()`/power-on and lets the RTC count while the Neo is off
      (`DragonBall::tickClock32Only`).
    - The OS clears both at every start anyway (`$4246D4 clr.w $FB1A.w`,
      `$4246D8 clr.l $FB00.w`) and reads them as seconds since the start (`$424756`). The
      state file (RAM + flash) therefore does not need the RTC; a loaded state boots like a
      power-on.
  - The Small ROM sets a GPIO bit and waits before LCD init (`0x004007F0..`). This is probably
    the LCD supply enable.
- The Small ROM and the OS write `0xFFFFF510..0xFFFFF516` (PWM2) only in the USB power switch
  (see USB): a 32.4 kHz square wave on PK0, not the LCD or a beeper (**verified** code; its
  purpose is a guess).
- Watchdog (VZ) exists; asneo-emu wires it to a hard reset.

## The user's romdump

`applets-uk/romdump.os3kos` is what neotools `applet fetch 0` returns: a window of
`rom_size = 0x42000` bytes starting at the System applet header. Layout (verified):

| File offset | Contents |
|---|---|
| `0x0000..0x3FFF` | System applet header (`C0FFEEAD`, "System UK" 3.2, language table), settings, resources and pointer tables. The keyboard tables are at `0x2F70`/`0x2FC0`. |
| `0x4000..0x10FFF` | zero |
| `0x11000..0x11E45` | mostly zero; ends with the OS entry stubs and "System 3 Neo / Jul 25 2006, 14:49:35" (same structure as the 2012 block at `0x005FFF80`) |
| `0x11E46..0x41FFF` | the word `0x2F48` repeated (filler, not code) |

- Its absolute pointers go to `0x005C0000..0x005E7xxx`. So the 2006 OS 3.2 ran from the top of
  the 2 MiB flash (betawise lists Neo 3.01 syscalls at `0x005Cxxxx`). In 2012 the OS moved to
  `0x00410000`.
- The dump does **not** contain that OS code, so it cannot be booted.
- To emulate the device, use the 2012 `os3kneorom.os3kos` + `smallos3kneorom.os3kos`, which
  NEO Manager 3.9 installs anyway. The user's applets (`*.os3kapp`) load on top of that.

## Existing projects

| Project | What it has |
|---|---|
| [ioma8/neo-re](https://github.com/ioma8/neo-re) | Most complete RE notes. Rust direct-USB client, applet SDK, `alpha-emu` (Rust, `m68000` crate). Boots the 2012 OS to AlphaWord with LCD and keyboard. Docs: memory map, keyboard matrix, USB. |
| [isotherm/asneo-emu](https://github.com/isotherm/asneo-emu) (also SamDelorean/asneo-emu) | MAME driver `alphasneo.cpp` (docs in Spanish). VZ core, ST7565 LCD pair, keyboard, M29W320EB NOR with CFI, ISP1763 skeleton, UART/SIR. Boots to AlphaWord. Moved to SamDelorean/mame-as3k branch `asneo-emu`. |
| [isotherm/mame](https://github.com/isotherm/mame) branch `alphasmart` | Upstream-style MAME work on AlphaSmart Pro/3000 (MC68328 + PDIUSBD11). Basis for the AS3000 tests in betawise. |
| [betawise/betawise](https://github.com/betawise/betawise) (fork of isotherm/betawise) | C SDK for SmartApplets: header, crt0, linker script, syscall table, extensive per-syscall research notes for AS3000 3.01, Neo 3.01 and Neo 3.21. |
| [lykahb/neotools](https://github.com/lykahb/neotools) | Python NEO Manager replacement (port of AlphaSync). Used to make `romdump.os3kos` and `appletlist.json`. |
| [linksdeity/NeoSync](https://github.com/linksdeity/NeoSync), [duggan/NanoNeo](https://github.com/duggan/NanoNeo), [Maryo-23/AlphaSmart-NEO2-Manager](https://github.com/Maryo-23/AlphaSmart-NEO2-Manager) | File sync tools (Windows, macOS, Linux). |
| [libresmart/denada](https://github.com/libresmart/denada) | ESP32 open-hardware Neo replacement, not an emulator. |

## 68000 test suites

- [SingleStepTests/680x0](https://github.com/SingleStepTests/680x0) (Tom Harte; formerly in
  TomHarte/ProcessorTests, now archived). Folder `68000/v1/`, one gzip JSON per instruction
  form (e.g. `ASR.b.json.gz`): 124 files, about 1,000,060 tests, about 190 MB.
  - Each test is an object with `name`, `initial` and `final` (d0–d7, a0–a6, usp, ssp, sr,
    pc, `prefetch` = the two prefetch words, and `ram` as `[address, byte]` pairs), plus
    `length` (cycle count).
  - Newer versions include bus transactions. Check the README for the exact fields.
  - Known pitfalls reported by users: address-error cases, DIVS overflow timing, CHK, and
    ADDQ/SUBQ.L to An timing.
- [SingleStepTests/m68000](https://github.com/SingleStepTests/m68000): the same format, generated
  with MAME's microcoded 68000 core.

## Sources

- ioma8/neo-re: `docs/2026-04-20-alpha-emu-memory-map.md`, `docs/2026-04-21-keyboard-matrix-map.md`,
  `docs/2026-03-31-direct-usb-driver-notes.md`, `alpha-emu/src/{lcd,keyboard,memory}.rs`.
- isotherm/asneo-emu: `src/mame/skeleton/{alphasneo.cpp,neo_lcd.h,neo_keyboard.h,neo_vz_core.h,neo_nor.h,neo_isp1763.h}`,
  `docs/R1`, `R6`, `R8`, `R9`, `R10`, `R12`, `R16`.
- betawise: `os3k/os3k.h` (CallSysInt), `os3k/os3k_applet.h`, `os3k/os3k_irda.h`,
  `research/bible-reader/lcd-and-controls.md`, `research/usb/native-usb.md`,
  `research/syscalls/rom-availability.md`, `research/flash-b3/`.
- lykahb/neotools: `neotools/device.py`, `neotools/message.py`.
- Hackaday, [AlphaSmart Neo teardown](https://hackaday.com/2020/11/05/alphasmart-neo-teardown-this-is-the-way-to-write-without-distractions/) (board photos, 33 MHz DragonBall VZ).
- [Wikipedia: AlphaSmart](https://en.wikipedia.org/wiki/AlphaSmart) (models and history).
- Datasheets to fetch for implementation:
  - NXP MC68VZ328 User's Manual (register map, PLL, chip selects, UART/IrDA)
  - [ST7565R](https://focuslcds.com/wp-content/uploads/Drivers/ST7565R.pdf)
  - [ST M29W320ET/EB](https://www.mouser.com/datasheet/2/389/stmicroelectronics_M29W320ET%2CEB-1206358.pdf)
  - NXP ISP1763A
- Own checks: `tools/research/vz_reg_writes.py`, `tools/research/neo_keymap.py`,
  `tools/research/dis68k.py` (capstone from `/pis/tools/pylib`).
