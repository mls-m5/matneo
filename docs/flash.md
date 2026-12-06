# Flash (`src/flash.*`)

`Flash` is the Neo's NOR flash, modelled on the **ST M29W320EB** (32 Mbit = 4 MiB, x16, bottom
boot) with the AMD/ST command set. Source: ST M29W320ET/EB datasheet Rev 9
(`/pis/tools/docs/M29W320EB.txt`).

The machine maps it at `$400000` (CSA). Offsets are byte offsets into the chip.

## Interface

| Call | Meaning |
|---|---|
| `read16(offset)` | big-endian word (array, ID or CFI data, depending on the mode) |
| `read8(offset)` | even offset = D15..8, odd offset = D7..0 |
| `write16(offset, v)` | a 68000 word write |
| `write8(offset, v)` | a 68000 byte write: the byte is on both halves of the data bus |
| `data()`, `load(offset, image)`, `eraseAll()` | raw contents, no flash semantics |
| `dirty()` / `clearDirty()` | set by program and erase, so the frontend knows when to save |
| `reset()` | back to read array (RESET pin) |

- Commands are decoded from word address bits A10..A0 and data bits DQ7..DQ0, like the chip.
  So the firmware's byte writes work: `$AA` → `$AAA` is word `$555`, `$55` → `$555` is word `$2AA`.
- A byte program changes only the addressed byte lane. A word program changes both.

## Commands

| Sequence | Effect |
|---|---|
| `F0` (any mode except a pending program cycle; also `AA 55 F0`) | read array |
| `AA 55 90` | autoselect: word 0 = `$0020` (ST), word 1 = `$2257` (M29W320EB), word 2 = 0 (block not protected); selected by A1..A0 |
| `98` at word `$55` (byte `$AA`) | CFI query (from read array or autoselect) |
| `AA 55 A0`, then address/data | word program: can only clear bits (old AND new) |
| `AA 55 80 AA 55 10` | chip erase |
| `AA 55 80 AA 55`, then `30` at any address in the block | block erase |
| `AA 55 20` | unlock bypass: `A0` + data programs; `90 00` leaves |
| `B0` / `30` in read array | erase suspend/resume: ignored |
| anything else | ignored in read array; aborts a started unlock sequence |

- Program and erase **finish at once**. Every read afterwards returns array data, so DQ7 data
  polling sees the true data and DQ6 never toggles: status polling always finds "done".
  - The OS polls `cmpi.b #$FF,(a1)` after a block erase (`$00413046`).
  - It polls `cmp.w` after each programmed word (`$00412E84`).
- Not modelled:
  - DQ5 time-out on a failed program; the AND result is simply stored
  - block protection
  - the extended (security) block, command `88`
  - double word program, command `50`
  - x8 mode
  - timing

## Block layout

- 8 blocks of 8 KiB at `0x000000..0x00FFFF`, then 63 blocks of 64 KiB up to `0x3FFFFF`
  (datasheet table 26: region 1 is word addresses `0..7FFF`).
- In the Neo, the Small ROM occupies the first boot blocks (`$400000..$40581A`).

## CFI table

- Implements datasheet tables 24–27: QRY, command set 2 (AMD), system interface values,
  geometry, and the "PRI" 1.1 extended table (bottom boot).
- The security code area (`$61..$64`) reads 0.
- Each value is on DQ7..DQ0 with DQ15..8 = 0. A byte read at the odd address
  (`$400021` = word `$10`) gets the value.

What the Neo OS reads (2012 OS, routines `$00412DCE` and `$00412EB6`, copied to RAM before they run):

1. It clears the CSA read-only bit (`$FFFFF110` bit 15).
2. It writes `$98` to byte `$4000AA` and checks "QRY" at `$400021/23/25`.
3. It reads the command set at `$400027/29` (accepts 2 or 4) and writes `$FF` to `$400029`.
   A CFI-mode chip ignores that write.
4. It reads the size at `$40004F` and the region table at `$400059`, `$40005B + 8i`.
5. It writes `F0`, then reads the IDs as a long word at `$400000` after `AA 55 90`.
6. It erases with `F0`, `AA 55 80 AA 55`, `30` at the block, and programs with `AA 55 A0`
   plus a word write.
7. At the end it writes `90 00`. Outside unlock bypass this is ignored.
8. It sets the CSA read-only bit again.

If CFI is not answered, the OS computes a far too small applet area and registers no applets
(asneo-emu R8). Tests: `test/flash_test.cpp` replays these sequences.
