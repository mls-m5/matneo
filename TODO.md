# TODO – matneo

**Goal:** Run the firmware from my own AlphaSmart Neo 2 with the screen shown
pixel by pixel, then write our own programs for it (a text editor, keyboard
layouts, infrared messages). The stages are described in
[docs/roadmap.md](docs/roadmap.md).

## CPU

- [x] C1: 68000 core with a small unit test.
- [ ] C2: SingleStepTests runner (`matneo-cputest`) and all instruction files at 100 %.
- [ ] C3: disassembler and trace log.

## Machine

- [ ] Research: `docs/hardware.md` and `docs/file-formats.md` from the web and the dumps.
- [ ] M1: memory map and loading the dumps; first instructions of the small ROM run.
- [ ] M2: the DragonBall VZ peripherals the firmware uses; boot reaches the main loop.
- [ ] M3: LCD; PNG of the start screen.
- [ ] M4: keyboard matrix.
- [ ] M5: flash writes, saved between runs.
- [ ] M6: sleep, battery, clock.

## Frontend

- [ ] F1: native SDL window.
- [ ] F2: debugger tools.
- [ ] F3: web build.

## Own programs

- [ ] A1: m68k gcc toolchain and a hello applet.
- [ ] A2: applet API docs and C library.
- [ ] A3: our own text editor.
- [ ] A4: keyboard layouts.
- [ ] A5: infrared output.

## USB

- [ ] U1–U3: document the USB modes, emulate them, file transfer tool.
