# Applet compatibility

How the stock SmartApplets run in matneo (OS 3.14, System UK 3.2): the
owner's set (`alphasmart-neo-backup/applets-uk`, in the flash dump) and the
extra applets of NEO Manager UK (`neo-manager-files-uk/applets`, added with
`--applet`). Each applet was opened and its main function used a little.

```sh
python3 tools/compat_sweep.py --dump alphasmart-neo-backup --out build/compat
```

runs every scenario of this page (36, about 5 s with 8 jobs). It writes
`build/compat/NAME.png` (the screen at the end), `NAME.log` and `results.md`
(exit code, unmapped accesses, unknown DragonBall registers per scenario).
The screenshot names below are the scenario names. In the sweep of
2026-12-07 every scenario exited 0 with no unmapped access and no unknown
register.

## Results

| Applet | Version | Result | What was done, notes | Screenshots |
|---|---|---|---|---|
| AlphaWord Plus UK | 3.1 | works | Typing, files, clipboard, Find (other tests). Spell check (F10) finds "teh", the suggestion "the" replaces it; Cmd-F10 checks one word, Option-F10 the whole file. Print (F9) works with the virtual USB printer, see below | `aw_spell`, `aw_spell_fix`, `aw_word_check`, `aw_file_check`, `aw_print` |
| SpellCheck Large UK | 1.0 | works | Used by AlphaWord (F10). Cmd-Option-F10 asks for the master password to turn it off | `aw_spell` |
| Thesaurus Large UK | 1.0 | works | Ctrl-T in AlphaWord: "big" → categories size(adj), large(adj) → synonyms | `aw_thesaurus` |
| KAZ Typing Tutor | 3.0 | works | Add a student (name, password twice), log in, lessons menu, "The Basics of KAZ" text pages. Typing exercises not reached | `kaz_student`, `kaz_lesson` |
| Calculator | 3.0 | works | Help page on opening; Esc, 12*34 Enter = 408 | `calc_help`, `calc_12x34` |
| Beamer | 1.0 | works | Menu and Settings; Send and Receive between two Neos are the `ir_beam` test | `beamer`, `beamer_settings` |
| Control Panel UK | 1.0 | works | All ten options open: SpellCheck settings (password), AlphaWord settings, default font, Calculator on/off (password), Two-button On, contrast (Up four times: 4 → 8), keyboard command list, keyboard layout picture, battery status (100 %), keyboard settings. The master password is not "ernie" | `cp_menu`, `cp_option0` … `cp_option9`, `cp_contrast` |
| Neo Font Small, Medium, Large, Very Large, Extra Large | 1.0 | works | Chosen in Control Panel, AlphaWord then uses them | `cp_font_small`, `cp_font_xl` |
| Accelerated Reader UK | 1.3 | waits for the radio | Clears the screen and calls `WirelessBeginAssociation` (syscall 241); then only timers, the screen stays empty | `x_accelerated_reader` |
| Responder | 1.2 | waits for the radio | Calls `WirelessBeginAssociation` at once and never draws: the applet menu stays on the screen | `x_responder` |
| Keywords Wireless UK | 4.1 | partly | Pupil menu and Teacher options (master password) work; "Add a pupil" calls `WirelessBeginAssociation` and waits | `x_keywords`, `x_keywords_add_pupil`, `x_keywords_teacher` |
| MathsFacts in a Flash (Offline) | 1.0 | works | Operation menu, Practice, a question ("0+8=" with answers on the arrow keys) | `x_mathsfacts` |
| Text2Speech Updater UK | 1.5 | data only | Hidden (flag `$01`), gets INIT only; holds word lists, nothing to open | `x_hidden_text2speechupdate_uk` |
| Wireless File Transfer | 1.1 | not reachable | Hidden; gets INIT only. Its texts ("Wireless file transfer not available on …", "Searching") show it is started by the wireless system | `x_hidden_wirelessfiletransfer` |
| Wireless Updater | 2.0 | not reachable | Hidden; gets INIT only | `x_hidden_wirelessupdate` |
| SpellCheck Small UK | 1.0 | **fails (the applet)** | Same id (`$A005`) as SpellCheck Large, so it replaces it (USB remove, then install). It then rejects every word ("the", "cat", ...) and suggests non-words ("nhe", "Ihe"). The trace comparison below shows the file carries SpellCheck Large's index; SpellCheck Small USA works | — (needs two runs, below) |

The tests `compat_calculator`, `compat_spell_check`, `compat_thesaurus` and
`compat_mathsfacts` keep four of these screens (`test/expected/compat-*.png`).

## Print (F9)

On boards of revision 14 or later (the version digits at `$400414`/`$400415`,
stored as 1 in RAM `$41A`; 2 is the older USB chip) the OS prints as a USB
host through the ISP1763A:

1. It reads the chip ID five times, then writes SW Reset (`B8h`) = RESET_ATX,
   RESET_ALL and RESET_HC and polls each reset bit until it reads 0 (at most
   100 times, then assertion 2134 in `Usb1763.c`). matneo kept the written
   bits, so Print stopped there; fixed: the two bits clear themselves (test
   "SW Reset" in `usb_test`).
2. It sets up the host controller (USBCMD `8Ch`, ATL/INT/ISO maps, `B6h`,
   power down control `D0h`), switches the port power on in PORTSC1 (`A0h`
   bit 12), waits and expects PORTSC1 = `$1803` (power, J state, connect
   change, connected). Otherwise assertion 2672 in `Usb1763.c`
   (`$4520C0`).

