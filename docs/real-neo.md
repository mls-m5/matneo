# Our applets on the real Neo

Everything in matneo runs the 2012 OS from NEO Manager 3.9 (`os3kneorom.os3kos` in the
backup). The user's device most likely runs an older OS. This page collects what that
means for matneo Edit, IR Terminal and the SDK, and how to try them safely.

## Tried on the owner's Neo (2026-12-07)

- `matneo-usb` (Linux, usbfs): `info`, `get-all` and `install` work; after the udev rule
  (`tools/install_udev_rule.sh`) no root is needed. The first command after installing the
  rule needed the Neo plugged in again.
- matneo Edit and Bounce, installed with `matneo-usb install`, run on the device; the owner
  finds matneo Edit nicer to use than AlphaWord.
- The WebUSB page (`usb.html`, [web-usb.md](web-usb.md)): Chromium (Brave 158) refuses the
  switch from keyboard to direct mode ("The transfer was not allowed"); with the Neo switched
  by `matneo-usb direct` first, the page works.
- After the batteries ran flat, the Neo asked the lithium-battery question on the next start
  (answer Y).
- `matneo-usb info` answers "System 3 Neo 3.1 (Jul 25 2006, 14:49:35)" (**verified**), the
  same 2006 build as the romdump below. Installed: System UK 3.2, AlphaWordPlus UK 3.1, KAZ
  Typing Tutor, Calculator, ControlPanel UK, SpellCheck and Thesaurus Large UK, Beamer, the
  five stock fonts, the owner's fonts (7107, 7108, 7170, 98B2, 98B3), Bounce (FF73) and
  matneo Edit (FF71). So matneo Edit uses its fallback selection (underline) on this device
  with the System font; since it draws with font applets (December 2026,
  [editor.md](editor.md#fonts)) the selection is inverted in its own line buffer instead.
- Not yet checked: IR Terminal, and matneo Edit's font drawing (services 143-145 and
  DrawBitmap) on the device.

Labels: **verified** = checked in the files or in matneo; **reported** = from another
project's notes; **guess** = reasoning without a test.

## 1. Which OS the device runs

**What the backup shows:**
- `applets-uk/romdump.os3kos` (neotools `applets fetch 0` on the device) is a 0x42000-byte
  window starting at the System applet header. Its OS entry block says
  "System 3 Neo / Jul 25 2006, 14:49:35", and its pointers go to `0x005C0000..0x005E7xxx`
  (**verified**, [hardware.md](hardware.md#the-users-romdump)).
- So the device runs a **2006 build**, with its code in the top half of the 2 MiB flash. The
  2012 OS runs from `0x00410000` (**verified**).
- "System UK 3.2" in `appletlist.json` is the System applet's *header* version (minor byte
  `$02`). The 2012 package's header has the minor byte `$14`, listed as "System UK 3.20" by
  `matneo-usb --emulated info` (**verified**). The build date is what tells the two OS builds
  apart ([hardware.md](hardware.md#os-version-numbers)).
- betawise inventoried two Neo images (**reported**,
  `betawise/research/syscalls/rom-availability.md`):
  - "Neo 3.01", with its code at `0x005Cxxxx`, like the user's dump;
  - "Neo 3.21", with its code at `0x0042xxxx`.
- Our 2012 image is neither of them byte for byte:
  - its SHA-256 differs from betawise's 3.21;
  - over USB it answers "System 3 Neo 3.17 (May 23 2012)", while these docs call it
    OS 3.14 (the version fields behind both numbers:
    [hardware.md](hardware.md#os-version-numbers));
  - its syscall table at `$44F092` has every entry a constant 0x74..0xA8 bytes below the
    3.21 addresses, so it is a neighbouring build with the same layout (**verified**).
- The device's applets are AlphaWord Plus UK 3.1, KAZ 3.0, Calculator 3.0, Control Panel
  UK 1.0, Beamer 1.0, Spell Check and Thesaurus Large UK 1.0 and the five stock fonts.
  There is no NEO 2 wireless applet. Together with the 2006 OS, this points to an
  **original Neo**, not a NEO 2 (**guess**). The manual in the backup is the NEO 2 manual
  because NEO Manager 3.9 ships it.

**How to check on the device:**
- `matneo-usb info` or `neotools info`: the first line is the OS name, version and build
  date. The emulated 2012 OS gives "System 3 Neo 3.17 (May 23 2012, 13:21:34)". Expect
  "Jul 25 2006" on the device (**guess**).
- Control Panel, "About NEO 2" / "About NEO": the system version (user manual p. 143,
  **reported**).
- **Ctrl-Shift-Option-Cmd-B** (the manual's text extraction drops the ⌘): "Software Build
  Information: System 3 Neo / May 23 2012, 13:21:34" in matneo (**verified**). On the
  device it shows the build date directly. Ctrl-Shift-Option-Cmd-I shows the hardware
  details (from the manual).

## 2. Do the services we use exist on the older OS?

Our SDK calls the OS through Line-A traps: `0xA000 + 4 × slot` (`sdk/syscalls.S`). The slot
numbers are the same in all three betawise images. A filled entry means the service exists;
it does not prove it behaves the same way. The table below compares betawise's "Neo 3.01"
image (the closest we know to the user's 2006 build) with the 2012 OS we test on.

| Slot | Service | Used by | Neo 3.01 | 2012 OS | Verdict |
|---|---|---|---|---|---|
| 0, 1, 3, 5, 6 | ClearScreen, SetCursor, PutStringCentered, PutStringRaw, SetCursorMode | all | present | present | same (**reported** for 3.01) |
| 2, 4, 8–12 | GetCursorPos, PutChar, ClearRowCols, ClearRows, Save/RestoreScreen, PutString | SDK only | present | present | same |
| 18 | DrawBitmap | matneo Edit (all text with a font applet), bounce, sdk_check | present | present | probably same; Bounce draws with it on the owner's Neo (**verified**) |
| **19** | **RasterOp** | **matneo Edit (selection with the System font)**, bounce, sdk_check | **empty** | present | **different: missing in 3.01** |
| 34, 37–39, 41, 44, 45 | WaitForKey, GetKey, DrainKeyBuffer, IsKeyReady, ScanKeyboard, IsKeyDownNow, IsMatrixKeyDown | IR Terminal, bounce | present | present | same |
| 51, 52 | Get/SetKeyReleaseEvents | matneo Edit, IR Terminal | present | present | same; behaviour unknown |
| 53, 55–57 | SleepCentiseconds, GetUptime… | IR Terminal, bounce | present | present | same |
| 72, 74, 75 | battery services | sdk_check | present | present | same |
| 93–97 | idle sleep / auto power-off | sdk_check | present | present | same |
| 100–127 | the file services (FileOpen, FileCreate, FileReadBuffer, FileWriteBuffer, FileAccessTag, FileFindByTag…) | matneo Edit | present | present | probably same; semantics unknown |
| 131, 132, 135 | ClipboardSet/Get/GetLength | matneo Edit | present | present | probably same |
| 143, 144, 145 | AppletFindById, AppletGetName, AppletSendMessage | matneo Edit (fonts) | present | present | probably same; betawise reads the applet header through AppletGetName's A0 on 3.01 too (**reported**) |

Facts behind the table:
- Every slot in `sdk/syscalls.S` (58 services) is filled in the 2012 OS (**verified**: table
  dumped from the emulated flash) and in betawise's 3.21 (**reported**).
- In 3.01 every slot is filled **except RasterOp (19)** (**reported**). The entry is zero,
  so a call would jump to address 0 and crash or reset the Neo (**guess**). betawise found
  the same empty slot in the AS3000 3.01 image.

Other things our applets rely on:

| What | Where | Older OS |
|---|---|---|
| Entry with `MSG_INIT` (0x18), A5 = applet RAM, `MSG_SETFOCUS`/`KILLFOCUS`/`KEY` | crt0, all applets | same in AS3000 3.01 and Neo 3.21 (**reported**, betawise applet research) |
| Reply 7 = leave the applet | matneo Edit, IR Terminal (Esc) | 2012: `$417B50` (**verified**); older: **unknown** |
| USB keyboard-mode messages `0x30001..0x3001E` (Send from matneo Edit) | matneo Edit | researched on Neo 3.21 only (**reported**); older: **unknown** |
| UART 2 registers (IrDA) | IR Terminal | hardware, not OS: the same (**guess**, same DragonBall) |
| Applet install over USB (`06`/`02`/`0B`/`07`) | matneo-usb, neotools | the transaction exists in AS3000 3.01, Neo 3.01 and 3.21 (**reported**, betawise applet-installation) |
| Remove by ID (`05`, trailing = ID) | matneo-usb, neotools | works by ID on the 2012 OS (**verified**); neo-re reports error `8A` for IDs on their device (**reported**), so an older OS may want something else |

**Conclusion:**
- **IR Terminal** and **hello** use no service that is missing in 3.01. They have the best
  chance on the 2006 OS.
- **matneo Edit** used RasterOp to invert a selection. With RasterOp's slot emptied in
  matneo, selecting text showed "Illegal Instruction Error! Next Instruction At: 0x400"
  (**verified**).
  - Since then it checks at start whether the OS has RasterOp
    (`neo_syscall_available`, [applet-api.md](applet-api.md#is-a-service-there)).
  - Without it, it underlines the selection with DrawBitmap (test
    `applet_editor_select_no_rasterop`).
  - Bounce does the same (`applet_bounce_no_rasterop`).
  - The check is **verified** against OS 3.14's dispatcher. On the 2006 OS it answers "not
    available" if that OS's dispatcher looks different, which is the safe side.
- The Send key's USB messages are unknown on the older OS.

## 3. Update to the 2012 OS, or keep the 2006 one?

**Updating with NEO Manager 3.9** (in the backup as `NEOManager3_9_3USPC.zip` and the UK zip;
Windows):
- Gains:
  - The device then runs the same OS as matneo, so everything tested here applies.
  - It is also the OS betawise calls 3.21-like, with RasterOp.
- Risks:
  - The update rewrites the OS area of the flash. Some update paths also reinstall the
    applets and clear the files (**guess**). **Back up first**: `neotools files read-all`
    and `matneo-usb get-all`.
  - NEO Manager 3.9 is from 2012. It was written for NEO and NEO 2 (**reported**, the
    manual), so it should know the original Neo.
  - If the update is interrupted, the Small ROM updater still works and NEO Manager can
    start again from there. Hold right Shift + `,` + `.` + `/` while switching on, then
    enter the password "ernie" (**verified** in matneo with Small ROM 1.05; the device's
    Small ROM version is unknown).
  - The 2012 OS chooses between two USB controller back ends by hardware revision
    (**reported**, betawise `research/usb/ownership.md`). So it supports older boards.

**Keeping the 2006 OS:**
- Nothing on the device changes.
- matneo Edit's selection drawing would need a fallback without RasterOp (see section 5).

**Applet header fields** (`sdk/include/neo/applet.h`):
- `flags = 0xFF000000`: high byte FF = present, nothing else set.
- `min_asm_version` (`0x7C`) = 0.
- These are the values betawise uses for applets that run on Neo 3.01 and AS3000 3.01, and
  the stock applets also have 0 at `0x7C` (**reported**). Nothing needs to change for an
  older OS to list our applets.
- The OS registers an applet that is installed over USB at finalize (`07`). On the 2012 OS
  it appears in the Applets menu at once (**verified**). On older OS versions this is
  **unknown**: if it does not appear, switch the Neo off and on.

## 4. First try with matneo Edit on the device

1. **Back up** with a tool known to work: `neotools files read-all --path backup-neotools/`.
   Then also try `build/matneo-usb get-all backup-matneo/` and compare the two.
2. **Look:** run `build/matneo-usb info` (or `neotools info`). Note the OS line and the
   applet list.
3. **Start small:** install `build/applets/hello.os3kapp` first. It uses no RasterOp and owns no
   files:
   - `build/matneo-usb install build/applets/hello.os3kapp` shows the plan;
   - add `--yes` to do it;
   - or use `neotools applets install build/applets/hello.os3kapp`.

   Open it from the Applets menu; it should show its text and count keys. Leave with the
   Applets key.
4. **matneo Edit:**
   - Install `build/applets/editor.os3kapp` the same way and open it.
   - Type, switch files with the file keys, leave with Esc, open it again.
   - Check with `matneo-usb files --applet FF71` that its files were created.
   - Select some text (Shift+arrows). With a font applet (the default) it is inverted; with
     the System font (Cmd-F until "Font: System") the 2006 OS underlines it.
   - Cmd-F steps through the installed fonts; the owner's 7107 Micro, 7108 Nano and their own
     98B2/98B3 should be among them. If the editor shows the System font at once ("Font
     missing"), AppletFindById or message 2 behaves differently on that OS.
5. **IR Terminal** (`build/applets/irterm.os3kapp`, ID FF72) is the next safe one. It needs no
   RasterOp.
6. **Remove again:**
   - `build/matneo-usb remove FF71 --yes` (or `neotools applets remove 0xFF71`).
   - On the 2012 OS this works by ID. If the device answers with an error (`8A`), the
     older OS wants something else; then use NEO Manager's applet list to remove it.
   - Removing does not free the flash space until the applet area is cleared and
     reinstalled (`neotools applets remove-all` and reinstalling, or NEO Manager).
7. **If something goes wrong:**
   - A crash usually ends in a reset; the files in RAM are kept unless the Neo asks the
     lithium-battery question.
   - Factory reset: right Shift + Backspace at power-on, Y, password "tommy". This erases
     the files.
   - The Small ROM updater: see section 3, and the checklist in
     [usb-transfer.md](usb-transfer.md#first-time-on-real-hardware).

## 5. Follow-up work

- Done: matneo Edit and Bounce check for RasterOp and fall back to DrawBitmap
  (`neo_syscall_available`).
- With the device's real OS build known (its `info` line), we can ask whether betawise or
  neo-re has that image, and test our applets in matneo with it.
