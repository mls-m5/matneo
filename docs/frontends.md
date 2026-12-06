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
| `--dump DIR` | backup directory (default: the build's `MATNEO_DUMP_DIR`). Loaded with `FlashImage::fromBackup`: Small ROM, OS 3.14 and the applets. |
| `--state FILE` | state file (default `$XDG_DATA_HOME/matneo/neo.state`, else `~/.local/share/matneo/neo.state`) |
| `--no-state` | neither load nor save a state file |
| `--fresh` | ignore the state file at start (it is overwritten on exit) |
| `--scale N` | initial window size, N × (264 + 16) by N × (65 + 16) |
| `--frames N` | quit after N frames; each frame is then exactly 1/60 s of emulated time |

### Behaviour

- **State**:
  - At start the state file is loaded if it exists. Otherwise the flash is built from the
    firmware files and RAM is empty. The OS then asks the lithium-battery question once:
    answer Y, Enter.
  - The state is saved on exit, and every 10 s when the flash is dirty or RAM differs from
    the last save.
  - The file is written as `FILE.tmp` and then renamed, so a crash never leaves a half
    written state.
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
  - Pause is the Neo's on/off key and Insert the second special key (`keymap.h`).
- **Host keys**: Ctrl+Shift plus a letter, never sent to the Neo. F11, F12 and Pause belong
  to the Neo.

| Keys | Action |
|---|---|
| Ctrl+Shift+R | reset (RAM and flash are kept, as with the reset button) |
| Ctrl+Shift+S | screenshot `matneo-YYYYMMDD-HHMMSS.png` (3×, grey) in the current directory |
| Ctrl+Shift+F | fullscreen on/off (desktop resolution) |
| Ctrl+Shift+Q | quit (saves) |

- **IR**: bytes the Neo sends on UART 2 are printed to stderr as `IR: xx`.

### Test

`ctest` runs `desktop_smoke`: `matneo --no-state --frames 120` with `SDL_VIDEODRIVER=dummy`.
It boots for 2 emulated seconds and quits. It exits with 77 (skipped) when the firmware files
are missing.

### Web later

`App::frame()` does all the work of one displayed frame: events, emulation, drawing,
autosave. `main()` only loops over it.

A web build (as matnes' `web_main.cpp`) can call the same function from
`emscripten_set_main_loop_arg`. It has to replace the state file with browser storage.
