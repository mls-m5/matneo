# TODO – matneo

**Goal:** Run the firmware from my own AlphaSmart Neo 2 with the screen shown
pixel by pixel, then write our own programs for it (a text editor, keyboard
layouts, infrared messages). The stages are described in
[docs/roadmap.md](docs/roadmap.md).

## CPU

- [x] C1: 68000 core with a small unit test.
- [x] C2: SingleStepTests runner (`matneo-cputest`): state 1,000,057 of 1,000,060 (3 suspected test-data errors), cycles 100 % ([docs/cpu.md](docs/cpu.md)).
- [x] C3: disassembler (`matneo-dis`, 99.9 % agreement with capstone on the OS).

## Machine

- [x] Research: [docs/hardware.md](docs/hardware.md) and [docs/file-formats.md](docs/file-formats.md) from the web and the dumps.
- [x] M1: memory map, chip selects and the flash image from the dumps (Small ROM + OS 3.14 + applets).
- [x] M2: DragonBall VZ peripherals the firmware uses (PLL, interrupts, timers, ports, RTC, UART); boot reaches AlphaWord.
- [x] M3: LCD (two ST7565R); `matneo-check --screen` writes a PNG.
- [x] M4: keyboard matrix and keyboard interrupt; typing in AlphaWord works (test `boot_alphaword`).
- [x] M5: flash writes (M29W320EB command set; the OS installs applets over USB with it), saved between runs (state file).
- [x] M6: on/off (PG2 power circuit, auto power-off, Two-Button On), battery measurement (RC timing on PM4/PM5), contrast ([docs/hardware.md](docs/hardware.md)).

## Frontend

- [x] F1: native SDL window (`matneo`, [docs/frontends.md](docs/frontends.md)).
- [x] F2: debugging tools in matneo-check: trace, breakpoints, syscall and message logs ([docs/debugging.md](docs/debugging.md)).
- [x] F3: web build with emscripten, firmware from the user's files in IndexedDB ([docs/web.md](docs/web.md)); not yet tried in a real browser.

## Own programs

- [x] A1: m68k gcc toolchain (`/pis/tools/m68k`), SDK in `sdk/` and a hello applet ([docs/applet-sdk.md](docs/applet-sdk.md)).
- [x] A2: applet API reference ([docs/applet-api.md](docs/applet-api.md)) with pixel graphics and timing, and the Bounce example.
- [x] A3: our own text editor applet, matneo Edit ([docs/editor.md](docs/editor.md)); text in applet RAM.
- [x] A3b: the editor saves to the OS file system (8 files like AlphaWord).
- [x] A3c: editing features: selection, clipboard shared with AlphaWord, Find, undo, word count; Send types with the computer's layout (Swedish or US).
- [x] A4: keyboard layouts in our own applets: US and Swedish (å ä ö), Cmd-L switches. The firmware's global layouts cannot be extended (docs/editor.md).
- [x] A5a: IR link between two emulated Neos; the stock Beamer beams a file from one to the other ([docs/infrared.md](docs/infrared.md)).
- [x] A5b: our own IR Terminal applet that sends and receives arbitrary bytes ([docs/ir-terminal.md](docs/ir-terminal.md)).
- [x] A6: Swedish on the stock firmware: Option combinations and the SV font applets ([docs/swedish.md](docs/swedish.md)).

## USB

- [x] U1: [docs/usb-transfer.md](docs/usb-transfer.md): keyboard mode vs direct mode.
- [x] U2: the ISP1763A USB controller and a host model: enumeration, keyboard-mode Send, direct mode and NeoProtocol file reads from the emulated Neo ([docs/usb.md](docs/usb.md)).
- [x] U2b: USB in the frontends: Ctrl+Shift+U plugs the cable and captures Send as text, Ctrl+Shift+E exports the files, Ctrl+Shift+I imports ([docs/usb.md](docs/usb.md)).
- [x] U4: install and remove applets over USB: works against the emulated Neo (the OS programs our flash model); `matneo-usb install` works on the owner's Neo (2026-12-07).
- [x] U3: `matneo-usb` for a real Neo (Linux usbfs): list, get, put files ([docs/usb-transfer.md](docs/usb-transfer.md)); works on the owner's Neo.

## Compatibility and infrastructure

- [x] Compatibility sweep of the stock applets ([docs/compatibility.md](docs/compatibility.md), `tools/compat_sweep.py`).
- [x] CI: native CTest, applets, web site (`.github/workflows/ci.yml`).
- [x] Documentation link check (`tools/check_links.py`).

## Open

- [x] USB printing: the ISP1763A host controller, its internal hub and a virtual printer; F9 prints File 1 to a text file ([docs/usb.md](docs/usb.md)).
- [x] Swedish Dvorak and Svorak layouts in matneo Edit (typing and Send).
- [ ] NEO 2 radio (wireless applets).
- [x] `matneo-usb`, matneo Edit and Bounce on the real Neo ([docs/real-neo.md](docs/real-neo.md)).
- [ ] IR Terminal on the real Neo. (The device's OS: System 3 Neo 3.1, Jul 25 2006, see docs/real-neo.md.)
- [ ] Try the web build in a real browser.
