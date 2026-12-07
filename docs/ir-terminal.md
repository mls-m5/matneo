# IR Terminal

An applet that sends what you type over the Neo's infrared port and shows
what arrives, as text or hex. Source `applets/irterm/irterm.c`, built with the
[applet SDK](applet-sdk.md) as `build/applets/irterm.os3kapp` (id `$FF72`,
"IR Terminal" 0.1). It drives UART 2 of the DragonBall directly; the OS's IR
stack (Beamer, IrDA printing) is not involved.

## Screen and keys

```
hej                                   <- received bytes (rows 1-2), newest last
                                      
> hello_                              <- input line (row 3)
9600 IrDA line US tx 5 rx 3           <- baud, framing, mode, layout, counters
```

| Key | Action |
|---|---|
| letters, digits, ... | into the input line (line mode) or sent at once (key mode) |
| Enter | line mode: send the line, then CR LF; key mode: send CR (LF) |
| Backspace | line mode: delete; key mode: send `$08` |
| Cmd-B | next baud rate: 9600, 19200, 38400, 57600, 115200 |
| Cmd-M | line mode / key mode |
| Cmd-I | IrDA framing / raw NRZ (see below) |
| Cmd-H | show received bytes as text / hex |
| Cmd-X | line mode: the line is hex digits (`c0 ff ee` or `c0ffee`, other characters are ignored) |
| Cmd-N | lines end with CR LF / with nothing |
| Cmd-L | next keyboard layout: US, Swedish, Sv Dvorak, Svorak (as in [matneo Edit](editor.md)) |
| Cmd-K | clear the received bytes |
| Cmd-R | remote mode: the line is an NEC TV-remote code, `AA CC` or `AAAA CC` in hex; Enter sends it, an empty line the repeat code (38.4 kHz carrier from the UART; untested on hardware, see [ir-hardware.md](ir-hardware.md)) |
| Esc | leave (the UART gets the OS's settings back) |

In the text view a CR, an LF or a CR LF starts a new row; other control
bytes show as `.`. The hex view shows the last 26 bytes. The applet keeps its
settings and the last 256 received bytes while it is not open, but it only
receives while it is open.

## The UART (MC68VZ328UM chapter 14)

On opening, the applet saves `USTCNT2`, `UBAUD2`, `UMISC2` and `NIPR2` (once:
a second `MSG_SETFOCUS` without `MSG_KILLFOCUS` keeps the saved values) and
sets them like the OS does for IrDA (see [hardware.md](hardware.md#ir-beamer)):

| Register | Value |
|---|---|
| `USTCNT2` `$FFFFF910` | `$E100`: UART, receiver and transmitter on, 8 data bits, 1 stop bit, no parity, no interrupts |
| `UBAUD2` `$FFFFF912` | the baud rate, below |
| `UMISC2` `$FFFFF918` | RTSCONT and IRDAEN on, RXPOL on, RTS and TXPOL off (as the OS); raw mode: IRDAEN and RXPOL off |
| `NIPR2` `$FFFFF91A` | `$0320` as the OS (non-integer prescaler off) |

The rate is clock / (65 − prescaler) / 2^divide / 16 with the system clock
of 33,161,216 Hz:

| Baud | `UBAUD2` | Actual |
|---|---|---|
| 9600 | `$0326` | 9595 |
| 19200 | `$0226` | 19191 |
| 38400 | `$0126` | 38381 |
| 57600 | `$001D` | 57572 |
| 115200 | `$002F` | 115143 |

On leaving (Esc, the Applets key) it waits until the transmitter is empty (at
most 0.5 s), switches the UART off and writes the saved values back, so the
OS's own IR use finds what it left. Checked in the emulator: after Esc the
registers read as before the applet was opened.

Sending writes the bytes from a 256-byte queue into the 64-byte transmit
FIFO when it has room (`UTX2` TX AVAIL). Receiving reads `URX2` (status and
data in one word; reading the data byte takes it from the FIFO) while DATA
READY is set.

## Polling and the OS loop

The applet uses no interrupts (the OS's UART 2 handler would take the
bytes). The OS calls the applet with `MSG_IDLE` only about six times a second,
and the 64-byte receive FIFO is full after 67 ms at 9600 baud (5.6 ms at
115200), so polling only on `MSG_IDLE` loses bytes. Measured in the
emulator:

- On `MSG_IDLE` the applet therefore polls in a loop until a key is held
  (`IsKeyDownNow`, service 44, reads the matrix directly) and then returns,
  so the OS can scan and queue the key.
- The OS scans the keyboard in its own loop, not in an interrupt. While a key
  is held and for 100 ms after it, the applet returns at once, so the OS also
  sees the key go up; otherwise a second press of the same key looks like
  holding it (`c0ffee` arrived as `C0 FE`).
- `ScanKeyboard` (service 41) cannot be called in the loop instead: it
  sometimes takes about 0.5 s.
- The screen is redrawn when the line has been quiet for 30 ms, so drawing
  does not hold up a burst.

Consequences:

- While IR Terminal is open and no key is pressed, the CPU polls without
  pause and the OS's idle work (auto power-off) waits.
- While you type, received bytes are read only when the OS calls the applet,
  so a burst of more than 64 bytes that arrives during typing can lose bytes
  (the status row's `rx` count shows what arrived).

## What a receiver needs

- **IrDA mode (default):** an IrDA SIR receiver (a PC IrDA adapter in SIR
  mode or an IrDA transceiver chip with an encoder/decoder) at the same baud
  rate, 8N1. The bytes are raw: no IrLAP framing, no BOF/EOF, no CRC. A Linux
  IrDA dongle used as a plain serial SIR port (not through the IrLAP stack),
  or another Neo running IR Terminal, receives them as typed.
- **Raw mode (Cmd-I, IRDAEN off):** the UART sends NRZ: the IR LED follows
  the TX line for whole bit times instead of short IrDA pulses. That needs a
  receiver that sees light levels (not an IrDA demodulator); untested on a
  real Neo, and the emulator's IR link drops bytes that are not in IrDA mode on
  both sides.

## Tests

| Test | What it checks |
|---|---|
| `irterm` (host, `test/irterm_test.cpp`) | the text view (`received_text.c`): CR, LF, CR LF, dots, wrapping, the ring after it wraps |
| `applet_irterm` | two Neos (`matneo-check --ir-peer`) open IR Terminal; A types "hej" and Enter at 9600 baud; B shows "hej" (`irterm-send.png`, `irterm-receive.png`) |
| `consumer_ir` (host) | the NEC encoder (`ir_remote.c`) through `src/consumer_ir.*`'s decoder |
| `applet_irterm_remote` | Cmd-R, `04 08` Enter, Enter: `matneo-check --ir-nec` decodes the UART 2 byte timeline as "NEC address 04 command 08" and "NEC repeat", carrier 38.4 kHz |
| `applet_irterm_hex` | both switch to 115200 baud; A sends the hex line `c0ffee`; B shows `C0 FF EE` in hex view (`irterm-hex-send.png`, `irterm-hex-receive.png`) |

Checked by hand: a 73-byte line (longer than the FIFO) arrives complete at
9600 and 115200 baud.
