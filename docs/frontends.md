# Frontends

All emulation goes through `EmulatorSession` (`src/emulator_session.*`):
- machine, flash, LCD, keys and IR output
- loading and saving the RAM + flash state

It has no SDL, threads, clock or file dialogs. A frontend passes time and keys in and reads
the LCD.

## Native: `matneo` (`src/desktop_main.cpp`)

An SDL2 program using the SDL_Renderer API (no OpenGL). Built when `MATNEO_BUILD_GUI` is on
(the default) and SDL2 is found.

```sh
build/matneo                      # firmware from MATNEO_DUMP_DIR, state in ~/.local/share/matneo
build/matneo --dump DIR --scale 4
build/matneo --fresh              # start from the firmware files again
```

| Option | Meaning |
|---|---|
| `--firmware DIR` | a flat directory with `smallos3kneorom.os3kos`, `os3kneorom.os3kos` and any `*.os3kapp` (used instead of `--dump`; the web page uses it too). Default when the `--dump` directory does not exist: `~/.local/share/matneo/firmware`, if it is there ([packaging.md](packaging.md#the-emulator-installed)) |
| `--dump DIR` | backup directory (default: the build's `MATNEO_DUMP_DIR`). Loaded with `FlashImage::fromBackup`: Small ROM, OS 3.14 and the applets. |
| `--state FILE` | state file (default `$XDG_DATA_HOME/matneo/neo.state`, else `~/.local/share/matneo/neo.state`) |
| `--no-state` | neither load nor save a state file |
| `--fresh` | ignore the state file at start (it is overwritten on exit) |
| `--scale N` | initial window size, N × (264 + 16) by N × (65 + 16) |
| `--frames N` | quit after N frames; each frame is then exactly 1/60 s of emulated time |
| `--ir-socket PATH` | connects the IR port to another matneo using the same path (Linux; [infrared.md](infrared.md)) |
| `--ir-log` | prints the bytes sent on the IR port to stderr |
| `--applet FILE` | a SmartApplet (`.os3kapp`) to install (repeatable); see "Applets" below |
| `--printer` | start with the virtual USB printer plugged in (Ctrl+Shift+L) |
| `--extra-fonts` | also installs the font applets in `DUMP/extra-fonts/`, Swedish ones included ([swedish.md](swedish.md)) |
| `--no-own-applets` | leaves out our own applets (matneo Edit, IR Terminal), which are installed by default |
| `--import-file N=FILE` | a UTF-8 text file for AlphaWord file N, sent with Ctrl+Shift+I (repeatable) |
| `--export-dir DIR` | where Ctrl+Shift+E creates its `matneo-export-*` folder |
| `--press T:KEY`, `--type T:TEXT`, `--host T:LETTER` | test script with `--frames`: Neo keys and host commands (Ctrl+Shift+LETTER) at T emulated seconds |

### Behaviour

- **State**:
  - At start the state file is loaded if it exists. Otherwise the flash is built from the
    firmware files and RAM is empty. The OS then asks the lithium-battery question once:
    answer Y, Enter.
  - The state is saved on exit, and every 10 s when the flash is dirty or RAM differs from
    the last save.
  - Typing is saved sooner: 1.5 s after the last key (at most every 2 s), when something
    changed. A save writes the whole file (RAM and the 4 MiB flash).
- **Ready for keys**:
  - After a warm start, the OS ignores keys for a few seconds. Warm starts are loading a
    state (`loadMachine` resets the CPU with RAM kept), Ctrl+Shift+R, and the restart that
    ends every USB job.
  - The frontend knows when the OS reads keys again: `Machine::watchPc` watches the OS 3.14
    call site that sends the focused applet its IDLE message (handler return `$417CA8`).
    The first IDLE after the restart means ready.
  - Measured in matneo: about 2.8–3 s after loading a state, 2.4–2.7 s after an export,
    about 4.5 s after an applet install. A key pressed 0.1 s before that point is still
    lost; one pressed at it is taken.
  - If the bytes at that call site differ (another OS version), fixed times are used
    instead: 6 s, or 10 s after a USB job.
  - On the web the page shows "Starting…" over the LCD until then
    (`matneo_status().ready`).
  - The file is written as `FILE.tmp` and then renamed, so a crash never leaves a half
    written state.
- **Applets** (ours and `--applet` files):
  - On a fresh flash (no state file, or `--fresh`) they are appended to the flash image
    before boot; the OS registers every applet it finds at boot.
  - With a saved state the OS does not look for new applets, so a missing one is installed
    through the emulated USB cable, as NEO Manager does: about 3 s after start the frontend
    plugs in, switches to direct mode, sends the applet and unplugs (the Neo's screen shows
    the USB dialogue for a moment). The files of every applet are kept.
  - An applet whose ID is installed with a different size or contents (a new build, another
    version) is updated: removed by ID, then installed. An identical one is left alone.
- **Time**:
  - Each frame emulates the measured time since the previous frame, at most 0.1 s, so a
    stall is not caught up.
  - Frames are paced by vsync, or by a 16 ms delay without vsync.
- **Picture**:
  - The 264×65 LCD in a streaming texture: grey-green background (`#B4BEA0`), dark pixels
    (`#1C2418`).
  - Drawn at the largest integer scale that fits the window with an 8-pixel border, and
    centred.
  - The window is resizable; the aspect ratio is always kept.
- **Keys**:
  - SDL scancodes are USB HID usages, so `session.setKey(scancode, down)` passes the
    physical key position. The Neo firmware's own tables decide the character, whatever the
    PC's layout.
  - SDL key repeats are not passed on, because the Neo repeats itself.
  - All held keys are released when the window loses focus.
  - Pause is the Applets key and Insert the Send key (`keymap.h`).
  - F13 or Ctrl+Shift+P is the on/off key (`EmulatorSession::pressPowerKey`). Off, the screen
    is blank and the CPU does not run; the OS also switches off by itself after 4 idle minutes.
    For Two-Button On, hold Enter while pressing it.
  - The panel colours follow the LCD contrast (Control Panel, "Set screen contrast"):
    `Lcd::darkGray`/`lightGray`, the OS's default 43 gives the usual colours.
- **Host keys**: Ctrl+Shift plus a letter, never sent to the Neo. F11, F12 and Pause belong
  to the Neo.

| Keys | Action |
|---|---|
| Ctrl+Shift+R | reset (RAM and flash are kept, as with the reset button) |
| Ctrl+Shift+S | screenshot `matneo-YYYYMMDD-HHMMSS.png` (3×, grey) in the current directory |
| Ctrl+Shift+F | fullscreen on/off (desktop resolution) |
| Ctrl+Shift+Q | quit (saves) |
| Ctrl+Shift+P | the Neo's on/off key (also F13) |
| Ctrl+Shift+U | plug the USB cable in or out; in keyboard mode the Neo's **Send** text is saved as `matneo-send-*.txt` |
| Ctrl+Shift+E | export every AlphaWord and matneo Edit file over USB to `matneo-export-*/` (`--export-dir`) |
| Ctrl+Shift+I | import the `--import-file N=FILE` files into AlphaWord over USB |
| Ctrl+Shift+A | install the `--usb-install FILE.os3kapp` applets over USB, as NEO Manager does (they appear in the Applets menu at once) |
| Ctrl+Shift+L | plug a virtual USB printer into the Neo's USB-A port, or unplug it; Print (F9) jobs are saved as `matneo-print-*.txt` and `.prn` ([usb.md](usb.md#printing-the-print-key)) |

- **USB**: details in [usb.md](usb.md#from-the-frontends) and
  [usb-transfer.md](usb-transfer.md).
  - Send capture runs inside the frame loop: one interrupt IN poll per emulated millisecond.
  - Export and import are a complete NEO Manager session lasting about 3 emulated seconds.
    The window keeps redrawing and handling events meanwhile.
    - Closing the window cancels an export. An import or an applet install writes the
      Neo's flash: closing the window waits until it is done.
    - Ctrl+Shift+R (reset) and Ctrl+Shift+P (power) during a session are carried out when it
      has ended.
    - If an import or install fails half way, the state file is not written again in that
      run (the last good state is kept; stderr says so).
  - The test options `--press T:KEY`, `--type T:TEXT` and `--host T:LETTER` script a
    headless run (`desktop_usb` test). An unknown key name is an error at start-up.

- **IR**: with `--ir-log`, bytes the Neo sends on UART 2 are printed to stderr as `IR: xx`.
  With `--ir-socket`, they go to the other program.

### Test

`ctest` runs `desktop_smoke`: `matneo --no-state --frames 120` with `SDL_VIDEODRIVER=dummy`.
It boots for 2 emulated seconds and quits. It exits with 77 (skipped) when the firmware files
are missing.
`desktop_applets` (`cmake/check_desktop_applets.cmake`) saves a state without our applets,
then checks that they are installed over USB, that a changed IR Terminal is updated and that
an unchanged one is left alone.

## Web

The same program compiled with Emscripten: [web.md](web.md).
