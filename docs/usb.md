# USB

The emulated Neo can be plugged into an emulated PC:
- It enumerates as the HID keyboard **081E:BD04**.
- Its Send key types the open file as keyboard reports.
- After NEO Manager's five SET_REPORT requests it re-enumerates as **081E:BD01** (direct
  mode).
- In direct mode `NeoProtocol` (main's host side of the NEO Manager protocol) lists and reads
  the AlphaWord files.

All of this runs the stock OS 3.14 USB driver. No high-level shortcuts.

| Part | File |
|---|---|
| ISP1763A peripheral controller (register level) | `src/isp1763.*` |
| The PC side, at transaction level | `src/usb_host.*` |
| `INeoTransport` over the emulated bulk endpoints, mode switch, HID decoding | `src/usb_neo_transport.*` |
| Wiring: CSD window, INT → IRQ5, cable pins | `EmulatorSession::setUsbCable` |
| Tools | `matneo-check --usb-*` |

## How the OS notices the cable

Verified in OS 3.14. The event loop calls `SystemHandleEvents` (`0x00418794`). With mask
value 4 it calls `0x00417D0E`, which asks `0x004258A8` and then `0x004257BC` for the
connection type:

1. It drives PF6 and PB1 low, waits, then releases PB1 (input) and polls it up to 1000 times.
2. If **PB1 stays low**, nothing is plugged in (type 0).
3. If PB1 reads **high**, something is plugged in:
   - **PF7 high** → type 6 (ignored by `0x417D0E`)
   - else **PM1 high** → type 4
   - else `0x0041FD98` runs → **type 3 = USB to a PC**, which starts the USB code
     (`0x0041C9C2`, keyboard loop `0x0041CA36`)

By default the emulated Neo runs on batteries: PB1 and PF6 read low (type 0; see
[hardware.md](hardware.md), Power). `EmulatorSession::setUsbCable(true)`:
- sets port B to `FF` (PB1 high from the cable's pull-up), port F to `7F` (PF7 low; PF6 high,
  external power) and port M to `FD` (PM1 low)
- gives the chip VBUS

The OS then shows "Making USB connection...". Unplugging sets PB1 and PF6 low again. Coming
from the battery state, the OS reads no short key press for the first seconds after it notices
the cable (the `usb_keyboard_send` test presses Send 6 s after plugging in).

## The controller (`Isp1763`)

ISP1763A datasheet Rev. 04, section 11 (`/pis/tools/docs/ISP1763A.txt`).

- 16-bit registers at `$02000000 + register`. The OS's helpers are `$004500B8` (read) and
  `$004500FC` (write).
- **One-byte registers are written with `move.b` to the even address.** The 68000 drives the
  byte on both halves of the data bus, and the chip takes it from the low byte. So `write8`
  stores the byte in the low half: Endpoint Index `$2C` = `00..0F`, `20` = setup buffer.
- The data port is little endian: the first byte is in the low half of a word.
- What the OS does after the cable is detected:
  1. Reads the chip ID `$70/$72` = `0x00176320` (anything else stops with
     "Usb1763.c, Number: 186").
  2. Writes `$B6 = 0008`, unlock `$7C = AA37`, and soft reset (Mode bit 4).
  3. Writes OTG control: set `$E4 = 0081` (port to the peripheral, **D+ pull-up = connect**),
     clear `$E6 = 0006`.
  4. Configures the endpoints:

| Endpoint | Max packet | Notes |
|---|---|---|
| EP0 | 64 | |
| EP1 OUT/IN | 64 | |
| EP2 OUT | 64 | |
| EP2 IN | 8 | the HID report endpoint in keyboard mode |

  5. Writes `Address = 80` (DEVEN), `DcInterruptEnable = 9DF9`, and Mode GLINTENA.
  6. Polls DcInterrupt `$18` and HcInterrupt `$D4`.
- Modelled:
  - Address, Mode (VBUSSTAT), DcInterruptEnable/DcInterrupt (write 1 to clear)
  - Endpoint Index, Control Function (STALL, STATUS, DSEN, VENDP, CLBUF)
  - Data Port, Buffer Length, DcBufferStatus, MaxPacketSize, Endpoint Type
  - Chip ID, OTG control set/clear, HcInterrupt (`0x0040` at reset, write 1 to clear)
  - The other registers are plain storage with their reset values.
- **INT**:
  - The pin is asserted while `DcInterrupt & DcInterruptEnable` with GLINTENA, or while
    `HcInterrupt & HcInterruptEnable`.
  - It drives the DragonBall's **IRQ5** (betawise found the level-5 wrapper `$4203C4`
    checking ISR bit 20).
