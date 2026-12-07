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
  direct mode to a real Neo (`src/usb_main.cpp`, `src/usbfs_transport.cpp`,
  protocol in `src/neo_protocol.cpp`). **Not yet tried on a real Neo.**
  - With `--emulated` (or `--emulated-state FILE`, plus `--save-state FILE`) it runs the
    same command code against an emulated Neo booted from the backup, through the
    emulated USB controller. The ctests `usb_tool_*` cover every command this way. Only
    `usbfs_transport.cpp` (finding the device, the switch, the bulk transfers) is not
    covered by any test.

  ```sh
  build/matneo-usb info                    # OS version and applets          (reads only)
  build/matneo-usb files                   # AlphaWord's files               (reads only)
  build/matneo-usb get 1                   # File 1 as UTF-8 on stdout       (reads only)
  build/matneo-usb get-all backup/         # backup/alphaword-N-File N.txt   (reads only)
  build/matneo-usb files --applet FF71     # matneo Edit's files             (reads only)
  build/matneo-usb put 2 text.txt          # shows what would be replaced; --yes does it
  build/matneo-usb install x.os3kapp       # checks the image, shows the plan; --yes does it
  build/matneo-usb remove FF71             # shows what would be removed; --yes does it
  build/matneo-usb keyboard                # back to keyboard mode
  build/matneo-usb direct                  # switch to direct mode and leave it there (for usb.html)
  build/matneo-usb --emulated info         # the same against the emulated Neo
  ```

  Safety:
  - Without `--yes`, `put`, `install` and `remove` connect, print what they would do,
    and change nothing.
  - `put` reads the file back and compares it.
  - `install` refuses an image without the `C0FFEEAD` header, with a header size that
    differs from the file size, without the `CAFEFEED` footer, with ID `0000`, or larger
    than 512 KiB. It also refuses an applet whose ID is already installed, unless
    `--replace` is given (then it removes the old one first). Afterwards it checks that
    the applet is listed.
  - `remove` refuses ID `0000` (System) and IDs that are not installed, and warns about
    AlphaWord (`A000`).
  - After any command on a Neo that was in keyboard mode, the tool sends it back to
    keyboard mode (restart, as neotools does).

  What the usbfs side does, and what is verified:

  | Step | What `usbfs_transport.cpp` does | Verified by |
  |---|---|---|
  | find | `/sys/bus/usb/devices`, vendor `081E`; refuses more than one device | — |
  | start-up window | waits 4 s before switching: the OS drops a direct session opened in its first ~3 s after enumeration | emulator ([usb.md](usb.md)) |
  | switch | detaches the kernel's usbhid driver from interfaces 0 and 1, `SET_CONFIGURATION 1`, five `SET_REPORT` (bmRequestType `0x20`, wValue `0200`, wIndex 1, data `E0`..`E4`) | neotools does exactly this on real Neos; the emulated OS accepts `0x20` and `0x21` |
  | re-enumeration | waits up to 4 s for `BD01` (about 2.6 s on a real Neo); repeats the switch once, as neotools does | neotools' notes |
  | permissions | retries `open` for 3 s on `EACCES` while udev sets up the new node | — |
  | transfers | bulk OUT and IN in 8-byte transfers, a short packet ends a read | neotools; the emulated OS accepts 8- and 64-byte packets |
  | timeouts | 2 s per reply, longer for applet program (10 s) and finalize (30 s) | emulator only |

  The device nodes need read/write access for **both** product IDs, because the Neo
  re-enumerates (from BD04 to BD01). `tools/install_udev_rule.sh` writes the rule (with
  `TAG+="uaccess"`, for the logged-in user) to `/etc/udev/rules.d/50-alphasmart.rules` if it
  is not there yet, reloads udev and asks before replacing a different file. By hand: a udev
  rule in that file; the tool prints this when access is denied:

  ```text
  SUBSYSTEMS=="usb", ATTRS{idVendor}=="081e", ATTRS{idProduct}=="bd01", MODE="0660", GROUP="plugdev"
  SUBSYSTEMS=="usb", ATTRS{idVendor}=="081e", ATTRS{idProduct}=="bd04", MODE="0660", GROUP="plugdev"
  ```

  å, ä and ö are converted to and from the Neo's character set (Windows-1252 in the
  upper half).

## First time on real hardware

A checklist for the first `matneo-usb` session with a real Neo:

1. **Back up first, with a tool known to work.** Run `neotools files read-all --path DIR`
   (or NEO Manager), so you have a copy that does not depend on `matneo-usb`.
2. Add the udev rule above. Plug in the Neo, wait until it shows "Attached to …",
   then wait 5 more seconds.
3. Start with the commands that only read: `info`, then `files`, then
   `get-all backup-matneo/`. Compare the result with the neotools backup.
4. If a command hangs or fails: unplug the Neo, plug it in, wait 5 s, and try again. A
   Neo left in direct mode ("Connected to NEO Manager") goes back to keyboard mode when
   unplugged, or with `matneo-usb keyboard`.
5. Only then try writing: `put` on an unused file (run it without `--yes` first), and
   read it back with `get`.
6. `install` and `remove` change the flash. The Neo's OS programs it itself and never
   erases a block ([usb.md](usb.md#what-the-os-does-on-the-flash)). Try them last, with
   our own applet (`build/applets/editor.os3kapp`), whose files do not matter.
7. If the Neo does not start any more:
   - Hold right Shift + Backspace while switching on, press Y and enter the password
     "tommy". This is the factory reset from the fonts' `readme.pdf`; it erases the files.
   - Or use the Small ROM updater, which survives a broken OS or applet area: hold
     **right Shift + `,` + `.` + `/`** while switching on, enter the password **ernie**, and
     the Neo waits for a USB connection. NEO Manager can then reinstall the OS and the
     applets. The Small ROM (1.05, the first flash block) is never written by any of these
     commands. The chord comes from the Small ROM's scan bytes `6E 60 62 73`
     ([hardware.md](hardware.md#reset-and-boot)). It works in the emulator (ctest
     `small_rom_updater`: "Small ROM Updater: Waiting for USB or AlphaHub connection.") but
     has not been tried on a real Neo.
   - Send an issue with the exact output of the failing command.
