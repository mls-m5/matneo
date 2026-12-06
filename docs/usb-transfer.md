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
- use direct mode, which does not involve layouts at all, or
- send from **matneo Edit** (our applet), whose Send key types for the
  computer's layout: it picks, per character, the key position and
  modifiers that produce that character on a Swedish (or US) computer,
  including å ä ö, AltGr characters and dead keys. See
  [editor.md](editor.md#send-to-a-computer). Tested in the emulator only.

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

Characters outside the Neo's character set are the only limitation. å, ä and
ö are fine: the Neo's files use Windows-1252 in the upper half, and a UTF-8
file with "åäö" imported in direct mode shows as åäö in AlphaWord and comes
back unchanged on export (tested in the emulator, `usb_import_export`).

## Moving files with another keyboard layout (short answer)

- **Direct mode** does not involve the keyboard layout at all. Use NEO Manager,
  neotools, `matneo-usb` with a real Neo, or Ctrl+Shift+E / Ctrl+Shift+I in
  matneo. Text comes out as UTF-8 files, and å, ä and ö survive both ways.
- **Keyboard mode (Send)** depends on the layout of the computer that receives
  the key presses. In the emulator, Send is captured below the layout: matneo
  decodes the Neo's HID reports with the US layout the Neo's firmware assumes.
  So Send capture in matneo also gives the right ASCII text whatever your PC's
  layout is. Only characters the Neo cannot type on a US keyboard (å, ä, ö)
  are missing.
- **matneo Edit's Send** types for the computer's layout (Cmd-K: Swedish or
  US): "smörgås @ 1+1=2" should arrive as written on a Swedish PC (tested in
  the emulator, not yet on a real Neo); `tools/hid_decode.py --layout swedish` decodes the emulator's
  reports the same way a Swedish computer would (test
  `applet_editor_send_swedish`).


## In matneo

- **U2 (done)**: the emulated Neo has an emulated USB cable
  ([usb.md](usb.md)). From the desktop program:

| Keys | What happens |
|---|---|
| Ctrl+Shift+U | Plugs the cable in or out. While it is in (keyboard mode), press **Send** on the Neo: the text it types is saved as `matneo-send-YYYYMMDD-HHMMSS.txt` (UTF-8) once it has been quiet for 2 s, and the path is printed. |
| Ctrl+Shift+E | Plugs in, switches to direct mode and writes every AlphaWord file (and matneo Edit's, applet `FF71`) as `alphaword-N-File N.txt` into a new `matneo-export-YYYYMMDD-HHMMSS/` folder (`--export-dir DIR`, default `.`). Then it restarts the Neo into keyboard mode and unplugs. |
| Ctrl+Shift+I | The same session, writing each `--import-file N=FILE` (UTF-8) into AlphaWord file N. |

  `matneo-check` has the same as options: `--usb-export DIR`,
  `--usb-import N=FILE`, `--usb-keyboard S` with `--press T:Send`; see
  [usb.md](usb.md#matneo-check-options).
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
