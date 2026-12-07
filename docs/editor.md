# matneo Edit

Our own text editor applet (roadmap A3/A4). Source in `applets/editor/`:
`editor_applet.c` (the applet), `editor_core.c` (text buffer, word wrap,
cursor and scrolling), `font_view.c` (text drawn with a font applet) and
`keyboard_layout.c` (US and Swedish layouts). The core and the layouts are
portable C, tested on the host by
`test/editor_core_test.cpp`. Built with the [applet SDK](applet-sdk.md) as
`build/applets/editor.os3kapp` (applet id `$FF71`, "matneo Edit" 0.1).

## Use

Open it from the SmartApplets menu (Applets key). Like AlphaWord it has
eight files, switched with the File 1-8 keys. The text is drawn in one of the
installed fonts (Small by default: five rows of about 50 characters; Cmd-F
chooses another), and the bottom row is the status row, white on black: the
file (`*` while it has unsaved changes), the layout and the text length, or a
message. The status row hides when you type (see [below](#the-status-row)).

| Key | Action |
|---|---|
| letters, digits, punctuation | insert, by the current layout (replaces the selection) |
| Enter | new line |
| Tab | a space |
| Left, Right, Up, Down | move the cursor (Up/Down keep the column) |
| Option or Ctrl + Left/Right | a word left/right |
| Home, End | start/end of the line |
| Ctrl or Cmd + Home/End | start/end of the text |
| Shift + any movement | select (shown inverted; underlined on an OS without RasterOp) |
| Cmd-A | select everything |
| Backspace, Delete | delete before/at the cursor, or the selection |
| Option or Ctrl + Backspace/Delete | delete a word left/right |
| Cmd-X, Cmd-C, Cmd-V | cut, copy, paste through the OS clipboard (shared with AlphaWord) |
| Cmd-Z | undo the last edit (one level; a run of typing or deleting counts as one) |
| Find (F11) | type the search text on the status row; Enter finds the next place (wraps), again for the next; Esc or Find ends |
| Cmd-I | word and character count on the status row |
| Cmd-F | next font: the installed font applets in the OS's order, then the System font, then the first again (the name shows on the status row) |
| Cmd-S | status row always shown / hidden while typing (the default) |
| File 1 - File 8 | save the file and open another |
| Cmd-L | next typing layout: US, Swedish, Sv Dvorak, Svorak (shown on the status row) |
| Cmd-K | next layout of the computer for Send over USB, same four |
| Send | with the USB cable in: type the open file into the computer |
| Esc | save and leave (to the applet menu) |
| Applets | the applet menu (handled by the OS) |

The layouts follow the key positions. Swedish puts å, ö and ä where a
Swedish keyboard has them: `[` (right of P) = å, `;` (right of L) = ö,
`'` = ä (shifted: Å, Ö, Ä); Option works as AltGr (`@ £ $ { [ ] } \ | ~`).
The default is Swedish. "Sv Dvorak" (Swedish Dvorak, å ä ö on Q W E) and
"Svorak" are the two Swedish Dvorak layouts of X11; see
[swedish.md](swedish.md#4-swedish-dvorak-in-matneo-edit).

These layouts only apply inside our own applets. The firmware's global
layout setting (used by AlphaWord) has exactly four hard-coded states
(QWERTY, Dvorak, right hand, left hand; selector byte `0x5D36`, remap table
at `0x0044C3FB` in OS 3.14), so a new global layout would need a patched OS
(reported by [neo-re](https://github.com/ioma8/neo-re),
`docs/2026-04-24-keyboard-layout-findings.md`).


## Fonts

The editor draws its text itself with the font of a font applet (the stock Small, Medium,
Large, Very Large and Extra Large, or any other, such as the extra-fonts Micro and Nano or
fonts made with [neo-font-editor](swedish.md#3-the-users-own-font-swedish-dvorak-on-a-uk-neo)).
`applets/editor/font_view.c`:

- **Finding the fonts:** `neo_applet_header` for the indices 1..31, keeping the applets
  whose flags have `0x30` (font applets: `0xFF000031`); see
  [applet-api.md](applet-api.md#other-applets-and-fonts). Cmd-F steps through them in
  that order, then to the System font.
- **Getting a font:** `AppletFindById(id)`, then `AppletSendMessage(index, 2, &cell,
  &status)`: the font applet writes the address of its header (height, maximum width,
  width table, offset table, bitmap; [file-formats.md](file-formats.md#font-applets)) to
  the cell. A font without a width table is drawn at its maximum width. Heights 4 to 32
  are accepted.
- **Drawing:** each screen line is composed in a RAM band buffer of 264 columns × up to 4
  bands (a byte per column and band of 8 rows, bit 0 on top, the LCD's own layout and the
  glyphs', so a glyph is ORed in column by column without shifting). The cursor (a
  1-pixel bar left of the character) and the selection are inverted in the buffer, and the
  line goes to the LCD with one `DrawBitmap` (service 18). No RasterOp, so the selection is
  inverted on the 2006 OS too ([real-neo.md](real-neo.md)).
- **Layout:** text from x = 2, wrapped at 260 pixels by the font's widths
  (`editorSetWidths`: the core counts pixels instead of characters; a width of 0 counts as
  1). The rows are 64 / height (Small 11 px: 5 rows, Nano 8 px: 8, Extra Large 32 px: 2);
  the status row takes the bottom one. Up and Down keep the pixel position.
- **The System font:** the old path, through the OS's text calls (41 × 4 cells of 6 × 16,
  OS cursor, selection inverted with RasterOp or underlined without it). It is also the
  fallback when the chosen font applet is missing ("Font missing: system font").
- The choice (the applet ID, default `$AF00` Small, which is always installed) is kept in
  the applet's RAM like the layout, and the font is looked up again at every
  `MSG_SETFOCUS`.

Speed in the emulator (`test/applets/editor_bench.c`, 10 redraws of a full screen): Small
(5 rows, composed and drawn with DrawBitmap) 241 ms, the System font (4 rows of 41
characters with PutStringRaw) 149 ms; about 24 and 15 ms per screen.

## The status row

The status row shows when the editor opens (`MSG_SETFOCUS`, also after a restart), after a
file switch, for a message (Cmd-I, Cmd-K, Cmd-F, Send, errors) and while Find is active.
The next typing key (a character, Enter, Tab, Backspace, Delete) hides it and gives the row
to the text; movement keys leave it as it is. Cmd-S pins it on (and off again).

## Files

The texts are files in the OS's RAM file system, in the editor's own folder:
"File 1" to "File 8", tagged with the File 1-8 key codes (`$2D $2C $04 $0F
$0E $0A $01 $27`) exactly like AlphaWord's, so file transfer tools find them
the same way (neotools and NEO Manager read files per applet; see
[usb-transfer.md](usb-transfer.md)). The text is stored as typed (Latin-1,
`\r` for a new line), without formatting codes.

- On first opening the editor creates the eight files (`FileCreate(0,
  "File n", 512, 512)` and `FileAccessTag`, as AlphaWord does at its start).
- The open file is edited in a RAM copy (at most 16 KiB; a longer file, from NEO Manager or
  neotools, is shown up to 16 KiB and is read only: "File over 16 KB", never written back,
  so it is not cut). It is written back
  when leaving the editor (Esc, the Applets key: `MSG_KILLFOCUS`), when
  switching files and after 64 keys with unsaved changes: `FileOpen(id,
  rewind)`, `FileWriteBuffer(overwrite)`, `FileSetCurrentLength(length)`,
  `FileSetCurrentLength(-3)` (the saved length, as AlphaWord), `FileClose`.
- Every `MSG_SETFOCUS` reads the file again, so changes made by a file
  transfer show up. The cursor position of each file is kept in RAM.
- If writing fails (no file space), the status row says "Could not save!
  Edits kept": a File key then stays in the file, and `MSG_SETFOCUS` keeps
  the text in RAM and tries to save it again instead of reading the file.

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
chooses it, the status row shows "USB PC:Swedish"; US, Swedish, Sv Dvorak and
Svorak):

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
to 32 key events in the output buffer (whole characters only, written as
bytes; `layoutTypeKeys`; with too little room it answers 0 and waits), and again on every
`MSG_USB_SEND_POLL` ($30007) until the text is done. The OS types queued
events by key position and keeps each key down until its release event
(key | $80), and it ignores the modifier bits of an event: modifiers are
sent as presses of the modifier keys themselves (Left Shift $08, Ctrl $4D,
Option $26 = HID Left Alt). The OS copies reply-3 events into a small stack
queue, so the editor sends them in chunks.

## Editing features

All in `editor_core.c` (host-tested in `test/editor_core_test.cpp`), the
applet only maps keys and draws:

- **Selection**: an anchor and the cursor (`editorSelectStart` before a
  shifted movement, `editorSelectNone` before another one). Typing replaces
  it, Backspace/Delete remove it. With a font applet it is inverted in the line
  buffer ([Fonts](#fonts)). With the System font the applet inverts the selected
  cells with `RasterOp` (service 19, `NEO_ROP_INVERT`; text cells are 6 × 16
  pixels, column 1 at x = 12) after drawing the rows; on an OS without RasterOp
  (Neo OS 3.01; `neo_syscall_available`, checked at the first focus) it
  underlines them with `DrawBitmap` instead ([real-neo.md](real-neo.md)). The
  cursor is hidden while there is a selection.
- **Words**: letters, digits and the Latin-1 letters; Option or Ctrl moves
  and deletes by words.
- **Clipboard**: the OS clipboard (`ClipboardSet` 131, `ClipboardGet` 132,
  `ClipboardGetLength` 135), so text moves between AlphaWord and the editor
  both ways (test `applet_editor_clipboard`). Paste uses plain mode, because
  AlphaWord's raw clipboard holds formatting codes (a raw "abc" is 15 bytes).
  It needs no buffer of its own: the text is read into the free space after
  the file and rotated into place (`editorInsertFromTail`).
- **Undo**: one level in a 1 KiB buffer (`editorSetUndoBuffer`). An edit that
  removes more than that cannot be undone (status "Nothing to undo").
- **Find**: case-insensitive for ASCII and Latin-1, from the cursor or after
  the selection, wrapping around; the match is selected.
- RAM: 16 KiB text, 1 KiB undo, about 40 bytes for Find and the counts.
- **Long paragraphs**: finding the start of a screen line means wrapping from
  the start of its paragraph. The core remembers up to 32 line starts (one
  every 512 bytes, forgotten from the edited place on) and starts from the
  nearest. Measured in the emulator with a 16 KiB paragraph
  (`test/applets/editor_bench.c`, `.tmp/build/editor_bench.os3kapp`): 10 Up keys
  2164 → 66 ms, 10 inserts 4279 → 79 ms, 10 cursor positions 1056 → 6 ms. With
  the width table (December 2026) the same steps take 92, 73 and 6 ms in
  characters, and 10 Up keys by the Small font's widths 250 ms (the first one
  lays out the whole paragraph again after `editorSetWidths`).
- A full 41-character line puts the cursor on its last cell, not past it (System font).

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

These are about the System font path; font applets are drawn as in [Fonts](#fonts).

- The OS text calls with the system font give 42 columns × 4 rows. Writing
  the 42nd column moves the OS's cursor to the next row (after row 4: row 1)
  and can overwrite a character there, so the editor draws 41 columns.
- Hiding the cursor restores the cell that was under it. The editor hides
  the cursor before it redraws and shows it at the new place at the end.
- The font has Latin-1 letters: å `$E5`, ä `$E4`, ö `$F6`, Å `$C5`, Ä `$C4`,
  Ö `$D6`; the ring of å is a single pixel at this size. The stock font applets
  have them too.
- Switching fonts clears the screen: the System font's cells leave a 12-pixel
  margin that the font path would not draw over, and the other way round.

## Tests

- `editor_core` (host): buffer, wrapping, cursor movement, layouts.
The screen tests below use the default Small font; after typing, the status row is hidden.

- `applet_editor`: boots, opens the editor, types "smörgåsbord" (with the
  `;` and `[` keys), Enter, "hej", Left, Cmd-L, `[` `]`; compares with
  `test/expected/editor-typing.png`.
- `applet_editor_font_applet`: the extra font Nano installed next to the editor, Cmd-F
  five times to it, Cmd-S, a sentence that wraps by pixel width; the status row stays
  (`editor-font-applet.png`).
- `applet_editor_system_font`: Cmd-F five times to the System font, without RasterOp
  (`--flash-patch`, as in Neo OS 3.01), "abcdef", Shift+Left × 3: the old text path with
  the selection underlined (`editor-system-font.png`).
- `applet_editor_select_no_rasterop`: the same selection with the Small font, inverted
  without RasterOp (`editor-select-no-rasterop.png`).
- `applet_editor_reopen`: types "abc", Esc, opens the editor again; compares
  with `test/expected/editor-reopen.png`.
- `applet_editor_files`: "ett" in File 1, File 2 key, "tva", Esc; the
  `--files` listing must show both texts in matneo Edit's folder. Saves the
  state (RAM and flash) with `--save-state`.
- `applet_editor_find`: Find "ett" twice; the second "ett" is selected
  (`test/expected/editor-find.png`).
- `applet_editor_clipboard`: "abc" copied in AlphaWord is pasted into the
  editor (`test/expected/editor-clipboard.png`).
- `applet_editor_send_swedish`: types "smörgås @ 1+1=2", plugs the USB cable
  in and presses Send; `tools/hid_decode.py` decodes the keyboard reports as a
  Swedish Windows computer and must get the same text.
- `applet_editor_dvorak`: Cmd-L to Sv Dvorak, "Öl och ägg på ön." typed by key
  position, Cmd-K to a Swedish Dvorak computer, Send; decoded as Swedish Dvorak it is the
  same text (`test/expected/editor-dvorak.png`).
- `applet_editor_send_us`: the same as `applet_editor_send_swedish` after Cmd-K three times (US computer): "smrgs @ 1+1=2"
  (a US layout has no å or ö).
- `applet_editor_reboot`: starts from that state (`--load-state`, a reset
  with the RAM kept), opens the editor and presses File 1: "ett" comes from
  the file system (`test/expected/editor-reboot.png`).

## On a real Neo

The `.os3kapp` installs like any SmartApplet: with NEO Manager, or with
[neotools](https://github.com/lykahb/neotools) over USB:

```sh
neotools applets install build/applets/editor.os3kapp   # marked experimental by neotools
neotools applets list
```

neotools has no command to remove a single applet (`applets remove-all`
removes all of them; reinstall the others afterwards from NEO Manager's
SmartApplets folder). It runs on the owner's Neo (OS 3.1 from 2006, see
[real-neo.md](real-neo.md)); the drawing with font applets is not yet tried there.
