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
- Not modelled:
  - DMA
  - the host controller (USB printing)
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
- After a file read, the next command gets no answer until a new `reset`/`switch` dialogue.
  neotools wraps every operation in one, and so does `matneo-check`.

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
- **One request per dialogue.**
  - After a file write the Neo does not answer a second request in the same dialogue.
  - `usb::readTextFiles` therefore does `reset` + `switch` before every attribute query and
    every read, as neotools does.
- **Send needs a moment.** The keyboard loop reacts to Send about 3 s after plugging in;
  earlier presses are ignored.
- **å, ä and ö round-trip.** An imported UTF-8 file with them shows correctly in AlphaWord.
  The Neo's upper half is Windows-1252 (`neo_protocol`'s conversion).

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
| `desktop_usb` (ctest, dumps) | the SDL program headless: Ctrl+Shift+U with Send, then I and E; checks the Send file and the exported file 3 (`cmake/check_desktop_usb.cmake`) |
