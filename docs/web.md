# Web version

The same frontend as the desktop program (`src/desktop_main.cpp`, SDL2), compiled with
Emscripten, inside a page that looks like the device: `web/index.html`, `web/style.css`,
`web/app.js`, the on-screen keyboard `web/keyboard.js` and `web/infrared.js`.

## The page

- **The device:** the LCD (SDL draws the 264×65 picture into `#canvas` at 1:1, CSS scales it
  with `image-rendering: pixelated`, plus an optional pixel grid), the on/off key, a power LED
  and the on-screen keyboard below.
- **The top bar:** power, USB, printer and IR state, and the emulation speed (emulated CPU
  cycles per second against 33.16 MHz), from `matneo_status()` four times a second.
- **The side panel** (below the device on narrow screens) has five tabs:
  - *Device:* power, reset, screenshot, fullscreen (of the device element), save now.
  - *Ports:* the USB cable, export all files, import a text file into AlphaWord file 1–8,
    the virtual printer, and infrared between tabs.
  - *Applets:* our own applets (`site/applets/applets.json`) with Install / Reinstall, any
    `.os3kapp` from disk, and the list of applets in the Neo's flash (`matneo_applets()`).
    An installed applet is replaced (removed by its ID first).
  - *Output:* what the Neo sends (Send text), exports, print jobs and screenshots, newest
    first, with Copy and Download. A badge counts new items.
  - *Settings:* key cap labels (US or Swedish), on-screen keyboard on or off, screen style
    (grey-green, paper white, night), pixel grid, download or restore the state file,
    forget firmware and state (asks twice).
- The settings are kept in `localStorage` (`matneo-settings`), per browser.
- USB jobs run inside one call (one NEO Manager session): the page shows a busy overlay over
  the LCD first and lets the browser paint it.
- Dropping a `.os3kapp` on the running page installs it; dropping a `.txt` imports it into the
  file chosen under Ports.
- Light and dark follow the system setting.
- While the OS does not take keys yet (after the page loads a saved state, after Reset and
  after a USB job; `matneo_status().ready` is false), a light "Starting…" layer covers the
  LCD. See [frontends.md](frontends.md) ("Ready for keys").
- Under Ports, the USB cable row says to wait about 3 s after plugging in before pressing
  Send: the Neo ignores Send until then (see [usb.md](usb.md)).
- "Real Neo →" in the top bar opens `usb.html`: files and applets on a real Neo over WebUSB
  ([web-usb.md](web-usb.md)).

## Building and running locally

```sh
source /pis/tools/emsdk/env.sh        # emsdk 3.1.74, SDL2 port
cmake --preset web                    # CMake's files and objects in .tmp/build-web
cmake --build --preset web
cd build-web && python3 -m http.server 8000
# open http://localhost:8000/
```

`build-web/` holds only the site: `index.html`, `style.css`, `app.js`, `keyboard.js`,
`infrared.js`, `matneo.js`, `matneo.wasm` and `applets/`. Copy the folder to any static web
server as it is; the page needs no special headers. `emcmake cmake -S . -B .tmp/build-web`
does the same as the preset ([building.md](building.md)).

## GitHub Pages

`.github/workflows/ci.yml` publishes `build-web/` on GitHub Pages after every push to
`main`, once the native, applets and web jobs pass. The `web` job builds the site with
emsdk 3.1.74 and the Bootlin m68k toolchain (so `applets/` holds our applets), and uploads it
as the Pages artifact; the `pages` job deploys it.

One-time setup in the repository: **Settings → Pages → Build and deployment → Source:
GitHub Actions**. The site is then at `https://<user>.github.io/<repo>/`. Pages serves
https, so the WebUSB page (`usb.html`) works there too ([web-usb.md](web-usb.md)).

## Our own applets on the site

When the m68k gcc is found (`MATNEO_APPLET_SDK`, see [applet-sdk.md](applet-sdk.md)), the web
build also builds our SmartApplets. The cross gcc is a host program, and the Emscripten
toolchain file searches programs on the host (`CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER`).
Before, the applets were left out only because the SDK was inside `if(NOT EMSCRIPTEN)`.

- `build-web/applets/` gets `editor.os3kapp`, `irterm.os3kapp`, `hello.os3kapp` and
  `bounce.os3kapp` (target `shipped_applets`; the native build puts the same files in `build/applets/`).
- `build-web/applets/applets.json` lists them in that order. Name, ID, version and
  description come from each image's header; `tools/applet_index.py` copies the images and
  writes the list:

  ```json
  [{"file": "editor.os3kapp", "name": "matneo Edit", "id": "FF71", "version": "0.1",
    "description": "Text editor with US and Swedish layouts"}]
  ```