- **Control write status stage**: the OS sets STATUS for no-data requests and after IN data
  stages. After a control write data stage (HID SET_REPORT), only its ISP1161 driver sends
  the status packet (`$41FEF2` runs only when RAM `$41A` = 2). On the ISP1763A path the
  model therefore ACKs the status IN by itself once the firmware has read the OUT data. This
  is inferred from the firmware, which works with real PCs. The datasheet text alone would
  require STATUS.
- SW Reset (`B8h`): RESET_ALL and RESET_HC read back 0 (the OS polls them before USB
  printing; [compatibility.md](compatibility.md#print-f9)).
- Not modelled:
  - DMA
  - the host controller (USB printing: Print stops at assertion 2672 in `Usb1763.c`)
  - high speed (the Neo runs at full speed)
  - suspend/resume
  - data toggles and endpoint halt details

## The PC side (`UsbHost`)

- `UsbHost` sends tokens to the chip and retries NAKed ones. Between attempts it calls an
  `advance(seconds)` callback that runs the emulated Neo, and it sends a start-of-frame every
  emulated millisecond.
- After each control transfer it leaves the device one frame, as real hosts do. The Neo reads
  SET_REPORT data only after the status stage.
- `enumerate()` = bus reset, GET_DESCRIPTOR (device), SET_ADDRESS, GET_DESCRIPTOR
  (configuration, 9 bytes then all), SET_CONFIGURATION.
- `usb::switchToDirectMode`:
  - five `SET_REPORT` requests (`21 09 0200`, one data byte `E0`..`E4`)
  - wait until the Neo drops its pull-up and connects again
  - enumerate again
- The OS's SET_REPORT handler (`$440AE6`) knows four 5-byte sequences (table `$44F5DC`):
  - `E0..E4` → direct mode
  - `01 02 04 03 07`, `F0..F4`, `07 03 01 04 02` → other modes, **not explored**
- `UsbNeoTransport` implements `INeoTransport` on the direct-mode bulk endpoints:
  - OUT `01`, IN `82`
  - sent in 8-byte transfers like neotools
  - the Neo answers in 8-byte packets

## Results

Running against the real firmware with `matneo-check`:

```text
usb: device 081E:BD04 class 00 interface class 03 ep0 64      (keyboard mode, interrupt IN 82)
usb: direct mode 081E:BD01 at 18.213 s                         (bulk IN 82, bulk OUT 01)
usb: protocol version 0230
usb: AlphaWord file 1 "File 1" (8 bytes): usb test
usb: AlphaWord file 2 "File 2" (0 bytes):
…
```

Screens:
- In keyboard mode: "Attached to MAC, emulating keyboard. Press send to transfer "File 1"."
- In direct mode: "Connected to NEO Manager."

The Neo decides Mac or PC from the host's requests ("host detection", betawise
`research/usb`). Our enumeration order looks like a Mac to it. **Open**: what exactly it
checks; it may change the key mapping of Send.

Two things learnt about the protocol and fixed or noted:
- `NeoProtocol::readFile` read up to the *allocated* size (512 bytes). It now reads the length
  from the `0x53` response, as neotools does; the Neo does not answer block reads past the
  end.
- **Wait about 3 s after enumeration before switching to direct mode.**
  - After the host configures the device, the OS keyboard loop stays in a start-up phase
    (`$41D34E`). It services USB until about 3 s of uptime have passed, then starts the
    keyboard session: a USB_PLUG message to the foreground applet.
  - A direct session opened inside that window is simply dropped when it ends. The Neo stops
    answering in the middle of a transfer and goes back to "Attached to …, emulating
    keyboard".
  - `usb::switchToDirectMode` therefore idles `usb::keyboardSettleSeconds` (4 s) first. A
    person starting NEO Manager after plugging in never notices this.
  - Earlier versions of these notes claimed that the Neo answers "one request per dialogue"
    (after a read or write it ignored the next request). That was this window ending in the
    middle of a session, not a protocol rule: a whole session works in one dialogue.

## From the frontends

The desktop program ([frontends.md](frontends.md)) uses the same pieces (`src/usb_transfer.*`):

- **Ctrl+Shift+U**:
  - Plugs in, waits for the connect, enumerates in keyboard mode.
  - Then polls the HID interrupt endpoint once per emulated millisecond inside the normal
    frame loop (`UsbHost::tryIn`, with a start-of-frame per millisecond).
  - `HidTextCapture` turns the reports into text. After 2 quiet emulated seconds the text is
    written to `matneo-send-*.txt` (a download in the web build).
  - Pressing it again unplugs.
- **Ctrl+Shift+E / I**:
  - Unplug for a second, plug in, `usb::openDirectMode`, then `NeoProtocol` (export:
    `readTextFiles` for AlphaWord and matneo Edit; import: `writeTextFile`).
  - Then `restart()` back to keyboard mode, and unplug.
  - `NeoProtocol` is synchronous, so the session runs to the end inside one frame. The host's
    `advance` callback runs the Neo and, about 60 times per real second, handles window
    events and redraws. The window stays live; closing it cancels the session.

Things the firmware taught us here:
- **Unplugged means PB1 low.**
  - With PB1 left high (and PF7 high) the OS sees "type 6" and ignores it.
  - But the USB keyboard loop only notices a removed cable when PB1 goes low.
  - `setUsbCable(false)` therefore sets port B to `FD`.
- **Wait for a fresh connect.**
  - After an earlier session the controller still has its D+ pull-up on, so a host sees a
    device at once.
  - The firmware has not noticed the new cable yet and answers nothing.
  - `UsbHost::waitForFreshConnect` first waits (up to 3 s) for the firmware's soft reset to
    drop the pull-up, then for the new connect.
- **Send needs a moment.** The keyboard loop reacts to Send about 3 s after plugging in;
  earlier presses are ignored.
- **å, ä and ö round-trip.** An imported UTF-8 file with them shows correctly in AlphaWord.
  The Neo's upper half is Windows-1252 (`neo_protocol`'s conversion).

