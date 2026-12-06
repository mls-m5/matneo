# Moving files between a Neo and a computer

How the real Neo moves text to and from a computer over USB, and why the
computer's keyboard layout matters in one mode but not in the other. Protocol
details are in [file-formats.md](file-formats.md#neo-manager-usb-protocol);
the hardware in [hardware.md](hardware.md#usb).

## The two USB modes

| Mode | USB identity | How text moves | Layout dependent? |
|---|---|---|---|
| Keyboard mode (default) | HID keyboard, VID `081E` PID `BD04` | **Send** "types" the file into the focused program, one key press per character | **yes** |
| Direct mode | vendor class, PID `BD01`, one bulk IN + one bulk OUT endpoint | the file's bytes are read over the bulk endpoints by NEO Manager, neotools or our own tool | no |

### Keyboard mode and layouts

A USB keyboard does not send characters. It sends *key positions* (HID usage
codes: "the key right of L", "the key left of 1"…), and the computer turns them
into characters with its own layout setting. When the Neo sends a file it
looks up, for each character, which key and modifiers would produce it **on a
US/UK keyboard** (the tables in the firmware, see hardware.md) and sends those
key presses.

So if the computer is set to Swedish, the Neo's `;` arrives as `ö`, `[` as `å`,
`'` as `ä`, `/` as `-` and so on, and characters such as å, ä, ö cannot be sent
at all (the Neo's firmware has no Swedish keyboard table). Work-arounds:

- switch the computer to the same layout as the Neo (English UK/US) while
  sending, or
- use direct mode, which does not involve layouts at all.

### Direct mode (layout independent)

The computer asks the Neo to switch from keyboard mode to direct mode with
five HID SET_REPORT requests (data bytes `E0 E1 E2 E3 E4`); the Neo then
re-enumerates as `BD01` and answers 8-byte command blocks (list applets, read
file N of applet X, write file…). Reading a file gives its raw bytes in the
Neo's 8-bit character set; the host converts them to text (newlines are
`0x0D`, soft line breaks `0x81`, see the encoding table in file-formats.md).

Existing host tools for this:

- [neotools](https://github.com/lykahb/neotools) (Python, Linux/macOS):
  `neotools files read-all --path DIR` exports all AlphaWord files,
  `neotools files write` sends a text file back. This is what made the dumps in
  `alphasmart-neo-backup/`.
- NEO Manager (Windows/macOS, the original tool, in the backup as zip files).
- [ioma8/neo-re](https://github.com/ioma8/neo-re) `alpha-cli` (Rust).

Characters outside the Neo's character set are the only limitation: å, ä and
ö exist in the Neo's font (the Swedish/Danish font applets in the backup) but
how they are encoded in AlphaWord files still has to be checked.

## In matneo

Planned (roadmap U2/U3):

- **U2**: emulate the ISP1763A USB controller far enough that the emulated Neo
  can be "plugged in", first logging what the firmware does, then answering the
  direct-mode protocol from a host-side endpoint inside the emulator (file
  export from the emulator without any USB hardware).
- **U3**: `matneo-usb`, a small Linux tool (usbfs, no libusb needed) that talks
  direct mode to a real Neo. Written (`src/usb_main.cpp`,
  `src/usbfs_transport.cpp`, protocol in `src/neo_protocol.cpp`, tested
  against a simulated Neo in `test/neo_protocol_test.cpp`) but **not yet tried
  on a real Neo**:

  ```sh
  build/matneo-usb info                # OS version and applets
  build/matneo-usb files               # AlphaWord's files
  build/matneo-usb get 1               # File 1 as UTF-8 on stdout
  build/matneo-usb get-all backup/     # backup/File 1.txt ... File 8.txt
  build/matneo-usb put 2 text.txt --yes   # replace File 2
  build/matneo-usb files --applet FF71    # matneo Edit's files
  build/matneo-usb keyboard            # back to keyboard mode
  ```

  The device node needs read/write access: a udev rule such as
  `SUBSYSTEMS=="usb", ATTRS{idVendor}=="081e", MODE="0660", GROUP="plugdev"`
  in `/etc/udev/rules.d/50-alphasmart.rules` (the tool prints this when access
  is denied). å, ä and ö are converted to and from the Neo's character set
  (Windows-1252 in the upper half).
