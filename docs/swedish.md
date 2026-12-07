# Writing Swedish on the Neo

There are four ways to write å ä ö:
- the stock firmware's Option combinations;
- the Swedish fonts in the backup (a display trick for sending text to a Swedish PC);
- the user's own remapped Swedish Dvorak font, made with their `neo-font-editor`;
- our applet matneo Edit.

 The facts below were checked in matneo with the user's UK firmware (OS 3.14,
`applets-uk`); the ctest `swedish_font` types both of the first two and compares the screen
with `test/expected/swedish-font.png`.

## 1. Stock firmware: Option combinations

AlphaWord (and every OS text field) stores real Latin-1 letters (å `$E5`, ä `$E4`, ö `$F6`).
Hold Option, press the first key, release both, then press the letter (user manual
`neousermanualuk.pdf`, "International and Special Characters", page 191):

| Letter | Keys | | Letter | Keys |
|---|---|---|---|---|
| å | Option-A | | Å | Option-Shift-A |
| ä | Option-U, A | | Ä | Option-U, Shift-A |
| ö | Option-U, O | | Ö | Option-U, Shift-O |
| é | Option-E, E | | ü | Option-U, U |
| æ / Æ | Option-' / Option-Shift-' | | ø / Ø | Option-O / Option-Shift-O |

- The fonts draw these letters (in the small fonts the ring of å is a single dot).
- The spell checker is English.
- **Getting the text out:**
  - NEO Manager, or matneo's export (Ctrl+Shift+E, `--usb-export`), reads the file in
    direct mode, so å ä ö arrive as they are.
  - The **Send** key types the text as a USB keyboard. In matneo (a host that sends no
    keyboard LED reports), Send types å as Option+A (`LAlt` + `a`) and ö as Option+U, O.
    Those are Mac key sequences: a Mac with a US or UK layout makes å and ö of them, but a
    Windows or Linux PC does not.
  - **Open**: whether the Neo uses other sequences when it is plugged into Windows (the
    manual only suggests going through Notepad when characters go wrong).

## 2. The Swedish fonts in the backup (a remapping trick)

`alphasmart-neo-backup/extra-fonts/Swedish&Danish fonts/` holds:

| File | Applet | Menu name | What it is |
|---|---|---|---|
| `SVtech6.os3kapp` | `$7170` 1.3 | Custom Font 1 | Tech (6 lines) from `extra-fonts`, with Swedish glyphs |
| `SVbigbold.os3kapp` | `$7173` 1.1 | Custom Font 4 | a 16-pixel bold font with the same glyph mapping, except that `-` stays `-` |
| `DKNeoFontLarge.os3kapp` | `$7170` 1.0 | Custom Font 1 | the stock Large font with Danish glyphs (æ ø å) |
| `SVNeoFontLarge.os3kapp` | — | — | **not an applet**: a macOS alias (bookmark) to a file `NeoFontLargeSV1.OS3KApp` that is not in the backup |

- `DKNeoFontLarge` and `SVtech6` have the same applet ID, so only one of them can be installed.
- The fonts were made with the font editor named in `extra-fonts/readme.pdf`.

They do **not** add letters. They redraw ASCII punctuation, so that each key shows the
character that a Swedish PC keyboard prints in that position:

| Key (US label) | Stored | SVtech6 shows | | Key | Stored | Shows |
|---|---|---|---|---|---|---|
| `[` | `[` | å | | Shift-`[` | `{` | Å |
| `;` | `;` | ö | | Shift-`;` | `:` | Ö |
| `'` | `'` | ä | | US Shift-`'` | `"` | Ä |
| `-` | `-` | + | | Shift-`-` | `_` | ? |
| `/` | `/` | - | | Shift-`/` | `?` | _ |
| US Shift-2 | `@` | " | | Shift-6 | `^` | & |
| Shift-7 | `&` | / | | Shift-8 | `*` | ( |
| Shift-9 | `(` | ) | | Shift-0 | `)` | = |
| Shift-`,` | `<` | ; | | Shift-`.` | `>` | : |