## Installing and removing applets

`NeoProtocol::installApplet(image)` follows NEO Manager's `UpdaterAddApplet`, as recorded by
ioma8/neo-re (`docs/2026-03-31-smartapplets-dataflow.md`):

| Command | Arguments | Reply |
|---|---|---|
| `06` begin | arg32 = file size \| (bits 16..23 of memory << 24), trailing = memory & `FFFF`; memory = header `0x08` (RAM) + header `0x80` (file space) | `46` |
| per 1 KiB block: `02` | length, sum16 | `42`, then the data, then `43` |
| per 1 KiB block: `0B` | program | `47` |
| `07` | finalize | `48` |

`NeoProtocol::removeApplet(id)` sends `05` with arg32 = 5 and trailing = the **applet ID**,
reply `45`. On OS 3.14 this works by ID (neotools does the same); a slot number gives `8A`,
"invalid applet". neo-re reports `8A` for IDs on their device, so another OS version may
differ.

Tested against the emulated Neo running the stock OS, so the OS's own flash routines drive
our `Flash` model:
- Neo with "keep me" in AlphaWord File 1, then `matneo-check --usb-install editor.os3kapp`.
- The applet list shows `FF71 matneo Edit 0.1` at once.
- After unplugging, the Applets menu lists "matneo Edit 0.1", it opens, and File 1 still
  holds "keep me". No restart is needed: the OS registers the applet itself at finalize.

### What the OS does on the flash

`--flash-log` shows every erase and program operation:

```text
flash 22.2747: program $566084..$5672CF (4684 bytes)     install of the 4684-byte editor
flash 22.3620: program $566094..$566095 (2 bytes)         remove: flags high word FF00 -> 0000
```

- **Install** programs the image word by word, directly after the last applet in the chain
  (`$566084`, not block aligned). There is no erase: the target must already be erased (FF).
  This matches neo-re's "Error: ROM not Erased" / reply `81` when it is not.
  - The `0B` after each 1 KiB block programs that block. `07` finalizes and registers the
    applet.
