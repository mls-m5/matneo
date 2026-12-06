# matneo roadmap

The stages build on each other. Each stage has its implementation, tests and
an acceptance criterion; a stage is done when the criterion holds and the
tests are in `ctest`. Status is tracked in [TODO.md](../TODO.md).

Main goals, in order:

1. Run the owner's firmware dump (System 3.2.32 UK) and show the LCD pixel by
   pixel, with the keyboard working, in a native window.
2. Write our own programs for the Neo: an applet built with gcc for m68k, then
   a text editor of our own, other keyboard layouts, and sending arbitrary
   serial data over the infrared port.
3. Moving files between the Neo and a computer over USB, also when the computer
   has a different keyboard layout.
4. Web version (emscripten), the same core.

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

- **A1 toolchain.** gcc for m68k (`gcc-m68k-linux-gnu` or a bare-metal
  `m68k-elf` build in `/pis/tools`), a linker script and a header that build an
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
  Status: the emulated UART 2 already carries the Beamer applet's IrDA SIR
  frames (discovery XID frames `FF… C0 FF 3F … C1`, seen with matneo-check).
  Next: an IrLAP frame decoder for the log, an "IR cable" between two
  emulator instances (so Beamer can beam from one emulated Neo to another),
  and our own applet that programs UART 2 directly to send raw bytes.

## U – USB

- **U1 documentation.** How the Neo looks to a computer: keyboard mode (it
  "types" the file as key presses, so the computer's layout matters) and the
  direct mode used by NEO Manager to move files and applets.
- **U2 emulation.** The USB chip, with the emulated Neo connected to the host
  as a file transfer endpoint (first a log, then the NEO Manager protocol).
- **U3 transfer tool.** A small tool that receives files from a real Neo
  over USB in direct mode, independent of the computer's keyboard layout.
