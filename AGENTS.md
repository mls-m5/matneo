# AGENTS.md – working on matneo

matneo is an emulator for the AlphaSmart Neo 2 (a DragonBall VZ / 68000
laptop keyboard with a monochrome LCD). Read this file first, then
[TODO.md](TODO.md) and [docs/roadmap.md](docs/roadmap.md).

## Ground rules

- **Style comes from matnes** (`../matnes`, the owner's NES emulator). Copy its
  structure and naming: C++20, CMake, flat `src/`, one test program per area in
  `test/<area>_test.cpp` using mls-unit-test, docs in `docs/*.md`, tools in
  `tools/`. Classes `PascalCase`, functions and variables `camelCase`, private
  members `_camelCase`, interfaces `IName`, namespace `matneo`. Format with the
  `.clang-format` (LLVM, 4 spaces, 120 columns is fine).
- **The core never depends on SDL, OpenGL or the file system layout.** The
  frontend (`src/desktop_main.cpp`) and later a web frontend (emscripten) sit on
  top of `matneo_core`. Do not use threads, exceptions across the frontend
  boundary or blocking I/O in the core, so the emscripten build stays possible.
- **Documentation is in English** and goes in `docs/`. Keep `README.md` short
  (what it is, build, run, links). Facts about the hardware go in
  `docs/hardware.md` with a source (URL, datasheet page or "found in the dump at
  address X").
- **Every commit builds and passes `ctest`.** Commit after each finished step
  with a message in the matnes style (one line saying what and why; details
  after a blank line if needed). Author: Mattias Lasersköld
  <mattias.l.sk@gmail.com> (already set in the repo's git config).
  Never commit firmware dumps or anything from `alphasmart-neo-backup/`.
- **License:** GPL-3.0-or-later ([LICENSE](LICENSE)). Code taken from elsewhere must have a
  compatible license and goes into [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
- No connections to the local network (192.168.*). Internet for documentation
  and downloads is fine.

## Layout

| Path | Content |
|---|---|
| `src/` | core (`matneo_core`) and the programs' `*_main.cpp` |
| `test/` | `<area>_test.cpp`, mls-unit-test submodule |
| `docs/` | hardware notes, file formats, roadmap, per-area docs |
| `tools/` | scripts (Python 3 standard library only; capstone in `/pis/tools/pylib`) |
| `alphasmart-neo-backup/` | private submodule with the owner's dumps and NEO Manager files |

## Build and test

```sh
source /pis/tools/cmake/env.sh     # cmake is not installed system wide
cmake --preset native              # CMake's files and objects in .tmp/build
cmake --build --preset native -j8   # programs to build/, our applets to build/applets/
ctest --preset native
```

The web build is `source /pis/tools/emsdk/env.sh`, then the same with `--preset web`: the
site goes to `build-web/` (deployable as it is), the rest to `.tmp/build-web`. See
[docs/building.md](docs/building.md).

Shared tools live in `/pis/tools` (only the lead agent writes there; ask it for
new tools): `cmake/`, `pylib/` (capstone 68000 disassembler, pypdf),
`680x0-tests/` (SingleStepTests for the 68000), `m68k/` (Bootlin gcc 14.3 for
the applets; CMake finds `/pis/tools/m68k/bin/m68k-buildroot-linux-uclibc-gcc`
itself), `emsdk/` (web build: `source /pis/tools/emsdk/env.sh`), `cabextract/`
(for the NEO Manager installers), `docs/` (datasheets as PDF and extracted
text: MC68VZ328, ST7565R, M29W320EB, ISP1161A1, ISP1763A) and `ref/`
(betawise, neo-re and neotools. neotools is GPL-3 and betawise MIT, both compatible;
code taken from them needs an entry in THIRD_PARTY_NOTICES.md; neo-re: check its license
first).

Useful while debugging the firmware: `build/matneo-check` (boot headless,
press keys, screenshots, traces, syscall logs; see docs/debugging.md) and
`build/matneo-dis FILE 0x410000 START COUNT` (FILE loaded at the given address, e.g.
`os3kneorom.os3kos`, which runs at 0x410000; addresses in hex with 0x).
`python3 tools/check_links.py` checks the links in the docs.

## Working with several agents

The lead agent (mgfvk) splits the work and sends tasks over the message
network. Rules:

- Only change the files your task names. If you need a change elsewhere (for
  example `CMakeLists.txt` or a shared header), make it minimal and mention it
  in your report, or ask the lead first.
- Every helper agent works in its own git worktree, `.tmp/agentN` on branch
  `agentN`, and the lead merges the branches into `main`. Start each task with
  `git merge main`. The dumps submodule is only checked out in the main tree:
  configure with `cmake --preset native -DMATNEO_DUMP_DIR=/home/mattias/Prog/Projekt/alphasmart-neo/alphasmart-neo-backup`
  to run the firmware tests. Run the full build and `ctest` before every
  commit, and add only your own files (`git add <paths>`).
- When a task is done, send the lead a short report: what changed, the commit
  hash, test results and open questions. Then wait for the next task.
- Write down what you learn about the hardware in `docs/` so that the next
  agent does not have to find it again.