- Without the m68k gcc (as in CI's web job) the site has no `applets/` directory.
- These are our own applets, so the site may ship them. The firmware and the stock applets
  are never shipped.

## The firmware is never bundled

- On the first visit the page asks for the files: a file picker, or drop them anywhere on
  the page.
  - `smallos3kneorom.os3kos` and `os3kneorom.os3kos` from NEO Manager are required.
  - Any `.os3kapp` applets are optional: AlphaWord Plus, fonts and so on.
- `app.js` sorts the files **by content**:
  - an applet header (`C0FFEEAD`, ID ≠ 0) is an applet
  - "OS 3KNeo Small ROM" at `0x400` is the Small ROM
  - "System 3 Neo" at offset 6 is the OS package
  - Other files, such as a `romdump.os3kos` read from a device, are not used.
- A file the browser cannot read is named on the status line ("Could not read …").
- The files are written to `/neo/firmware` in an IDBFS mount (the browser's IndexedDB) and
  are never uploaded anywhere.
- On later visits they are loaded from IndexedDB and the emulator starts at once.
- The page calls `main` with `--firmware /neo/firmware`. The same option exists natively:
  `matneo --firmware DIR` takes a flat directory with these files.
- Applet order: AlphaWord (`$A000`) first, the rest by file name.

## State

- RAM and flash are kept in `/neo/neo.state`, also in IndexedDB, with the same format and
  rules as the desktop:
  - saved 1.5 s after the last key (at most every 2 s), and every 10 s when something
    changed
  - saved as soon as the page may go away: hidden, frozen or closed (`visibilitychange`,
    `freeze`, `pagehide` and `beforeunload` call the exported `matneo_save`)
  - writing IndexedDB is asynchronous, and a save on `pagehide` does not finish before a
    reload. What reached IndexedDB is what comes back: everything up to 1.5 s after the last
    key, and at most the last 10 s of anything else
  - a save costs about 20 ms in `matneo_save` (the state file into the in-memory file
    system) plus about 16–30 ms in `FS.syncfs` (measured by `web_page` in headless Chrome).
    It happens once typing pauses, not while keys come
  - saved on Ctrl+Shift+Q
- Every save is followed by `FS.syncfs(false)`.
- "Forget firmware and state" deletes the IndexedDB database `/neo` and reloads the page.

## Keyboard and host keys

- Keys go to the Neo as on the desktop: SDL scancodes = HID usages, i.e. key positions,
  whatever the PC's layout.
- While the emulator runs, `app.js` calls `preventDefault()` on every keydown outside the
  page's buttons, so F1–F12, Tab, Backspace, the arrows and Ctrl+Shift+R do not trigger the
  browser.
  - Browsers do not let a page block a few shortcuts, such as Ctrl+W, Ctrl+T and Ctrl+N.
    Those keys cannot reach the Neo.

| Keys | Action on the web |
|---|---|
| Ctrl+Shift+R | reset |
| Ctrl+Shift+P | the on/off key |
| Ctrl+Shift+S | screenshot, downloaded as PNG and shown under Output |
| Ctrl+Shift+F | fullscreen |
| Ctrl+Shift+Q | save (a page cannot quit) |
| Ctrl+Shift+U | plug the USB cable in or out; the Neo's Send text appears under Output |
| Ctrl+Shift+E | export all files over USB as **one** text, `matneo-export-*.txt`, with a header line per file, under Output |
| Ctrl+Shift+L | plug the virtual printer in or out |

- Import is a button under Ports (browsers keep Ctrl+Shift+I for their developer tools).
- The export blocks the page for about a second: it is one NEO Manager session, run inside a
  single frame.
- Every key is held at least 50 ms of emulated time (`neoKey` in `desktop_main.cpp`): a press
  and release within one frame (a quick tap, a test driver) would otherwise never be seen by
  the OS's keyboard scan.

## On-screen keyboard (`web/keyboard.js`)

A Neo 2 keyboard made of DOM buttons, for touch screens and for the Neo's own keys. It does
not depend on the emulator; `web/keyboard-demo.html` shows it alone (not deployed).

```js
document.head.appendChild(Object.assign(document.createElement('style'), { textContent: NeoKeyboard.css }));
const kb = NeoKeyboard.create(container, { onKey(usage, down) { /* send to the Neo */ } });
kb.setPressed(NeoKeyboard.usageForCode(event.code), true);   // on a physical keydown
kb.setLayout('sv');                                          // or 'us' (default)
```

- **Rows:**
  - The top row has Esc, File 1–8 (F1–F8 in small type), Print (F9), Spell Check (F10),
    Find (F11), Clear File (F12), Home, End, Applets and Send.
  - Then come the usual rows, with both UK keys: `\` (usage `$31`) above Enter and the ISO
    key (`$64`) right of the left Shift.
  - The bottom row has Ctrl, Option, Command, space, Delete (`$4C`) and the arrows.
  - Every key sends the HID usage of `src/keymap.cpp` (Applets `$48`, Send `$49`). The on/off
    key is not in the matrix, so it is not on the keyboard.
- **Pointer events:**
  - `pointerdown` calls `onKey(usage, true)`; `pointerup`, `pointercancel` and leaving the
    key call `onKey(usage, false)`.
  - `pointerdown` calls `preventDefault()`, and the keys have `tabindex=-1`, so the focus
    stays where it was.
- **Sticky modifiers:**
  - A click on Shift, Ctrl, Option or Command latches it (drawn with the accent outline).
  - A second click releases it.
  - Otherwise it is released right after the next other key is released.
- **Methods:**
  - `setPressed(usage, down)` only highlights a key; the PC's right Ctrl, Alt and GUI light
    up the Neo's single key.
  - `setLayout('sv')` puts the Swedish PC legends on the same positions (Å Ö Ä right of P and
    L, `+ ´ § < -`...), as in `applets/editor/keyboard_layout.c`.
  - `releaseAll()` releases everything (call it on `blur`), and `destroy()` removes the
    keyboard.
- **Style:**
  - The page injects the string `NeoKeyboard.css`. Every class starts with `nk-`, and there
    are no global rules.
  - The pressed colour is `var(--accent, #6fb3ff)`.
  - The rows are CSS grids in `fr` units, and the font size follows the container width
    (container query units), down to about 360 px.
- **Checking:** `node --check web/keyboard.js`; the `web_page` test taps a key.

## Infrared between tabs

Two tabs or windows of the page (same origin) can beam to each other, for example with
Beamer or IR Terminal, as two Neos facing each other ([infrared.md](infrared.md#two-browser-tabs-webinfraredjs)).
The page loads `web/infrared.js` (copied to `build-web/`) and uses its API:

```js
MatneoInfrared.start(Module);      // once the module is ready
MatneoInfrared.setEnabled(true);   // IR on in this tab; false turns it off
MatneoInfrared.enabled;            // current state
MatneoInfrared.onActivity(({direction, count}) => ...);  // 'send' or 'receive', bytes
```

- C++ hands each byte UART 2 sends, with the UART's baud rate and IrDA flag, to
  `window.matneoInfrared`.
- `infrared.js` sends the bytes of a burst as one message on `BroadcastChannel('matneo-ir')`
  and ignores its own.
- Received bytes go to the export `matneo_ir_receive(byte, baud, irda)`. The App queues them
  in an `IrReceiver` and feeds them into UART 2 at their baud rate. Bytes are lost when the
  receiver is off or the baud rates differ, as on a real Neo.
- `matneo_ir_enable(on)` (called by `setEnabled`) switches the C++ side.
  - While IR is on, `runFor` runs in 1 ms slices, as native `--ir-socket` does.
  - While IR is off, nothing is sent and received bytes are dropped.
- `matneo_status()` reports `ir`, `irReceived` and `irLost`.
- Limits:
  - Browsers slow down timers and requestAnimationFrame in background tabs. Put the two
    tabs side by side in two windows so both keep running in real time.
  - Every tab with IR on receives, so open only the two that should talk.
  - Each tab is its own Neo (Web Locks `matneo-neo-1` ... `-8`): the first tab uses
    `/neo/neo.state`; a tab opened while it runs is "Neo 2" (a pill in the top bar). It copies
    the firmware into memory, unmounts `/neo` (IDBFS writes a whole mount back, so it would
    overwrite Neo 1's state) and keeps its own state in the IndexedDB database `/neo-2`.
    "Forget firmware and state" deletes all of them.

## Raw USB bridge (testing the WebUSB page)

The page for a real Neo over WebUSB is tested against the emulated Neo. A fake
`navigator.usb` (`test/web/fake_webusb.js`) in that page's tab forwards every device call
over `BroadcastChannel('matneo-usb-bridge')` to a tab that runs the emulator. That tab
answers through these exports (`src/desktop_main.cpp`, web build only):

| Export | What it does |
|---|---|
| `matneo_usb_bridge_plug()` | Plugs the cable in and enumerates as a PC would. Returns the product ID (`0xBD04` keyboard mode, `0xBD01` direct mode), or 0. After the switch to direct mode it instead waits for the Neo to leave the bus and come back. |
| `matneo_usb_bridge_info()` | JSON: `vendor`, `product`, `interfaceClass`, `endpoints` (`address`, `attributes`, `maxPacket`). |
| `matneo_usb_bridge_control(requestType, request, value, index, ptr, len)` | A control transfer: OUT sends `len` bytes from `ptr`; IN writes up to `len` bytes there. Returns the byte count or -1 (STALL, timeout). The HID SET_REPORT with data `E4` (the last of `E0`..`E4`) marks the switch to direct mode. |
| `matneo_usb_bridge_out(ptr, len)` | Bulk OUT in max-size packets. Returns `len` or -1. |
| `matneo_usb_bridge_in(ptr, maxLen, timeoutMs)` | Bulk IN: packets until a short one or `maxLen` bytes. Returns the count, or -1 when nothing came within `timeoutMs` of emulated time. |
| `matneo_usb_bridge_unplug()` | Pulls the cable and ends the bridge. |

- Each call runs the emulated Neo through `UsbHost` (`usbAdvance`) until the transfer is
  done, so it blocks the emulator tab for that long.
- Between calls the frame loop runs in 1 ms slices and sends a start-of-frame every
  millisecond, so the bus stays alive while the page thinks.
- `matneo_status().usb` is `"bridge"` while it is active. `_malloc`, `_free` and `HEAPU8`
  are exported for the buffers.
- The fake device behaves like a real one:
  - `requestDevice` plugs in and enumerates.
  - After `E4` the old device fires `disconnect` and the direct-mode device fires
    `connect`; `getDevices()` and a second `requestDevice()` return the new device.
  - `transferIn` waits until data comes, as a real transfer does. It polls the bridge in
    250 ms steps of emulated time.
  - `controlTransferOut` uses `requestType`/`recipient` as WebUSB does. `class` + `device`
    is `0x20`.
- Timing that matters on a real Neo too: right after enumeration the OS is about 3 s in its
  keyboard start-up. Direct mode entered in that window is dropped again when it ends. Wait
  about 4 s after the BD04 device appears before the SET_REPORTs, as NEO Manager users always
  do (`usb::keyboardSettleSeconds` in `src/usb_neo_transport.h`; [usb.md](usb.md)).
- `web_usb_bridge` (ctest, same conditions as `web_page`, `test/web/usb_bridge_test.mjs`)
  checks the bridge without the WebUSB page:
  - It boots the emulator tab and opens a second tab with the fake.
  - It expects BD04, then `disconnect`/`connect` with BD01.
  - On the bulk endpoints it sends `?\xFF\0reset` and `?Swtch\0\0` and expects the
    answer `Switched`.
- `web_usb_page` runs the WebUSB page itself through the bridge ([web-usb.md](web-usb.md#test)).

## How the C++ side differs (`__EMSCRIPTEN__`)

- `main()` creates the `App` once and hands `App::frame()` to `emscripten_set_main_loop_arg`
  (requestAnimationFrame). The native loop is not used.
- The default state path is `/neo/neo.state`.
- `save()` ends with `FS.syncfs(false)`. Screenshots, Send text, exports and print jobs are
  written to the in-memory file system and handed to `matneoFile(name, type, kind)` in
  `app.js`, which shows them under Output.
- There is no border around the LCD picture; the page draws the bezel.
- Exports for the page: `matneo_key(usage, down)`, `matneo_command(letter)` (the Ctrl+Shift
  letter), `matneo_import(file, path)`, `matneo_install(path)`, `matneo_status()` and
  `matneo_applets()` (JSON strings), `matneo_save()`, and the IR functions (above).
- Exceptions use `-fwasm-exceptions`. The firmware loader reports bad files by throwing.

## Test

- `ctest --preset web` runs `wasm_boot_alphaword` when Node is installed.
  - It uses `matneo-check-node.js`: `matneo-check` built from the same WebAssembly core,
    with NODERAWFS.
  - It boots the real firmware (from `MATNEO_DUMP_DIR`), answers the battery question and
    types into AlphaWord.
  - The LCD must match `test/expected/boot-alphaword.png`, the same picture as the native test.
  - It is skipped (77) without the dumps.
- `web_page` tests the page itself in headless Chrome (`test/web/page_test.mjs`, with
  puppeteer-core, about 60 s):
  - **When it runs:** it is only added when `MATNEO_CHROME` is set when CMake configures,
    and the dumps exist.
    - Run `source /pis/tools/chrome/env.sh` first. It also sets `FONTCONFIG_FILE`; without
      it, headless Chrome crashes on the first text.
  - **Set-up:**
    - It serves `build-web` from a small Node HTTP server on a free local port, in a fresh
      browser profile, so IndexedDB starts empty.
    - It uploads the firmware and applets through `#firmware-files` (the same files as
      `FlashImage::fromBackup`).
  - **One session runs these steps.** Each step that fails saves
    `page-test-<step>.png`, and the remaining steps still run:
    - *boot:* answers Y and Enter, then types `hej`.
    - *onscreen-key:* a 150 ms tap on the on-screen A must reach `Module._matneo_key`.
    - *send:* turns on the USB cable switch and presses the on-screen Send key. The text
      must appear under Output, and the Output badge must count it.
    - *print:* turns on the printer switch and presses the on-screen Print (F9). The job
      must appear under Output.
    - *import:* imports a UTF-8 file with å ä ö into File 2 under Ports, then presses F2.
    - *state:* downloads the state (Settings), types `zzz`, then restores the downloaded
      file. After the reload, an export must have File 1, the imported File 2, and no `zzz`.
    - *reload:* types `rl`. Within 2.5 s the typing save must have called `FS.syncfs`. It
      also logs what a save costs.
    - *phone:* reloads at 390×844 with touch, without *Save now*. Taps on the on-screen O and
      K must type `ok`. An export must have `ok` and the `rl` typed before the reload, and
      the page must not be wider than the screen.
    - *applets:* installs matneo Edit under Applets. It must be marked installed and listed
      under "On the Neo", and "Starting…" must cover the LCD while the OS initialises
      again. It is then opened from the Applets menu, and its status line must be on the
      LCD.
    - *fullscreen:* the Fullscreen button makes `#device` the fullscreen element.
  - **Fails** also on a page error, a `console.error` or a failed request.
  - **Output:** `.tmp/build-web/page-test.png` (the page, as a phone at the end),
    `page-test-lcd.png`, `page-test-file2.png`, `page-test-phone.png` and
    `page-test-editor.png`.
  - **Run it by hand:** `node test/web/page_test.mjs build-web DUMP_DIR OUT_DIR`.
    - `MATNEO_PAGE_STEPS=send,print` runs only those steps (boot always runs).
    - `MATNEO_PAGE_TEST_VERBOSE=1` shows Chrome's own output.
  - **Timing:**
    - Steps follow the Neo's clock (`matneo_status().seconds`), so a slow machine only makes
      the test slower.
    - Physical keys are held 150 ms.
  - **What the Neo does that the test waits for** (the same natively, in the shared C++):
    - After the host has enumerated it in keyboard mode, the Neo ignores Send for about 3 s.
    - Every USB job (export, import, install) ends with a restart. AlphaWord first shows its
      version screen, and after an applet install the whole OS initialises again first.
    - Loading a state is a warm start as well.
    - After either, keys typed before the OS is back are lost. The test waits for
      `matneo_status().ready`.
- `app.js` and `keyboard.js` are checked with `node --check`.
- `web_infrared` (native and web ctest, needs Node) runs `web/infrared.js` in three Node VM
  contexts with a fake module and checks delivery between them.
- `web_page_infrared` beams between two tabs of the page (`test/web/infrared_page_test.mjs`).
  It is added and skipped under the same conditions as `web_page`.
  - Both tabs are opened on the setup screen first and the files are uploaded to both at
    once, so neither boots from the other's saved state.
  - Both turn on the Infrared switch under Ports.
  - Then it runs the steps of the native `ir_beam`, by each Neo's own clock:
    - A types `hello beam` and sends File 1 with Beamer.
    - B receives it into File 1 and opens it in AlphaWord.
    - The page sorts applets by file name, so Beamer is the second menu entry.
  - It checks that both sides counted received bytes (`irReceived`; IrLAP talks both ways)
    and that `hello beam` is in B's WebAssembly memory (B never typed it).
  - It saves `.tmp/build-web/infrared-a.png` and `infrared-b.png` (the LCDs).
  - `MATNEO_PAGE_TEST_STEPS=1` also saves the LCD after every key (`steps-a-NN.png`,
    `steps-b-NN.png`).
  - The browser runs with background throttling turned off, so both tabs run in real time.
- `test/web/page_helpers.mjs` has the shared parts for new page tests: requirements
  (exit 77), the HTTP server, the browser launch, opening and starting a page, and keys by
  HID usage on the Neo's clock.