- **Remove** programs one word: the high word of the header's flags at `+0x10` goes from
  `FF00` to `0000`. The applet's `0xFF` flags marker is the "present" mark. The space is not
  reclaimed, so removed applets keep their flash until NEO Manager's "clear applet area"
  (`11`, reply `4F`) erases the whole applet area and the remaining applets are installed
  again.
- No block or chip erase happens in either case. A bug here on real hardware would therefore
  show up as wrong data (program can only clear bits), not as a lost block.
- Each word is written with the AMD sequence `AA 55 A0` + data, and the OS checks it by
  reading back (`$412E84`), as for its other flash writes ([flash.md](flash.md)).

Tools:
- `matneo-usb install FILE.os3kapp --yes [--replace]` and `matneo-usb remove ID --yes` for a
  real Neo; with `--emulated` against the emulated one (ctests `usb_tool_*`,
  [usb-transfer.md](usb-transfer.md)).
  These are **not yet tried on a real device**.
- `matneo-check --usb-install FILE`, `--usb-remove 0xID`, `--usb-expect-applet ID` /
  `--usb-expect-no-applet ID`, `--flash-log`.

## Printing (the Print key)

The Neo prints directly to a USB printer on its USB-A socket, as a USB host. matneo models
that path far enough for File 1 to come out of a virtual printer (**verified** in OS 3.14,
`usb_print`):

1. **Print (F9)** starts the ISP1763A's host controller each time: the SW resets
   (`$B8`), USBCMD (`$8C`) reset and run, HW Mode Control (`$B6`), the PTD skip, done and
   last maps, CONFIGFLAG (`$9C`) and port power in PORTSC1 (`$A0`).
2. **The internal hub** (datasheet 8.9.1): the EHCI root port 1 always has the chip's own
   Hi-Speed hub with the transaction translator, and the two external ports are that hub's
   ports.
   - That is why the OS insists on PORTSC1 = `$1803` (power, J state, connect change,
     connected); before the hub was modelled this failed with "Usb1763.c, 2672", and with
     a hub that cannot answer string requests with "Usb1763.c, 808".
   - The OS resets the root port, enumerates the hub (`SET_ADDRESS 2`, descriptors,
     strings, `SET_CONFIGURATION`, the hub descriptor `$29`, hub and port status), powers
     both ports and reads their status.
3. **The printer** on hub port 2 (the USB-A socket; port 1 is the OTG port the Neo also
   uses as its device port, a guess): the OS clears `C_PORT_CONNECTION`, resets the port,
   enumerates the printer as address 3, reads the printer class's **GET_DEVICE_ID**
   (`A1 00`, IEEE 1284 ID) and sends the job on bulk OUT endpoint 1.
4. **No printer**: Print finds only the hub and returns to AlphaWord without a message
   (`usb_print_no_printer`).

All transfers go through **ATL PTDs** (control and bulk; chip memory `$C00 + 32 n`, payload
from `$1000`) with the INT pin raised through the ATL IRQ OR mask; the OS waits on a
status byte set by its interrupt handler. Split PTDs (to the full-speed printer behind the
TT) use the same fields as high-speed ones for what the model needs.

**What the Neo sends** (the default device ID `MFG:Hewlett-Packard;MDL:HP LaserJet 1022;
CMD:PJL,PCL;`): **PCL**, for "hello":

```text
ESC E  ESC&k3G  ESC&s0C  ESC&a08L  ESC&a70M  ESC&l05E  ESC&l3D  ESC(12U  hello CR  ESC&l0H  ESC E
reset  CR=CR+LF  wrap on   left 8  right 70  top 5  3 lines/inch  PC-850   text      eject     reset
```

- With an Epson device ID (`MFG:EPSON;CMD:ESCPL2,...`) the job ends with CR LF LF, spaces,
  CR, form feed and `ESC @` instead (the header stays the same): the OS does read the ID.
- The OS's printer menu ("Select a printer": HP LaserJet/DeskJet/Lexmark Laser, HP
  DeskWriter, Canon, Citizen, Epson) and the `MFG:`/`MDL:`/`CMD:`/`ESCPL2`/`@EJL 1284.4`
  strings show the families it supports. How each family's output differs is **not
  explored** beyond the two IDs above.
