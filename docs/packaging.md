# Debian packages

Two `.deb` packages, made with CPack (`cmake/packaging.cmake`, files in `packaging/`):

| Package | Contents |
|---|---|
| `matneo-usb` | `/usr/bin/matneo-usb`, the udev rule `/usr/lib/udev/rules.d/50-alphasmart.rules`, our applets in `/usr/share/matneo/applets/` (matneo Edit, IR Terminal, Hello, Bounce, `applets.json`), the man page `matneo-usb(1)` |
| `matneo` | `/usr/bin/matneo`, `matneo-check`, `matneo-dis`, a menu entry (`matneo.desktop`) with an icon, the man page `matneo(1)`. It recommends `matneo-usb`, which ships the applets the emulator installs. |

The Neo's firmware is never packaged.

## Building

```sh
source /pis/tools/cmake/env.sh   # only in the agents' container
cmake --preset native
cmake --build --preset native --target debs
```

- The packages end up in `build/packages/`, for example
  `build/packages/matneo-usb_0.1.0+git143.e79ef1b_amd64.deb`. CPack's work files stay in
  `.tmp/build/packages/`.
- The version is `project(VERSION)` in `CMakeLists.txt` plus the commit count and hash. They
  are read when CMake configures, so configure again after new commits.
- The applets are only in the package when the m68k gcc was found
  ([applet-sdk.md](applet-sdk.md)).
- `Depends` come from `dpkg-shlibdeps` when both it and `file` are installed.
  - Otherwise they are fixed, from the symbol versions the programs use: `libc6 (>= 2.34)`,
    `libstdc++6 (>= 11)` (GLIBCXX_3.4.29), `libgcc-s1`, and for `matneo` also
    `libsdl2-2.0-0 (>= 2.0.12)`.
  - Built on Debian 12 or Ubuntu 22.04 or newer, the packages install there and on later
    releases.

## Installing

```sh
sudo apt install ./build/packages/matneo-usb_*.deb        # the tool for a real Neo
sudo apt install ./build/packages/matneo_*.deb            # the emulator
```

- `matneo-usb`'s `postinst` runs `udevadm control --reload` and `udevadm trigger` for vendor
  `081E`, ignoring failures (containers). Unplug the Neo and plug it in again; then
  `matneo-usb info` works without sudo.
- The rule is the same as the one `tools/install_udev_rule.sh` writes to `/etc/udev/rules.d`
  (ctest `packaging_udev_rule` checks this). Remove that copy if you used the script:
  `sudo rm /etc/udev/rules.d/50-alphasmart.rules`.
- `man matneo-usb` lists the commands ([usb-transfer.md](usb-transfer.md) has the details).

## The emulator, installed

The paths built into the programs are build paths (`MATNEO_DUMP_DIR`, the applets in the
binary directory). An installed `matneo` falls back to these:

- **Firmware:** if the compiled-in dump directory does not exist and no `--firmware` or
  `--dump` is given, matneo uses `~/.local/share/matneo/firmware` (or
  `$XDG_DATA_HOME/matneo/firmware`) as a `--firmware` directory.
  - Copy into it `smallos3kneorom.os3kos`, `os3kneorom.os3kos` and the `.os3kapp` applets,
    at least AlphaWord Plus, from NEO Manager or your own backup.
  - Without them matneo says so, names the folder and mentions `--firmware DIR`. It also
    shows the message in a window, because the menu entry has no terminal. It exits with
    code 77.
- **Our applets:** when the build's `editor.os3kapp` and `irterm.os3kapp` are missing,
  matneo takes them from `BIN/../share/matneo/applets/`, that is
  `/usr/share/matneo/applets/` (found through `/proc/self/exe`). When they are not there
  either, it starts without them.
- **State:** `~/.local/share/matneo/neo.state`, as before.

`matneo-check` keeps its build-path default for `--dump`; it is a developer tool.

## Checked

In the agents' container, which has no root and no apt:

- `dpkg-deb -I` and `-c` show the contents above. The maintainer scripts have mode 755.
- `dpkg -x` of both packages into a scratch root, then:
  - `matneo-usb` and `matneo-dis` print their usage.
  - A `matneo` built with a missing dump directory starts headless
    (`SDL_VIDEODRIVER=dummy --frames 60`). With the firmware in a scratch
    `~/.local/share/matneo/firmware`, it installed matneo Edit and IR Terminal from the
    unpacked `usr/share/matneo/applets`. Without it, it printed the message above and
    exited with 77.
- Not tried: `apt install`, the udev trigger on a real system, the menu entry, and rendering
  the man pages (no `man`/`groff` here).

## Copyright file

`/usr/share/doc/matneo*/copyright` is `packaging/copyright`, in the Debian machine-readable
format:

- `Files: *` is GPL-3+ (Mattias Lasersköld), pointing to `/usr/share/common-licenses/GPL-3`.
- A stanza for the betawise-derived files is under Expat (MIT), with its text
  ([THIRD_PARTY_NOTICES.md](../THIRD_PARTY_NOTICES.md)).