(`=`, `]`, `\` and `` ` `` keep their glyphs. The stock Latin-1 letters keep theirs too; SVtech6
also redraws `å` and `Â`. In DKNeoFontLarge, `;` `:` `'` `"` show æ Æ ø Ø instead.)

The point is the **Send** key. Send maps every character back to the key that types it on a
US keyboard (checked in matneo: `[` → usage `$2F`, `;` → `$33`, `'` → `$34`, `"` →
Shift+`$34`, `@` → Shift+`$1F`). A PC set to the **Swedish layout** reads those keys as å, ö,
ä, Ä and ", so the PC gets exactly what the font showed. Without Option combinations, this
works on Windows and Linux too.

Things to know:

- **On a UK Neo** Shift-`'` types `@` (shown as `"`) and Shift-2 types `"` (shown as Ä). So Ä is
  **Shift-2**, but the screen still matches what a Swedish PC receives.
- The file really contains `[;'`: NEO Manager, the matneo export and the spell checker see
  `sm;rg[sbord`. Use this trick only for text that leaves the Neo through Send to a PC with
  the Swedish layout, and do not mix it with the Option letters in the same text.
- **Selecting the font:** in AlphaWord, press **Ctrl-Option-Cmd-F**, choose with the arrow keys
  and press Enter (readme.pdf). The menu lists System, the five stock sizes, then the
  installed fonts in flash order.
- Installing them on the real Neo is done with NEO Manager or neotools, like any applet.

## 3. The user's own font: Swedish Dvorak on a UK Neo

