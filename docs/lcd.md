# LCD (`src/lcd.*`)

The Neo's 264×65 panel is driven by two ST7565R-compatible controllers, one per half (see
[hardware.md](hardware.md#lcd)). `St7565` models one controller and `Lcd` combines the two.
Neither class knows about the bus; the machine maps the ports:

| Address | Call |
|---|---|
| `$01008000` write / read | `writeCommand(Lcd::Left, v)` / `readStatus(Lcd::Left)` |
| `$01008001` write / read | `writeData(Lcd::Left, v)` / `readData(Lcd::Left)` |
| `$01000000` write / read | `writeCommand(Lcd::Right, v)` / `readStatus(Lcd::Right)` |
| `$01000001` write / read | `writeData(Lcd::Right, v)` / `readData(Lcd::Right)` |

`Lcd::pixels()` returns 264 × 65 bytes, row by row, 1 = dark. The left controller's segment n
is x = n and the right one's is x = 132 + n. Row 64 is the controller's COMS row (page 8, bit 0).
AlphaWord draws descenders there.

## Controller model

Source: ST7565R datasheet Ver 1.3 (`/pis/tools/docs/ST7565R.txt`).

- Display RAM: 9 pages × 132 columns. A data byte is 8 vertical pixels, bit 0 on top.
  - Writes and reads advance the column, which stops at 131 (`$83`).
  - In read-modify-write mode (`E0`), reads do not advance. `EE` restores the column saved by `E0`.
- **Bus holder.** A data read returns the byte latched by the previous read and then latches
  the current address. So the first read after an address change or a write is a dummy read.
  - The OS relies on this: its pixel routines (e.g. `$0042070A` in the 2012 OS) do
    `tst.b (a0)` (dummy), `move.b (a0),d6` (real), then write.
  - neo-re and asneo-emu return the RAM byte at once instead. That gives the same result only
    because the OS reads in RMW mode.
- Commands:

| Command | Effect |
|---|---|
| `AE`/`AF` | display off/on |
| `40..7F` | display start line |
| `B0..B8` | page |
| `10..1F`, `00..0F` | column high/low nibble |
| `A0`/`A1` | ADC (segment direction) |
| `A2`/`A3` | bias 1/9 or 1/7 |
| `A4`/`A5` | all points on |
| `A6`/`A7` | normal/reverse |
| `C0..C7`/`C8..CF` | COM direction |
| `20..27` | V0 resistor ratio |
| `28..2F` | power control |
| `81 n` | electronic volume (contrast 0..63) |
| `AC`/`AD m` | static indicator |
| `F8 n` | booster ratio |
| `E0`/`EE` | read-modify-write |
| `E2` | reset |
| `E3` | NOP |

  - The second byte of a two-byte command is taken from the command port and is not executed
    as a command.
  - Power, bias, booster, resistor ratio and volume are only stored. The frontends and the
    PNGs shade the pixels by the left controller's volume (`Lcd::darkGray`/`lightGray`): the
    OS sets 43 at boot (dark `$20`, light `$C8`, the colours of the test screenshots); each
    step up darkens the dark pixels by 4 grey levels and, above 43, the light ones by 3.
  - When the Neo switches off, both controllers get `AE` (display off); they keep their
    settings, as the OS's warm start after power-on only switches the display on again.
  - Power control does not blank the display, because the Neo's right controller gets `28`
    (all off) and is powered from the left one.
- Pixel output:
  - The start line scrolls rows 0..63; COMS is fixed.
  - With ADC reverse, segment n shows column 131 − n.
  - With COM reverse, row y shows line 63 − y (before scrolling).
  - Reverse inverts the result, all-points-on makes every pixel dark, and display off makes
    every pixel light.
- Status read:
  - BUSY is always 0
  - ADC = 1 when reversed
  - ON/OFF = 1 when off
  - RESET is always 0
- `reset()` is the /RES pin state; `E2` resets only items 11..19 of the datasheet list.
  RAM is never cleared.

## Not modelled

- Timing and busy time.
- The serial interface.
- Power save (display off + all points on).
- The real contrast curve (the shading above is a plausible straight line).
- The static indicator pin.
