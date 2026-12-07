# The Neo's infrared hardware, and talking to it

What is known about the IR port, how other hardware can send to it and receive from it,
and IR Terminal's TV-remote mode.

Labels: **verified** (in the OS code or in matneo), **reported** (a datasheet or another
project), **guess**. Nothing on this page has been tried with a real Neo and a real
receiver yet.

## 1. What is in the Neo

- **UART 2 of the DragonBall VZ** drives the IR port (**verified**:
  [hardware.md](hardware.md#ir-beamer)). The OS sets:
  - IrDA mode (`UMISC2` IRDAEN) with TXPOL clear: a 0 bit is a short high pulse, idle
    is low;
  - RXPOL set (the receiver's output is active low);
  - 9600 or 38400 baud;
  - `NIPR2 = $0320`.
- **The transceiver chip is unknown.**
  - The manuals only say "a built-in infrared module that conforms to IrDA".
  - The Hackaday teardown names the CPU but not the IR part (**reported**).
  - The VZ's TXD2 pin (PJ5) "can directly drive an IrDA LED" (MC68VZ328UM 14.2.3), but a
    product of that time almost certainly uses an integrated IrDA transceiver module, as
    Vishay's TFDU/TFBS, Agilent/Avago's HSDL or Rohm's RPM series do (**guess**).
- **What such a transceiver does** (Vishay TFDU4101 datasheet, **reported**):
  - **TXD → LED:** a high TXD lights the LED. Pulses from 1.6 to about 20 µs pass
    unchanged. A longer high level is cut off after 20–300 µs (older revisions; newer ones
    typically 50 µs, at most 100 µs), to protect the LED. The OS's active-high IrDA pulses
    (TXPOL clear) fit this.
  - **Light → RXD:** each light pulse longer than about 1.2 µs gives one RXD pulse of about
    2.2 µs (active low). Steady light (sunlight, lamps) is ignored.
  - The wavelength is 850–900 nm, the range about 1 m at IrDA power.
- **Consequences for "anything over IR":**
  - Only **short pulses** come out. NRZ at 9600 baud (104 µs bits) would be clipped, so
    IR Terminal's raw mode only shows its levels at high baud rates, or if the Neo has no
    pulse limiter (**guess**).
  - Data must be pulse-coded: IrDA SIR, or a carrier like a TV remote's.
  - The receiver turns every pulse into a fixed short RXD pulse. The UART in IrDA mode
    reads that as a 0 bit, so anything that is not IrDA SIR arrives as noise.

## 2. Sending from the Neo to other hardware, and back (IrDA SIR)

IR Terminal in IrDA mode sends plain bytes as IrDA SIR pulses (no IrLAP, no framing):
9600–115200 baud, 8N1 ([ir-terminal.md](ir-terminal.md)). Any IrDA SIR receiver set to the
same baud rate gets those bytes. Options, none tested with a Neo:

| Option | Parts | Notes |
|---|---|---|
| **ESP32** | an IrDA transceiver module (Vishay TFDU4101 or TFBS4711, or a breakout board with one) on a UART | ESP-IDF `uart_set_mode(port, UART_MODE_IRDA)`, Arduino `Serial1.setMode(UART_MODE_IRDA)` plus the direction call. The ESP32 makes the 3/16 pulses itself. IrDA mode is half duplex: switch between transmitting and receiving. Wiring: transceiver TXD ← ESP32 TX, RXD → ESP32 RX, SD (shutdown) to GND, VCC 3.3 V with the datasheet's capacitor and LED resistor. |
| **Any MCU or USB-serial adapter** | Microchip **MCP2122** (or MCP2120) encoder/decoder plus a TFDU transceiver | MCP2122: a UART on one side, the IrDA transceiver on the other. It needs a clock of 16 × the baud rate on 16XCLK (1.8432 MHz for 115200 baud). Then an FTDI/CP2102 adapter is a plain serial port: `screen /dev/ttyUSB0 9600`. |
| **Old USB IrDA dongles** (MCS7780, SigmaTel STIR4200, KingSun) | — | Linux removed the IrDA stack and these drivers in 4.17 (2018). An out-of-tree copy exists (github.com/cschramm/irda). Not recommended. |
| **Another Neo** | IR Terminal on both | **verified** in matneo (`applet_irterm`). |

For the other direction, send IrDA SIR at the Neo's baud rate. IR Terminal shows every byte
that arrives (text or hex).

## 3. TV remotes (consumer IR) from the Neo

A TV remote sends bursts of a 36–40 kHz carrier. Receivers (TSOP-type) demodulate it, and the
lengths of the bursts and pauses carry the code. NEC, the most common protocol:
- a 9 ms burst and a 4.5 ms space;
- 32 bits, least significant first: address, inverted address (or the address's high byte
  for extended NEC), command, inverted command;
- each bit is a 562.5 µs burst followed by a 562.5 µs (0) or 1687.5 µs (1) space;
- a final burst;
- while the key is held, the repeat code every 108 ms: a 9 ms burst, a 2.25 ms space and a
  burst.

**How the Neo can make a 38 kHz carrier:**
- UART 2 in **NRZ** mode with **TXPOL set**: inverted, so the line idles low (LED off) and a
  0 bit drives it high. The manual: "1 = Inverted polarity (0 = idle)".
- At **76762 baud** (`UBAUD2 = $0026`: 33,161,216 / 16 / 27; **verified** with the emulator's
  rate formula, 0.05 % from 76800), the byte `$55` is a start bit (0) and the bits 1 0 1 0
  1 0 1 0 (LSB first), then the stop bit (1).
  - That makes five 13 µs pulses 26 µs apart in every byte: a **38.4 kHz** carrier at 50 %
    duty.
  - The stop bit and the next start bit continue the pattern, so bytes back to back give
    an even carrier.
- 13 µs pulses are well inside the transceiver's 20 µs pass-through limit (**reported**,
  TFDU4101). Whether the Neo's module passes them, and how far a remote-control receiver
  sees an 850–900 nm IrDA LED (TV receivers peak at 940 nm), is **untested**.
- **Burst lengths:** a mark of N bit times (odd) is full `$55` bytes plus a last byte that
  ends earlier:
  - `$FD`: 3 lit bit times;
  - `$F5`: 5;
  - `$D5`: 7;
  - `$FF`: only the start bit.

  562.5 µs becomes 43 bit times (560 µs); 9 ms becomes 691 (9.002 ms).
- **Spaces:** the idle line. IR Terminal times them from the end of the mark's last lit bit
  (the last byte's unlit bits count). It uses **TCN2**: the OS runs timer 2 on CLK32 (TCTL2
  `$0099`, TPRER2 0, TCMP2 `$3FFF`), so TCN2 counts every 30.5 µs. The applet only reads
  it.
  - All bytes and waits are computed before the first byte is sent: a software 32-bit
    division on the 68000 takes tens of microseconds and first made every space about
    0.6 ms too long.
  - If timer 2 is set up differently, it falls back to the millisecond uptime.

**In IR Terminal (Cmd-R):**
- Type the address and command in hex and press Enter:
  - `04 08` sends address 04, command 08;
  - `1234 A5` sends extended NEC, address 1234;
  - an empty line sends the repeat code.
- The status row shows "NEC 38k", then "sent NEC 04 08".
- Afterwards the UART goes back to the terminal's settings.

**Checked in the emulator** (ctest `applet_irterm_remote`):
- `matneo-check --ir-nec` records the time of every byte that UART 2 sends. It turns the
  bytes' bit timeline into LED intervals (with the TXPOL/IRDAEN setting), merges the
  carrier pulses into marks and decodes NEC (`src/consumer_ir.*`, 25 % tolerance).
- It reports "carrier 38.4 kHz", "NEC address 04 command 08", "NEC repeat".
- Measured lengths:

| | Target | Measured |
|---|---|---|
| Header burst | 9 ms | 9.002 ms |
| Bit burst | 562.5 µs | 560 µs |
| Header space | 4.5 ms | 4.49 ms |
| 0 space | 562.5 µs | 539 µs |
| 1 space | 1687.5 µs | 1668 µs |
| Repeat space | 2.25 ms | 2.23 ms |

- The host test `consumer_ir` runs the applet's encoder (`applets/irterm/ir_remote.c`)
  through the decoder.

**On a real Neo, all of this depends on the transceiver.** If it has no pulse limiter and
inverts or filters differently, or if its LED is too weak at 940 nm, nothing may happen.
Things to try:
- point the Neo at the TV from 10–30 cm;
- check with a phone camera (most see 850 nm IR as a faint light);
- check with a TSOP38238 receiver on an ESP32 or Arduino running IRremote, which prints
  what it decodes.

## 4. Other ideas

- **Other remote protocols** (Samsung, Sony SIRC, RC5) only need other mark and space lists
  (`IrRemoteStep` in `ir_remote.h`) and sometimes another carrier.
  - The carrier is half the baud rate: 33,161,216 / 16 / (65 − prescaler) / 2.
  - 36 kHz (RC5) is `UBAUD2 = $0024`: 71,468 baud, a 35.7 kHz carrier.
  - 40 kHz (Sony) is `$0027`: 79,715 baud, 39.9 kHz.
  - The mark lengths would then use that baud rate instead of 76762.
- **Learning a remote:** the transceiver turns each carrier pulse into a 2 µs RXD pulse. The
  UART in IrDA mode at 76800 baud reads those as 0 bits in a stream, and the timeline of
  received bytes could be decoded the same way, if the receiver responds to 940 nm light
  at all (**guess**).
