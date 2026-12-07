# matneo

Emulator for the AlphaSmart Neo (and Neo 2). It runs the original firmware
(the OS from NEO Manager 3.9 with the applets from your own device) and shows
the LCD pixel by pixel, with USB and infrared emulated. It also has an SDK and
our own applets: a text editor with Swedish and US layouts, and an IR
terminal. Status and open items: [docs/roadmap.md](docs/roadmap.md#status-december-2026)
and [TODO.md](TODO.md).

Try online: https://mls-m5.github.io/matneo/

Copyright Mattias Lasersköld. Licensed under the GNU General Public License, version 3 or
later ([LICENSE](LICENSE)); third-party parts: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Building

```sh
git submodule update --init test/mls-unit-test
cmake --preset native
cmake --build --preset native
ctest --preset native
```

The programs (`matneo`, `matneo-check`, `matneo-usb`...) and our applets end up in `build/`,
the web site in `build-web/` (`cmake --preset web`); everything else goes to `.tmp/`.
See [docs/building.md](docs/building.md).

Debian/Ubuntu packages (`matneo-usb` for a real Neo, `matneo` for the emulator):
`cmake --build --preset native --target debs`, then `sudo apt install ./build/packages/matneo-usb_*.deb`.
See [docs/packaging.md](docs/packaging.md).

SDL2 is needed for the window (`libsdl2-dev`); `-DMATNEO_BUILD_GUI=OFF` builds without it.
Tests that need the firmware dumps, the 68000 SingleStepTests or the m68k
toolchain are skipped when those are missing. CI (`.github/workflows/ci.yml`)
runs CTest, builds the applets with the Bootlin m68k toolchain and builds the
web site; the applets and the site are its artifacts.

## Running

```sh
build/matneo
```

- The firmware comes from the dump directory (`--dump DIR`).
- RAM and flash are kept in `~/.local/share/matneo/neo.state`.
- The first start asks the lithium-battery question: press Y, then Enter.
- The PC keyboard is the Neo's keyboard. Ctrl+Shift+R resets, Ctrl+Shift+S takes a
  screenshot, Ctrl+Shift+F toggles fullscreen, and Ctrl+Shift+Q quits.

Our own applets (matneo Edit and IR Terminal, built with the m68k gcc when it is
found) are installed automatically, into a saved state over the emulated USB cable;
`--applet FILE` adds others.

Details: [docs/frontends.md](docs/frontends.md). Web version (firmware chosen in the
browser, kept in IndexedDB): [docs/web.md](docs/web.md). Files and applets on a real Neo from
Chrome, also on an Android phone: [docs/web-usb.md](docs/web-usb.md).

## Documentation

Start with the [guide](docs/guide.md). All documentation is in [docs/](docs/): the hardware
([hardware.md](docs/hardware.md)), file formats
([file-formats.md](docs/file-formats.md)), the CPU core ([cpu.md](docs/cpu.md)),
writing applets ([applet-sdk.md](docs/applet-sdk.md), [editor.md](docs/editor.md)),
infrared ([infrared.md](docs/infrared.md)), USB file transfer
([usb-transfer.md](docs/usb-transfer.md)), writing Swedish ([swedish.md](docs/swedish.md)), our applets on the real Neo
([real-neo.md](docs/real-neo.md)), IR hardware and TV remotes ([ir-hardware.md](docs/ir-hardware.md)),
how the stock applets run ([compatibility.md](docs/compatibility.md))
and the roadmap. Working on the code:
[AGENTS.md](AGENTS.md).
