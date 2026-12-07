# Infrared (IrDA)

The Neo's IR port is **UART 2** of the DragonBall in IrDA SIR mode (see
[hardware.md](hardware.md#ir-beamer)). matneo models the UART timing and connects two Neos:
- in one process: `IrLink`, `matneo-check --ir-peer`
- between two running programs: `matneo --ir-socket`
- between two tabs of the web page: `web/infrared.js` (BroadcastChannel)

**Result:** the stock Beamer applet beams an AlphaWord file from one emulated Neo to another.
Neo B saves it and shows it in AlphaWord. The `ctest` test `ir_beam` checks this.

## UART timing (`src/dragonball.*`)

Source: MC68VZ328UM chapter 14.

- **Baud rate**:
  - Normally: system clock / (65 − PRESCALER) / 2^DIVIDE / 16, from UBAUD.
  - With NIPR PRESEL set: system clock / (2^(SELECT+1) × (1 + STEP/256)) / 2^DIVIDE / 16.
  - The Neo OS uses `UBAUD2 = $0326` (9596 baud, discovery) and `$0126` (38382 baud). At
    reset the PLL runs at half speed, so the same values give half the rate.
- **Character time**: start + 7/8 data + parity + 1/2 stop bits (USTCNT), e.g. 10 bits for 8N1.
- **Transmit**:
  - A FIFO of 8 bytes (UART 1) or 64 bytes (UART 2) feeds a shift register.
  - `onUartTransmit` fires when a character's stop bit is done. Bytes therefore leave at the
    programmed rate.
  - Writes to a full FIFO, or while TXEN/UEN is off, are ignored. Clearing TXEN flushes the
    FIFO.
  - UTX status bits:

| Bit | Meaning |
|---|---|
| FIFO EMPTY | the FIFO is empty |
| FIFO HALF | UART 1: fewer than 4 bytes; UART 2: free slots ≥ 4 × the HMARK TX level |
| TX AVAIL | there is room in the FIFO |
| BUSY | a character is being sent or waiting |
| CTS STAT | reads as asserted |
| SEND BREAK, NOCTS | read back as written |

  - Interrupts: TXEE (empty), TXHE (half), TXAE (available).
- **Receive**:
  - `receiveUart` puts a byte in the 12/64-byte FIFO.
  - It is ignored while UEN/RXEN is off. A full FIFO sets OVRUN.
  - URX status: FULL, HALF (UART 2: ≥ 4 × the HMARK RX level), DATA READY, and OLD DATA (data
    waiting and the line idle for more than 30 bit times).
  - Interrupts: RXRE, RXHE, RXFE, ODEN.
- IrDA pulse shaping, polarity and break characters are not modelled. Bytes are passed as
  bytes.

## Two Neos in one process: `IrLink` (`src/ir_link.*`)

- `IrLink link{machineA, machineB}` hooks both machines' UART transmit callbacks.
- A byte finished by one machine arrives in the other machine's UART 2 receive FIFO, but
  only when all of these hold:
  - the receiver is on
  - both UARTs are in IrDA mode (UMISC IRDAEN)
  - the baud rates agree within 3 %
- Otherwise the byte is lost (`lost()`), as light at the wrong speed would be.
- The machines must run in lockstep. `matneo-check` steps B after every instruction of A, so
  a byte arrives less than one instruction after its stop bit.

## Trying it: `matneo-check --ir-peer`

| Option | Meaning |
|---|---|
| `--ir-peer` | runs a second Neo B with the same flash |
| `--peer-press T:KEY`, `--peer-type T:TEXT` | script B's keys like `--press` / `--type` |
| `--peer-screen FILE.png` | writes B's LCD at the end |
| `--peer-expect-screen FILE.png` | fails unless B's LCD matches |
| `--ir-log` | prints every byte: `ir A>B C0`, `lost` when it was not received |
| `--ir-nec` | (one Neo) records UART 2's bytes with their times and decodes them as TV-remote NEC frames ([ir-hardware.md](ir-hardware.md)) |
| `--expect-ram TEXT`, `--peer-expect-ram TEXT` | fail unless the text is in A's / B's RAM |

The test `ir_beam` (CMakeLists.txt) is this key script:

| Time (s) | Neo A (sender) | Neo B (receiver) |
|---|---|---|
| 2, 3 | Y, Enter (battery question) | Y, Enter |
| 12 | types "hello beam" into AlphaWord File 1 | |
| 14–18 | | Applets, Down ×3, Enter (Beamer) |
| 16–20 | Applets, Down ×3, Enter (Beamer) | |
| 19, 20 | | Down, Enter: **Receive** ("Searching…" / waiting) |
| 21, 22 | Enter (Send), Enter (File 1) | |
| 25 | **Send** key: discovery, connect, transfer | |
| 33 | | Enter: save into File 1 ("File 1 was successfully received") |
| 38–44 | | Esc, Applets, Up ×3, Enter: AlphaWord shows "hello beam" |

How to start each side:
- **Receive** on B: Beamer, then Down, then Enter. B then waits for a sender.
- **Send** on A: Beamer, then Enter (Send), then Enter on the file, then the Send key.
- A shows "File 1 was successfully beamed".

## Decoding the frames: `tools/irda_decode.py`

```sh
matneo-check --ir-peer --ir-log … | tools/irda_decode.py
```

The tool undoes the SIR framing for each direction:
- extra BOFs `FF`, BOF `C0`, EOF `C1`
- escape `7D` with XOR `20`
- the FCS check: CRC-16-CCITT reflected, init FFFF, good residual F0B8

It then describes each layer:
- **IrLAP**: address and C/R bit; I/S/U frames with Ns, Nr and P/F; XID discovery; SNRM/UA
  negotiation parameters
- **IrLMP** connect and data
- **TinyTP** credits
- **OBEX** opcodes and headers

The beam of "hello beam" decodes as:

```text
A>B addr 7F cmd XID P/F source 18000000 dest FFFFFFFF slots 6 slot 0
B>A addr 7F rsp XID P/F … info 82 24 00 41 6c 70 68 61 53 6d 61 72 74 ".$.AlphaSmart"
A>B XID slots 1–5, then slot 255 (end of discovery, A's own nickname)
A>B addr 7F cmd SNRM P/F … new addr 19 | baud rate 9600/19200/38400/57600, …
B>A addr 19 rsp UA P/F … | baud rate 9600/19200/38400/57600, …
A>B I | LMP control connect 82->0                 (IAS)
A>B I | LMP data 82->0 … "..OBEX.IrDA:TinyTP:LsapSel"   (IAS query)
A>B I | LMP control connect 84->84               (TinyTP)
A>B I | TTP credit 1 | OBEX CONNECT version 1.0 max packet 512
B>A I | TTP credit 1 | OBEX Success …
A>B I | TTP credit 1 | OBEX PUT, Name "File 1", Length 512
A>B I | TTP credit 1 | OBEX PUT, Body "hello beam"
A>B I | TTP credit 1 | OBEX PUT final, End of Body ""
B>A I | TTP credit 1 | OBEX Success
A>B DISC / B>A UA
```

So Beamer is plain IrOBEX over TinyTP, found through IAS (class "OBEX"):
- The file name is the AlphaWord file's name.
- The body is the AlphaWord text bytes in the Neo's character set.
- Both sides offer up to 57600 baud. The whole exchange of 650 bytes takes about 8 emulated
  seconds, most of it discovery and IrLAP turnarounds.

A PC with an IrDA adapter (Linux irda/OBEX tools) should therefore be able to receive from a
Neo. A program of ours can talk to Beamer the same way.

## Two running programs: `matneo --ir-socket PATH` (Linux)

```sh
build/matneo --ir-socket /tmp/neo-ir --state a.state
build/matneo --ir-socket /tmp/neo-ir --state b.state    # second window
```

- The first program listens on the Unix domain socket and the second connects.
  - Each program first tries to connect; a socket file nobody answers on is removed.
  - If both start at the same moment and both end up listening, the one whose socket file
    was replaced notices within 0.1 s and connects to the other.
  - Records wait in an output buffer while the socket is full (up to 1 MiB), so they are
    never split or lost.
- Each byte A's UART 2 sends goes over the socket with A's baud rate and IrDA flag (6 bytes
  per record).
- The receiver feeds the bytes into its UART 2 no faster than one character time each. To do
  that, the frontend runs the emulation in 1 ms slices while a socket is open. Bytes are
  dropped under the same rules as `IrLink`.
- Both programs run in real time independently. IrLAP's turnaround times (hundreds of ms)
  are far above the added latency (about one frame).
- `--ir-log` prints the sent bytes to stderr; feed them through `tools/irda_decode.py`.
- The socket class `IrSocket` (`src/ir_socket.*`) is not part of the core and not of the web
  build. The pacing is `IrReceiver` (`src/ir_receiver.*`), in the core and without I/O.
  It queues received bytes, delivers them one character time apart and drops them under
  `IrLink`'s rules. The web build uses it too.

## Two browser tabs: `web/infrared.js`

The web page beams to other tabs and windows of the same origin
(see [web.md](web.md#infrared-between-tabs)):

- Each byte UART 2 sends goes to `window.matneoInfrared(byte, baud, irda)`.
- `infrared.js` posts the bytes of one burst as one message on
  `BroadcastChannel('matneo-ir')`.
- The other tabs pass each byte to `matneo_ir_receive`, which queues it in an
  `IrReceiver`. The bytes are then paced into UART 2 in 1 ms slices, as with the socket.
- Every tab with IR on receives (like several Neos facing one beamer). A tab never gets its
  own bytes.

## Tests

| Test | What it checks |
|---|---|
| `test/machine_test.cpp` | baud rates for the OS's register values, TX FIFO draining and status bits, TX interrupts, flush on TXEN off, receive gating and OLD DATA |
| `test/ir_link_test.cpp` | delivery both ways after one character time, loss on baud mismatch or receiver off, chaining of callbacks, `IrReceiver`'s pacing, the Unix socket transport and its pacing |
| `web_page_infrared` (web ctest, headless Chrome, needs the dumps) | two tabs of the real page: Beamer sends File 1 from A, B receives it and shows it in AlphaWord ([web.md](web.md#test)) |
| `web_infrared` (ctest, Node) | `web/infrared.js` between three tabs in Node VM contexts: delivery, no echo of a tab's own bytes, nothing while off |
| `ir_beam` (ctest, needs the dumps) | the complete Beamer transfer above, checked through B's RAM and screen |
