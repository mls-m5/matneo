# matneo Edit

Our own text editor applet (roadmap A3/A4). Source in `applets/editor/`:
`editor_applet.c` (the applet), `editor_core.c` (text buffer, word wrap,
cursor and scrolling) and `keyboard_layout.c` (US and Swedish layouts). The
core and the layouts are portable C, tested on the host by
`test/editor_core_test.cpp`. Built with the [applet SDK](applet-sdk.md) as
`build/editor.os3kapp` (applet id `$FF71`, "matneo Edit" 0.1).

## Use

Open it from the SmartApplets menu (Applets key). The screen shows three
rows of text (41 columns) and a status row with the layout and the text
length.

| Key | Action |
|---|---|
| letters, digits, punctuation | insert, by the current layout |
| Enter | new line |
| Tab | a space |
| Left, Right, Up, Down | move the cursor (Up/Down keep the column) |
| Home, End | start/end of the line; with Cmd: of the text |
| Backspace, Delete | delete before/at the cursor |
| Cmd-L | switch the layout between Swedish and US |
| Esc | leave (to the applet menu) |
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

The text (at most 16 KiB) stays in the applet's RAM: it survives leaving and
opening the editor again, but not a reset or a battery change. Saving to the
OS file system (so the text shows up like an AlphaWord file) is the next step.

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