The user types **Swedish Dvorak (Svorak)** on a UK Neo with the stock firmware. Their tool
[neo-font-editor](https://github.com/mls-m5/neo-font-editor) (with
[neofontlib](https://github.com/mls-m5/neofontlib); a reference checkout sits in
`neo-font-editor/`, ignored by git) dumps a font applet to a text file, remaps glyphs and
encodes it again. Its `remap-scheme-uk-sv-dvorak.md` is the user's layout.

**The idea:**
- Switch the OS to its own **Dvorak** layout (Option-Cmd-L, then 2).
- Then redraw the characters that Svorak puts elsewhere. Svorak has å ä ö where US Dvorak
  has `'` `,` `.`, so those codes get the Swedish glyphs.
- The punctuation that loses its key moves on to codes that are otherwise unused on a UK
  keyboard (`\ | ~ £ ¢ ^ [ {`).
- Each line `X -> Y` means "the code that Y is typed as shows X":

| Physical key (QWERTY label) | Dvorak types | Shows |
|---|---|---|
| Q / Shift-Q | `'` / `@` | å / Å |
| W / Shift-W | `,` / `<` | ä / Ä |
| E / Shift-E | `.` / `>` | ö / Ö |
| Z | `;` | `.` |
| (others) | `\` `\|` `#` `~` `£` `¢` `(` `*` `^` `[` `{` `/` `?` | `<` `>` `'` `*` `#` `@` `)` `(` `&` `+` `?` `,` `;` |

The file stores what Dvorak typed (`'` for å), as with the SV fonts. Shown on the Neo and
in a Dvorak-to-Svorak text conversion it reads right; NEO Manager's export gives the
Dvorak characters.

**Steps** (checked in matneo; the font is not committed because it is derived from
AlphaSmart's Small font):

```sh
cd neo-font-editor && mkdir build && cd build && cmake .. && make
./font_editor --dump .../applets-uk/NeoFontSmall.os3kapp --file small.txt
# in small.txt: a new appletname, fontname and an unused id (e.g. 29072 = $7190)
./font_editor --encode --file small.txt --out svdvorak.os3kapp --remap remap-scheme-uk-sv-dvorak.md
build/matneo-check --applet svdvorak.os3kapp ...        # or neotools applets install
```

- **A bug in the tool:** `loadDump(NeoFont &, path)` in `src/dump.cpp` opens the file but
  never calls the stream overload that parses it, so `--encode` writes an empty default
  font ("Unnamed", ID 29040). A one-line fix (`loadDump(font, file);` after the open
  check) makes it work; the user's repository is not changed here.
- The README writes `--remap remap-scheme-uk-sv-dvorak.txt`; the file in the repository is
  `.md`, and the parser reads it as it is.
- **In matneo** (OS 3.14, the font installed with `--applet`):
  - select it: Ctrl-Option-Cmd-F and 6 × Down. This must come before switching to
    Dvorak: the command letters follow the layout, so F is a different key in Dvorak;
  - switch the layout: Option-Cmd-L, 2, Esc;
  - type physical Q W E, Shift+Q W E and Z.

  The screen shows **`åäöÅÄÖ.`** (`tools/neo_font.py --diff` lists the 21 changed codes
  against the stock Small font).

## 4. matneo Edit

Our applet has its own Swedish layout (Cmd-L cycles US, Swedish and the two Swedish Dvorak layouts of section 4), with å ä ö on
the keys right of P and L, as on a Swedish keyboard. It stores real Latin-1 letters, so
NEO Manager and the export give å ä ö. See [editor.md](editor.md). It does not change
AlphaWord: the firmware's global layout setting has four hard-coded states.

## 4. Swedish Dvorak in matneo Edit

For typing Swedish Dvorak on a Neo with UK keys. matneo Edit has two Swedish Dvorak
layouts, both from the X keyboard definitions (`/usr/share/X11/xkb/symbols/se`), by key
position; the rest of the keyboard (number row, `´ ¨` dead keys, AltGr on the digits) is
the Swedish layout's, as X11 includes `se(basic)` in both:

| Layout | X11 | Q W E | right of P | Z | ISO key (UK `\`) | key left of Enter (UK `#`) |
|---|---|---|---|---|---|---|
| Sv Dvorak | `se(dvorak)` "Swedish (Dvorak)" | å ä ö | `,` `;` | `.` `:` | `<` `>` | `'` `*` |
| Svorak | `se(svdvorak)` "Swedish (Svdvorak)" | å `,` `.` | `'` `*` | ä | ö | `<` `>` |

- The owner's font remap scheme for the stock OS's Dvorak mode
  (`neo-font-editor/remap-scheme-uk-sv-dvorak.md`: å ä ö where US Dvorak has `' , .`,
  `<` on the ISO key, `.` on Z, `'` `*` on the `#` key, `+ ?` right of 0) is
  **Sv Dvorak**; the host test "Swedish Dvorak matches the owner's UK remap scheme" checks
  it key by key.
- Cmd-L cycles the typing layout, Cmd-K the computer's layout for Send (US, Swedish,
  Sv Dvorak, Svorak); the status row shows both. Send to a Swedish Dvorak computer types
  each character by its Dvorak key position (test `applet_editor_dvorak`, decoded by
  `tools/hid_decode.py --layout swedish-dvorak`).
- AltGr (Option) symbols outside Latin-1 (arrows, œ, đ, ŋ, ¥ …) are left out; Svorak's
  AltGr `{ [ ] } ( )` on å , . p o e are there.
- AlphaWord itself still uses the firmware's layouts: for Dvorak there, the stock OS's
  Dvorak plus a remapped font is the way (section 2).

## In the emulator

- `matneo --extra-fonts` and `matneo-check --extra-fonts` add every usable font applet from
  `DUMP/extra-fonts/` and its Swedish folder. SV comes before DK, so SVtech6 wins ID `$7170`;
  the alias and DK are skipped with a message. With a saved state, the desktop installs them
  over the emulated USB cable (see [frontends.md](frontends.md)).
- The desktop passes physical key positions. On a Swedish PC keyboard, the keys å ö ä are
  the Neo's `[ ; '`, so with SVtech6 selected the screen shows what you typed. The PC's Alt
  keys (AltGr too) are the Neo's Option key.
- `tools/neo_font.py` shows a font applet's glyphs, or with `--diff FONT BASE` the codes
  that two fonts draw differently. The glyph format is in
  [file-formats.md](file-formats.md#font-applets).
