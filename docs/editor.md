# matneo Edit

Our own text editor applet (roadmap A3/A4). Source in `applets/editor/`:
`editor_applet.c` (the applet), `editor_core.c` (text buffer, word wrap,
cursor and scrolling) and `keyboard_layout.c` (US and Swedish layouts). The
core and the layouts are portable C, tested on the host by
`test/editor_core_test.cpp`. Built with the [applet SDK](applet-sdk.md) as
`build/editor.os3kapp` (applet id `$FF71`, "matneo Edit" 0.1).

## Use

Open it from the SmartApplets menu (Applets key). Like AlphaWord it has
eight files, switched with the File 1-8 keys. The screen shows three rows of
text (41 columns) and a status row: the file (`*` while it has unsaved
changes), the layout and the text length.

| Key | Action |
|---|---|
| letters, digits, punctuation | insert, by the current layout |
| Enter | new line |
| Tab | a space |
| Left, Right, Up, Down | move the cursor (Up/Down keep the column) |
| Home, End | start/end of the line; with Cmd: of the text |
| Backspace, Delete | delete before/at the cursor |
| File 1 - File 8 | save the file and open another |
| Cmd-L | switch the layout between Swedish and US |
| Cmd-K | the computer's layout for Send over USB: Swedish or US |
| Send | with the USB cable in: type the open file into the computer |
| Esc | save and leave (to the applet menu) |
| Applets | the applet menu (handled by the OS) |

The layouts follow the key positions. Swedish puts å, ö and ä where a
Swedish keyboard has them: `[` (right of P) = å, `;` (right of L) = ö,
`'` = ä (shifted: Å, Ö, Ä); Option works as AltGr (`@ £ $ { [ ] } \ | ~`).
The default is Swedish.

These layouts only apply inside our own applets. The firmware's global
layout setting (used by AlphaWord) has exactly four hard-coded states
(QWERTY, Dvorak, right hand, left hand; selector byte `0x5D36`, remap table
at `0x0044C3FB` in OS 3.14), so a new global layout would need a patched OS
(reported by [neo-re](https://github.com/ioma8/neo-re),
`docs/2026-04-24-keyboard-layout-findings.md`).


## Files

The texts are files in the OS's RAM file system, in the editor's own folder:
"File 1" to "File 8", tagged with the File 1-8 key codes (`$2D $2C $04 $0F
$0E $0A $01 $27`) exactly like AlphaWord's, so file transfer tools find them
the same way (neotools and NEO Manager read files per applet; see
[usb-transfer.md](usb-transfer.md)). The text is stored as typed (Latin-1,
`\r` for a new line), without formatting codes.

- On first opening the editor creates the eight files (`FileCreate(0,
  "File n", 512, 512)` and `FileAccessTag`, as AlphaWord does at its start).
- The open file is edited in a RAM copy (at most 16 KiB). It is written back
  when leaving the editor (Esc, the Applets key: `MSG_KILLFOCUS`), when
  switching files and after 64 keys with unsaved changes: `FileOpen(id,
  rewind)`, `FileWriteBuffer(overwrite)`, `FileSetCurrentLength(length)`,
  `FileSetCurrentLength(-3)` (the saved length, as AlphaWord), `FileClose`.
- Every `MSG_SETFOCUS` reads the file again, so changes made by a file
  transfer show up. The cursor position of each file is kept in RAM.

## The OS file system (OS 3.14)

Found with `matneo-check --syscalls` on AlphaWord and in the OS code
(`$43C33C`, the file lookup); field layout from betawise `os3k_file.h`.

| Address | Content |
|---|---|
| `$0FD2` | folder table, 8 bytes per applet index (the index into the header table at `$0E0A`): `+0` address of the folder's first file entry, `+4` number of files, `+5` last used file (`$FF` none) |
| `$10D2` | file entries, 0x48 bytes each, folders one after the other; the first is the clipboard (id `$CB`) |
| `$35EC` | index of the applet whose folder is selected |

A file entry: `+0` data address, `+4` length, `+8` saved length, `+$0C`
capacity, `+$10` reserved length, `+$14` position, `+$18` password, `+$20`
flags, `+$24..$33` mirror addresses, `+$34` name (16 bytes), `+$44` id
(1-127 within the folder), `+$46` tag. The OS selects the running applet's
folder itself; an applet's file ids are 1, 2, ... in its own folder.

`matneo-check --files` prints this table (folder by folder, with the start
of each text).

## Send to a computer

With the USB cable in, the Neo is the computer's keyboard (keyboard mode,
[usb-transfer.md](usb-transfer.md)). The stock Send types a file as key
presses on a US keyboard, which goes wrong when the computer uses another
layout. matneo Edit's Send types for the computer's layout instead (Cmd-K
chooses it, the status row shows "USB PC:Swedish"):