Now solved: the ISP1763A's internal hub sits on root port 1, so PORTSC1 always
shows a connected device on real hardware. matneo models the host controller,
the hub and a virtual printer, and F9 prints File 1 as a PCL job that is
saved as text (`matneo-check --printer`, desktop Ctrl+Shift+L). Without a
printer the OS returns quietly (test `usb_print_no_printer`); details in
[usb.md](usb.md).

## SpellCheck Small UK

To try it, SpellCheck Large has to go first (same applet id):

```sh
matneo-check --seconds 26 --press 2:Y --press 3:Enter --usb-enumerate 14 --usb-remove 0xA005 \
    --usb-unplug --save-state norm.state
matneo-check --seconds 40 --load-state norm.state --press 2:Y --press 3:Enter --usb-enumerate 5 \
    --usb-install .../spellcheck_small_uk.os3kapp --usb-unplug --press 26:Esc \
    --type "28:I like teh cat" --press 33:F10
```

What is known:

- The installed applet is byte for byte the file (in flash at `$566084`).
- Its code is SpellCheck Large's: of the first 32 KiB only the offsets of
  `lea (d8,PC,Xn)` into the dictionary differ (the dictionaries have other
  sizes).
- It fails the same way with RAM from a fresh start, so nothing left from
  SpellCheck Large causes it.
- No CPU exception is taken (bus, address, illegal, divide breakpoints), and
  no unmapped access is logged.
- AlphaWord sends the check-word message (`$1000001`); SpellCheck Large
  answers "found", Small "not found", and AlphaWord then asks for suggestions
  (`$1000002`).
- SpellCheck Large from NEO Manager's folder (a different build from the one
  in the dump) installed the same way works.

### Trace comparison (Large and Small, word "the")

`matneo-check --break 439C4C --break-skip 1 --trace 30000` stops when the
check-word message (`$1000001`) returns to the OS, with the whole call in the
trace (Large about 6000 instructions). The two traces, with addresses inside
the applet taken relative to its start, are compared instruction by
instruction:

- Both handlers sit at offset `$381C`. For 3647 instructions both run the same
  code with the same register values (apart from addresses into their own
  applet and applet RAM).
- The word is turned into a key (`3E 00 0A` for "the") without reading the
  dictionary. The per-length offset table at offset `$479E` (Large 23
  lengths, Small 13; the 2- and 3-letter regions have the same sizes in both:
  `$153` and `$5CA` bytes) and a bucket index near the end of the file (entry
  82, 10 records of 3 bytes) choose a range, which is binary searched.
- They first differ at `$BD6` (`cmp.b (a3),d0`): the record the search
  reaches is `3e 00 0a` in Large and `41 30 18` in Small. Small's 3-letter
  region is sorted, and `3e 00 0a` would come between `3d c3 ff` and
  `3e 43 ff`. It is not there, or anywhere in the file, so "the" is "not
  found".
- The bucket index block (2081 bytes, from 2186 bytes before the end of the
  file to the "Allow adding" texts) is byte for byte the same in Small and
  Large, although their word lists differ. Small's suggestions accept
  non-words ("nhe", "Ihe", "tne"), which fits a letter coding that does not
  match its word list better than random corruption.

Control: SpellCheck Small USA and Large USA 1.0 from NEO Manager US 3.9.3
(`Data1.cab` in `NEOManager3_9_3USPC.zip`, LZX; `cabextract -F 'spellcheck_*'`),
installed the same way, both accept "the cat sat on" and stop at "teh" with
the right suggestions. The US Small file has its own index block (only 6
bytes in common with US Large's).

Conclusion: not an emulator bug. matneo runs a Small dictionary correctly,
and the same instructions on the same data give the right answer for Large.
The UK Small file (NEO Manager UK 3.9, 2006-2012 copyright string) carries
SpellCheck Large UK's index block instead of its own, so it cannot find its
words on a real Neo either. Use SpellCheck Large UK (or the US Small).

## Wireless (NEO 2 radio)

The wireless applets call `WirelessBeginAssociation` (syscall 241, OS
`$43DA3A`). It only records the callback at RAM `$1215C` and sets the wireless
state byte `$11944` to 5 (when it is 0); the OS's wireless code runs the
rest. At boot (about 6.3 s) the OS probes for the radio (`$43E710`, called
from `$43DA1A`):

- `$43F768`: Port E bits 1 and 2 and Port M bit 3 as outputs (PESEL, PMSEL,
  PEDIR, PMDIR; MC68VZ328UM chapter 10), PE2 low.
- `$43F6BC`: Port B bit 7 as output, low; PE2 low, PM3 low; delays; two clock
  pulses on PE2; PM3 high. Port B bit 7 and PM3 look like the radio's reset
  and select.
- `$43F652`: sends the byte `$68`, MSB first: PE1 (data) is driven while PE2
  (clock) is high, then PE2 goes low.
- `$43F7BE`, twice: PE1 as input; for each bit PE2 high, read PE1, PE2 low.
  The two bytes are the radio's 16-bit ID.
- An ID of at least `$8500` and not `$FFFF` means a radio: bit 1 of `$12463`
  and the byte `$12C9A` are set. matneo reads `$FFFF` (the data line floats
  high), so the OS treats it as a Neo without a radio, as the owner's Neo is.

Emulating the radio would start with a device on these pins that answers
command `$68` with an ID ≥ `$8500`, then the commands the state machine sends
after `WirelessBeginAssociation`.
