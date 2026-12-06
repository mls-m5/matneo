# matneo

Emulator for the AlphaSmart Neo 2 in development. It runs the original
firmware (dumped from your own device) and shows the LCD pixel by pixel. The
goal after that is writing our own programs for the Neo: a text editor, other
keyboard layouts and sending data over the infrared port. See
[TODO.md](TODO.md) and [docs/roadmap.md](docs/roadmap.md).

All rights reserved, Mattias Lasersköld. No license has been chosen yet.

## Building

```sh
git submodule update --init test/mls-unit-test
cmake -S . -B build
cmake --build build --parallel
ctest --test-dir build --output-on-failure -j4
```

## Documentation

All documentation is in [docs/](docs/): the hardware
([hardware.md](docs/hardware.md)), file formats
([file-formats.md](docs/file-formats.md)), the CPU core ([cpu.md](docs/cpu.md))
and the roadmap. Working on the code: [AGENTS.md](AGENTS.md).
