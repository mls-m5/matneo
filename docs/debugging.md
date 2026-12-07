# Debugging firmware and applets

`matneo-check` runs the firmware headless. Its debugging options are built on
`DebugTracer` (`src/debug_trace.*`), which a debugger window can reuse later.

```sh
matneo-check --seconds 16 --press 2:Y --press 3:Enter --type "12:hi" --messages --syscalls
matneo-check --seconds 16 --press 2:Y --press 3:Enter --break 470094 --trace 20
matneo-check --seconds 5 --memory 400 40 --dump-ram ram.bin
```

Addresses and lengths are hex, with an optional `$`.

| Option | Output |
|---|---|
| `--trace N` | at the end, the last N instructions, disassembled, each with d0–d7, a0–a7 and sr *before* it ran |
| `--break ADDR` | stops in front of the instruction at ADDR (repeatable), then prints the registers, the last instructions (16 unless `--trace` says otherwise), the next instruction and 16 long words of the stack |
| `--break-skip N` | passes the first N breakpoint hits (to stop at, say, the second call of a handler; with a large `--trace` the trace then holds the whole call, as in [compatibility.md](compatibility.md#trace-comparison-large-and-small-word-the)) |
| `--syscalls` | one line per A-line syscall: opcode, slot, name, its address, the caller (return address at `(sp)`) and the first four long words after it (the C arguments) |
| `--messages` | first the list of message handlers, then one line per call of a handler: message code and name, applet, param, status pointer, caller |
| `--memory ADDR LEN` | hex dump with ASCII at the end (repeatable). Reads are side-effect free (`Machine::peek8`). |
| `--dump-ram FILE` | the 512 KiB RAM as a raw file at the end |

Extra applets: `--applet FILE` (repeatable) and `--extra-fonts` (the font applets of the
backup, [swedish.md](swedish.md)). `--flash-patch ADDR:HEXBYTES` overwrites flash bytes after
loading (repeatable), for example `44F0DE:00000000` to empty OS 3.14's RasterOp slot as in
Neo OS 3.01 ([applet-api.md](applet-api.md#is-a-service-there)).

Printing: `--printer FILE` (a virtual USB printer; the job goes to FILE and its text to
stdout) and `--printer-id ID` ([usb.md](usb.md#printing-the-print-key)).

USB debugging: `--usb-verbose` (with `--usb-keyboard` it also prints every HID report), `--usb-log N`, `--flash-log` and `--watch ADDR` (log every
change of a RAM byte with time and pc); see [usb.md](usb.md#matneo-check-options).
Breakpoints hit while a USB action runs are logged (registers, stack, trace for the first
three; then one line each) instead of stopping.

Two Neos with an IR beam between them (`--ir-peer`, `--peer-press`, `--ir-log`, ...):
[infrared.md](infrared.md).

The older options (`--seconds`, `--press`, `--hold`, `--type`, `--power`, `--battery`, `--port`,
`--screen`, `--expect-screen`, `--log`)
are described at the top of `src/check_main.cpp`.

## Example output

```text
handler $470094 AlphaWordPlus UK         id $A000
message $00018 INIT -> AlphaWordPlus UK ($A000) param $00000000 status* $0007FF84 from $41762C
syscall $A0B8 #46 IsAutoRepeatEnabled at $4708F2 from $4723A4 args 00000000 …
message $00020 CHAR -> AlphaWordPlus UK ($A000) param $00000068 …
```

A boot test (16 s, Y, Enter, typing "hi") gives about 500 syscalls. The most common are
memcpy, strcpy, strlen and the file and text-editor services.

## How it works

- **Hook.** `Machine::onInstruction` is a `std::function` that `Machine::step()` calls before
  every instruction, but only when it is set. `requestBreak()` makes `Machine::run()` return
  after the current instruction.
  - Without a hook the cost is one branch per instruction. Measured: 16 emulated seconds take
    2.24 s with it and 2.26 s without it.
  - `DebugTracer` installs the hook in its constructor and removes it in its destructor.
  - The hook does nothing while the CPU is stopped (`STOP`).
- **Breakpoints.**
  - In `Machine::run` (frontends), a breakpoint stops *after* the instruction at it.
  - `matneo-check` steps itself and tests `isBreakpoint(pc)` before each step, so it stops
    *in front of* the instruction.
- **Syscalls.** Applets call the OS with A-line words (`$A000 + 4 × slot`). The OS's
  vector 10 handler looks the slot up in its jump table; see
  [file-formats.md](file-formats.md#os-services-syscalls).
  - The tracer logs every instruction word `$Axxx` before it runs.
  - Applets reach the A-line word with `jsr`, so `(sp)` is the caller and the arguments
    follow it.
  - The names (285 slots) come from betawise `os3k/syscall.c` (MIT) and are in
    `src/syscall_names.cpp`. Unknown or empty slots print `?`.
  - The OS's own code calls its functions directly, so only applet → OS calls show up.
- **Messages.** `findAppletEntries` reads the handlers from the flash:
  - the System applet: its header offset is at `$410048` in the OS package, and its entry
    `$4100A0` is absolute
  - the applet chain from `$470000`: header + rom_size, entry = header + `entry_point`
  - The tracer logs when the pc reaches a handler's entry. The call is
    `entry(message, param, status*)`: `4(sp)`, `8(sp)` and `12(sp)`.
  - The OS's dispatcher is at `$0041762A` (`jsr (a0)`, after `pea $18` for INIT).
  - Message names come from betawise `os3k/os3k_applet.h`.
  - Call `refreshApplets()` again if the flash changes (an applet installed at run time).

## Limits

- If an interrupt is taken instead of the instruction at the pc, the hook has already
  logged that instruction. A syscall can then appear twice.
- Applets loaded into RAM are not in the handler list.
- The trace keeps registers, not memory. Use `--break` with `--memory` to look at buffers.

Tests: `test/debug_trace_test.cpp` (synthetic flash with an applet and a syscall stub; no
dumps needed).