- `printableText` (`src/usb_printer.cpp`) turns a job into text: it drops PCL/ESC
  sequences and PJL lines; a lone CR (PCL `&k3G`) becomes a new line.

**In matneo:**

- `matneo-check --printer FILE` plugs the printer in, writes the raw job to FILE and prints
  its text. `--printer-id "MFG:...;CMD:...;"` changes the device ID. With `--usb-verbose`
  every PTD and request is printed (`hc ptd 0 SETUP dev 2 ...`, `hub setup ...`,
  `printer: setup ...`).
- The desktop program: `--printer`, or **Ctrl+Shift+L** to plug the printer in or out; a
  job is saved as `matneo-print-YYYYMMDD-HHMMSS.txt` and `.prn` once the printer has been
  quiet for 2 s (ctest `desktop_print`).

**Not modelled:** the INT and ISO PTD lists (the OS uses only ATL for printing), NAK
timing (a NAKed PTD stays active and is retried on the next register access), data
toggles beyond flipping them, suspend, and the real printer's answers to anything but the
requests above. The first printer driver step on hardware is untested.

## matneo-check options

| Option | Meaning |
|---|---|
| `--usb-cable T` | only plug the cable in at T s (the Neo shows "Making USB connection...") |
| `--usb-enumerate T` | at T s: plug in, wait for the connect, enumerate, print the descriptors |
| `--usb-direct` | then switch to direct mode and read every AlphaWord file with `NeoProtocol` |
| `--usb-keyboard S` | instead stay in keyboard mode and poll the HID endpoint for S s, decoding the reports to text (US layout); press `Send` with `--press` meanwhile |
| `--usb-export DIR` | (implies `--usb-direct`) write the files read as UTF-8 `.txt` into DIR |
| `--usb-import N=FILE` | (implies `--usb-direct`) write UTF-8 FILE into AlphaWord file N before reading; repeatable |
| `--usb-unplug` | pull the cable when the USB action is done (the Neo goes back to its applet) |
| `--usb-install FILE` | (implies `--usb-direct`) install a SmartApplet, then print the applet list |
| `--usb-remove 0xID` | (implies `--usb-direct`) remove an applet by ID after the installs |
| `--usb-expect-applet ID`, `--usb-expect-no-applet ID` | exit 1 unless the applet (hex ID) is / is not in that list |
| `--flash-log` | print the firmware's flash erase/program ranges with their times |
| `--usb-expect-file TEXT` | exit 1 unless a file read (or the typed text) contains TEXT |
| `--usb-verbose` | print every SETUP and bulk packet |
| `--usb-log N` | print up to N controller register accesses with the CPU's pc |

## Tests

| Test | What it checks |
|---|---|
| `test/usb_test.cpp` (no dumps) | chip ID, write-1-to-clear interrupts, byte writes to one-byte registers, soft connect, INT gating, EP0 setup/IN/status handshakes, NAK until validated, zero-length packets, control-write auto status, STALL; `UsbHost` enumeration and bulk against a scripted fake firmware; HID usage decoding |
| `usb_read_file` (ctest, dumps) | types "usb test" into File 1, plugs in, enumerates, switches to direct mode and reads File 1 with `NeoProtocol` |
| `usb_keyboard_send` (ctest, dumps) | keyboard mode; Send types "usb test" as HID reports |
| `usb_import_export` (ctest, dumps) | imports `test/data/usb-import.txt` (with åäö) into file 2, exports all files, unplugs and checks file 2 on the Neo's screen |
| `usb_install_applet` (ctest, dumps + m68k SDK) | installs `editor.os3kapp` over USB next to "keep me" in File 1; checks the applet list, the file and the Applets menu screen |
| `usb_remove_applet` (ctest, dumps + m68k SDK) | installs, then removes `FF71` by ID; the applet is gone and File 1 is intact |
| `desktop_usb` (ctest, dumps) | the SDL program headless: Ctrl+Shift+U with Send, then I and E; checks the Send file and the exported file 3 (`cmake/check_desktop_usb.cmake`) |