- `layoutKeysFor` (keyboard_layout.c) turns each character into the key
  events that type it on that layout: `ö` is the key right of L, `@` is AltGr
  2 on a Swedish computer and Shift 2 on a US one. Swedish dead keys
  (´ ` ¨ ^ ~) are followed by Space, and letters without their own key are
  composed (`é` = ´ then e). Characters the layout cannot type are skipped.
- AltGr is sent as Ctrl+Alt, which Windows treats as AltGr; the Neo has no
  key for Right Alt. On Linux usually only Right Alt is AltGr, so there the
  AltGr characters (`@ £ $ { [ ] } \`) may not arrive. Not yet tried on a
  real computer: the tests decode the reports as Windows would.
- Other keys pass through by position, which is right when the Neo's layout
  (Cmd-L) is the computer's.

How it works (OS 3.14; message facts from betawise
`research/usb/native-usb.md`, checked here with `--messages` and
`--usb-verbose`): in keyboard mode the foreground applet gets the USB
messages. `MSG_USB_PLUG` ($30001) is answered with $11 (keep the editor's
screen). The Send key arrives as `MSG_USB_KEY_DOWN` ($3001E, a
`NeoUsbRequest` whose input is the key event); the editor answers 3 with up
to 32 key events in the output buffer, and again on every
`MSG_USB_SEND_POLL` ($30007) until the text is done. The OS types queued
events by key position and keeps each key down until its release event
(key | $80), and it ignores the modifier bits of an event: modifiers are
sent as presses of the modifier keys themselves (Left Shift $08, Ctrl $4D,
Option $26 = HID Left Alt). The OS copies reply-3 events into a small stack
queue, so the editor sends them in chunks.

## How it gets the keys

The OS's event loop normally translates typing keys with its own layout and
sends `MSG_CHAR` (the character), and only other keys as `MSG_KEY`
(the key event: logical key code plus modifier bits). With key release
events switched on (service 52, `SetKeyReleaseEvents`), the loop skips the
translation and sends every event, presses and releases, as `MSG_KEY`
(OS 3.14 at `$417C4C`). The editor switches them on in `MSG_SETFOCUS`,
restores the old setting in `MSG_KILLFOCUS`, ignores releases
(`NEO_MOD_KEY_UP`) and translates the rest with `layoutCharacter`.

Esc replies `NEO_REPLY_LEAVE` (7) to its `MSG_KEY`; the OS then leaves the
applet (`$417B50`). The Applets key never reaches the applet.

## Display notes

- The OS text calls with the system font give 42 columns × 4 rows. Writing
  the 42nd column moves the OS's cursor to the next row (after row 4: row 1)
  and can overwrite a character there, so the editor draws 41 columns.
- Hiding the cursor restores the cell that was under it. The editor hides
  the cursor before it redraws and shows it at the new place at the end.
- The font has Latin-1 letters: å `$E5`, ä `$E4`, ö `$F6`, Å `$C5`, Ä `$C4`,
  Ö `$D6`; the ring of å is a single pixel at this size.

## Tests

- `editor_core` (host): buffer, wrapping, cursor movement, layouts.
- `applet_editor`: boots, opens the editor, types "smörgåsbord" (with the
  `;` and `[` keys), Enter, "hej", Left, Cmd-L, `[` `]`; compares with
  `test/expected/editor-typing.png`.
- `applet_editor_reopen`: types "abc", Esc, opens the editor again; compares
  with `test/expected/editor-reopen.png`.
- `applet_editor_files`: "ett" in File 1, File 2 key, "tva", Esc; the
  `--files` listing must show both texts in matneo Edit's folder. Saves the
  state (RAM and flash) with `--save-state`.
- `applet_editor_send_swedish`: types "smörgås @ 1+1=2", plugs the USB cable
  in and presses Send; `tools/hid_decode.py` decodes the keyboard reports as a
  Swedish Windows computer and must get the same text.
- `applet_editor_send_us`: the same after Cmd-K (US computer): "smrgs @ 1+1=2"
  (a US layout has no å or ö).
- `applet_editor_reboot`: starts from that state (`--load-state`, a reset
  with the RAM kept), opens the editor and presses File 1: "ett" comes from
  the file system (`test/expected/editor-reboot.png`).

## On a real Neo

The `.os3kapp` installs like any SmartApplet: with NEO Manager, or with
[neotools](https://github.com/lykahb/neotools) over USB:

```sh
neotools applets install build/editor.os3kapp   # marked experimental by neotools
neotools applets list
```

neotools has no command to remove a single applet (`applets remove-all`
removes all of them; reinstall the others afterwards from NEO Manager's
SmartApplets folder). Not yet tried on a real device.
