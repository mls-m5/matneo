# matneo roadmap

The stages build on each other. Each stage has its implementation, tests and
an acceptance criterion; a stage is done when the criterion holds and the
tests are in `ctest`. Status is tracked in [TODO.md](../TODO.md).

Main goals, in order:

1. Run the owner's firmware and show the LCD pixel by pixel, with the keyboard
   working, in a native window. (The device's own OS, 3.2 from 2006, was not
   dumped completely; matneo runs OS 3.14 from NEO Manager 3.9 with the owner's
   applets: [hardware.md](hardware.md#os-version-numbers).)
2. Write our own programs for the Neo: an applet built with gcc for m68k, then
   a text editor of our own, other keyboard layouts, and sending arbitrary
   serial data over the infrared port.
3. Moving files between the Neo and a computer over USB, also when the computer
   has a different keyboard layout.
4. Web version (emscripten), the same core.

## Status (December 2026)

| Stage | State |
|---|---|
| C1-C3 CPU, SingleStepTests, disassembler | done ([cpu.md](cpu.md)) |
| M1-M6 machine | done: boots to AlphaWord, LCD, keyboard, flash writes, power and battery |
| F1 native window, F2 debugging tools | done ([frontends.md](frontends.md), [debugging.md](debugging.md)) |
| F3 web | builds, the Node test boots the firmware; not yet tried in a real browser ([web.md](web.md)) |
| A1-A4 SDK, applet API, matneo Edit, layouts | done ([applet-sdk.md](applet-sdk.md), [editor.md](editor.md)) |
| A5 infrared | done: IR link between two emulated Neos (Beamer works), IR Terminal applet ([infrared.md](infrared.md), [ir-terminal.md](ir-terminal.md)) |
| U1-U4 USB | done against the emulated Neo: keyboard-mode Send, direct mode, files, applet install; `matneo-usb` for a real Neo untested on hardware ([usb.md](usb.md), [usb-transfer.md](usb-transfer.md)) |
| Stock applets | all run except the wireless ones and Print ([compatibility.md](compatibility.md)) |
| CI | native CTest, applets and web site ([.github/workflows/ci.yml](../.github/workflows/ci.yml)) |

## Open

- **Printing (F9).** The OS prints as a USB host through the ISP1763A; matneo
  has no host controller, so Print ends in an OS assertion
  ([compatibility.md](compatibility.md#print-f9)).
- **NEO 2 radio.** The wireless applets (Responder, Accelerated Reader,
  Keywords) wait for the radio. The OS's probe on Port E/B/M is documented
  ([compatibility.md](compatibility.md#wireless-neo-2-radio)); the radio's
  protocol is unknown.
- **Real hardware.** `matneo-usb` (files, applet install), matneo Edit and IR
  Terminal on a real Neo, Send with AltGr characters on Linux, IR against a
  PC IrDA adapter ([real-neo.md](real-neo.md), [ir-hardware.md](ir-hardware.md)).
- **Web in a real browser.** Only the Node test has run the web build.
- **The device's own OS.** Only a window of the 2006 OS 3.2 was read back;
  a full dump would let matneo run exactly what the device runs.

## C – CPU

- **C1 core.** 68000 instruction set as in the DragonBall VZ's 68EC000 core:
  all instructions, exceptions, interrupts with vectors from the bus, STOP,
  trace. Small unit tests in `test/cpu_test.cpp`.
- **C2 SingleStepTests.** Run SingleStepTests/680x0 (68000/v1, about one
  million tests) with `matneo-cputest`; `ctest` runs it when the test directory
  exists. Acceptance: every file at 100 % on registers, flags and memory,
  except documented address-error cases. Cycles: compared and documented.
- **C3 disassembler and trace.** `matneo-dis`, a disassembler used by the
  debugger, the trace log and the dump tools.

## M – machine

- **M1 memory map.** RAM, flash (small ROM at `$400000`, OS and applets
  after it), chip selects, DragonBall registers at `$FFFFF000`. Load the dumps
  (`.os3kos`, raw flash images). Acceptance: the reset vector is read and the
  first thousand instructions run without touching unmapped memory (logged).
- **M2 DragonBall VZ peripherals.** PLL and clock, interrupt controller,
  timers, GPIO ports, SPI, UART (IR), real-time clock, watchdog; only what the
  firmware uses, each with a test. Acceptance: the boot runs to the main loop
  (logged by a trace of PC ranges).
- **M3 LCD.** The display controller(s) and the frame buffer as pixels.
  `matneo-check` renders a PNG of the screen after N cycles. Acceptance: the
  start screen of the real firmware shows up as on the device.
- **M4 keyboard.** The key matrix, with a mapping from the PC keyboard
  (layout independent: the position of a key, not its character).
  Acceptance: type text in AlphaWord.
- **M5 flash writes and persistence.** The flash command set (erase/program)
  so the firmware can save files and settings; the flash image is saved
  between runs. Acceptance: a file written in AlphaWord is still there after
  restarting the emulator.
- **M6 power and timing.** Sleep/wake, the battery level, the real-time
  clock and a correct CPU speed.

## F – frontend

- **F1 native window.** SDL2: the LCD scaled with integer factors, keyboard,
  pause, reset, save state. Started as `matneo [--dump DIR]`.
- **F2 debugger.** Headless trace with symbols, breakpoints, memory dump.
- **F3 web.** Emscripten build of the same core (planned for from the start:
  no threads or blocking I/O in the core).

## A – own applications

- **A1 toolchain.** gcc for m68k (the Bootlin m68k-68xxx uClibc toolchain,
  gcc 14.3, in `/pis/tools/m68k`), a linker script and a header that build an
  `.os3kapp` with our own code. Acceptance: a "hello" applet that the real
  firmware lists and runs in the emulator.
- **A2 applet API.** Document the firmware's applet calls (screen, keyboard,
  files) in `docs/applet-api.md`; a small C library for them.
- **A3 text editor.** Our own editor applet, the starting point for further
  programs.
- **A4 keyboard layouts.** Swedish and other layouts (the key matrix to
  characters, including å ä ö), first in our own editor, then for the whole
  system if the firmware allows it.
- **A5 infrared.** Send arbitrary bytes over the IR port (UART/IrDA) from
  an applet; in the emulator the IR output is a log or a TCP/pipe endpoint.
  Done: the emulated UART 2 carries the Beamer applet's IrDA SIR frames,
  `--ir-log` with `tools/irda_decode.py` decodes IrLAP, two emulated Neos (or two programs over a socket)
  beam to each other, and IR Terminal programs UART 2 directly.

## U – USB

- **U1 documentation.** How the Neo looks to a computer: keyboard mode (it
  "types" the file as key presses, so the computer's layout matters) and the
  direct mode used by NEO Manager to move files and applets.
- **U2 emulation.** The USB chip, with the emulated Neo connected to the host
  as a file transfer endpoint (first a log, then the NEO Manager protocol).
- **U3 transfer tool.** A small tool that receives files from a real Neo
  over USB in direct mode, independent of the computer's keyboard layout.
