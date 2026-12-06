# 68000 CPU core

`src/cpu.h`, `src/cpu.cpp`: the 68000 instruction set as run by the 68EC000
core in the DragonBall VZ (MC68VZ328).

## Design

- **Instruction level.** `Cpu::step()` runs one whole instruction (or takes an
  interrupt) and returns its clock cycles. There is no bus-cycle scheduling and
  no explicit prefetch queue; the CPU reads the opcode and extension words from
  the bus when it needs them.
- **Cycles** are counted as 4 per bus word (opcode and extension words, operand
  reads and writes, stack accesses) plus the internal time of each instruction.
  Because the real 68000 prefetches exactly one word per word it consumes, this
  gives the same totals as the hardware for straight-line code. Jumps, branches
  and exceptions add the refill of the prefetch queue by hand.
- **Bus** through `ICpuBus` (8- and 16-bit reads and writes, interrupt vector
  lookup, the RESET line). Addresses are passed on with all 32 bits; the
  machine decides how to decode them.
- **Address errors** are C++ exceptions inside the core only (`AddressError`,
  thrown by the word accessors and by jumps to odd addresses, caught in
  `step()`); nothing leaves `step()`. A second address error while building the
  frame halts the CPU (`CpuRunState::Halted`).
- **Interrupts**: `setInterruptLevel(level)`; level 7 is edge triggered. The
  vector comes from `ICpuBus::interruptVector()` (autovector by default).

### Address error frame

Matches SingleStepTests (which follow the real chip's prefetch behaviour):

| Field | Value |
|---|---|
| status word | opcode bits 15-5, R/W (0x10, 1 = read), 0x08 for an instruction fetch, function code |
| access address | the full 32-bit faulting address |
| instruction register | the opcode |
| SR | before the exception |
| PC | data access: PC of the next word to fetch - 2 (MOVE to `-(An)`: - 0; MOVE from memory to `(xxx).l`: - 4); jump/branch to an odd target: target - 4 |

Partial register updates at the fault: `(An)+` is incremented for a source
but not for a MOVE destination; MOVEM `(An)+` leaves An + 2; long `-(An)`
accesses in MOVE, ADDX/SUBX and MOVEM fault at An - 2 (low word first) with
An decremented by 2 only. Time: the work done up to the fault plus 50 cycles.

## SingleStepTests

[SingleStepTests/680x0](https://github.com/SingleStepTests/680x0), 68000/v1:
124 files, about 8,000 random tests each, with the full CPU state and RAM
before and after one instruction. Installed at `/pis/tools/680x0-tests`
(CMake cache variable `MATNEO_CPU_TEST_DIR`).

```sh
build/matneo-cputest /pis/tools/680x0-tests/68000/v1            # all files
build/matneo-cputest DIR --only MOVE.l --only DIVS --show 5       # first failures
```

`src/singlestep.cpp` inflates the `.json.gz` (gzip header skipped,
`inflateRaw`), parses the JSON, puts the RAM bytes and the two prefetch words
(at pc and pc + 2) into a sparse 24-bit memory, runs one `step()` and compares
d0-d7, a0-a6, usp, ssp, sr, pc and the RAM listed in `final`. The cycle count
(`length`) is compared separately. The ctest test `cpu_singlestep` runs all
files and fails when one listed in `test/cpu_singlestep_expected.txt` is not at
100 % on state; it is skipped when the directory is missing. A full run takes
about 8 seconds.

### Results

| | |
|---|---|
| tests | 1,000,060 |
| state | 1,000,057 pass (122 of 124 files at 100 %) |
| cycles | 100 % (124 of 124 files) |

The three failing tests look like errors in the test data:

- `ASL.b` "e502 [ASL.b Q, D2] 1583" and "... 1761": all 32 bits of D2
  change to unrelated values in a byte shift.
- `DIVU` "80ef [DIVU (d16, A7), D0] 5745": the only divide-by-zero test in
  the file; it pushes the instruction's own address (0xc00) where the next
  instruction (0xc04) is expected. The core keeps the next instruction's
  address. Its flags (N, Z, V, C cleared) are taken over.

### Behaviour taken from the tests

Places where the tests decide something the manual leaves open (the test
generator is Thomas Harte's CLK, see the repository's README):

- ASR with a count above the operand size clears C and X (a count equal to
  the size leaves the sign in C).
- ABCD, SBCD, NBCD: the undocumented V and N flags follow Flamewing's
  "68000 undocumented behaviour" formulas.
- ADDQ/SUBQ.l to An takes 6 cycles (.w 8).
- DIVU/DIVS times follow Jorge Cwik's analysis of the division microcode;
  DIVS takes the short overflow time for every quotient that does not fit in
  16 signed bits.
- CHK: the upper bound is checked first (38 + ea cycles), then the sign
  (40 + ea); N is the sign of Dn.
- LINK A7 stores the already decremented A7.

## Not covered

- Bus errors (the Neo's DragonBall has no external bus error source the
  firmware relies on), trace timing details, STOP/RESET timing beyond the
  tests, and interrupt acknowledge timing (44 cycles, not checked by the tests).
- 68010+ instructions are illegal, as on the 68000.

## Disassembler

`src/disassembler.h`: `disassemble(read16, address)` or
`disassemble(bytes, address)` returns mnemonic, operands and length in the
syntax capstone prints (`move.w #$2700, sr`, `movem.l d2-d7/a2, -(a7)`,
`$1000(pc)` with the target address, branches with the target). Only 68000
encodings are decoded; anything else is `dc.w $xxxx` (2 bytes). The command
line tool:

```sh
build/matneo-dis FILE BASE [START] [COUNT]     # e.g. an .os3kos at 0x410000
```

`tools/compare_disassembly.py [FILE [BASE]]` sweeps a file with matneo-dis and
disassembles every instruction address with capstone 5 (68000 mode). On the
2012 OS image (`os3kneorom.os3kos` at `$410000`, 147,631 sweep positions,
code and data together) the two agree on 147,164 of the 147,281 positions
where capstone stays within the 68000 (99.92 %). The rest are capstone
mistakes for the 68000, which matneo-dis handles as the 68000 does:

- capstone decodes 68020 forms in 68000 mode: index words with bit 8 set
  (memory indirect and full format), scale factors, bit fields (350 cases,
  counted apart by the script);
- `btst Dn, #imm` with a 32-bit immediate (the 68000 reads one word);
- `bra.b`/`bcc.b` with displacement `$ff` as `dc.w` (68020 `bra.l`);
- `roxr.b Dx, Dy` (register count) as `roxr.l #n`;
- static bit operations on Dn are `.l` (capstone `.b`), dynamic bit
  operations on memory `.b`; the script ignores bit operation sizes.
