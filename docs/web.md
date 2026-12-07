# Web version

The same frontend as the desktop program (`src/desktop_main.cpp`, SDL2), compiled with
Emscripten. The page is plain: `web/index.html` and a small `web/app.js`.

## Building and running locally

```sh
source /pis/tools/emsdk/env.sh        # emsdk 3.1.74, SDL2 port
emcmake cmake -S . -B build-web
cmake --build build-web --parallel
cd build-web/site && python3 -m http.server 8000
# open http://localhost:8000/
```

`build-web/site` holds `index.html`, `app.js`, `matneo.js` and `matneo.wasm`. Any static web
server works; the page needs no special headers.

## Our own applets on the site

When the m68k gcc is found (`MATNEO_APPLET_SDK`, see [applet-sdk.md](applet-sdk.md)), the web
build also builds our SmartApplets. The cross gcc is a host program, and the Emscripten
toolchain file searches programs on the host (`CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER`).
Before, the applets were left out only because the SDK was inside `if(NOT EMSCRIPTEN)`.

- `build-web/site/applets/` gets `editor.os3kapp`, `irterm.os3kapp`, `hello.os3kapp` and
  `bounce.os3kapp` (target `site_applets`).
- `build-web/site/applets/applets.json` lists them in that order. Name, ID, version and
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
  - saved every 10 s when something changed
  - saved as soon as the page may go away: hidden, frozen or closed (`visibilitychange`,
    `freeze`, `pagehide` and `beforeunload` call the exported `matneo_save`)
  - writing IndexedDB is asynchronous: when the browser kills the tab at once, the last
    seconds (at most the 10 s since the last periodic save) can be lost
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
| Ctrl+Shift+S | screenshot, downloaded as PNG |
| Ctrl+Shift+F | fullscreen |
| Ctrl+Shift+Q | save (a page cannot quit) |
| Ctrl+Shift+U | plug the USB cable in or out; the Neo's Send text is downloaded as `matneo-send-*.txt` |
| Ctrl+Shift+E | export all files over USB as **one** download, `matneo-export-*.txt`, with a header line per file |

- Import (Ctrl+Shift+I, `--import-file`) is **native only**: the page has no way yet to choose
  the text files. Besides, browsers keep Ctrl+Shift+I for their developer tools.
- The export blocks the page for about a second: it is one NEO Manager session, run inside a
  single frame.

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
The page loads `web/infrared.js` (copied to `site/`) and uses its API:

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

## How the C++ side differs (`__EMSCRIPTEN__`)

- `main()` creates the `App` once and hands `App::frame()` to `emscripten_set_main_loop_arg`
  (requestAnimationFrame). The native loop is not used.
- The default state path is `/neo/neo.state`.
- `save()` ends with `FS.syncfs(false)`. The screenshot is handed to `matneoDownload` in
  `app.js`.
- Exceptions use `-fwasm-exceptions`. The firmware loader reports bad files by throwing.

## Test

- `ctest --test-dir build-web` runs `wasm_boot_alphaword` when Node is installed.
  - It uses `matneo-check-node.js`: `matneo-check` built from the same WebAssembly core,
    with NODERAWFS.
  - It boots the real firmware (from `MATNEO_DUMP_DIR`), answers the battery question and
    types into AlphaWord.
  - The LCD must match `test/expected/boot-alphaword.png`, the same picture as the native test.
  - It is skipped (77) without the dumps.
- `web_page` tests the page itself in headless Chrome (`test/web/page_test.mjs`, with
  puppeteer-core):
  - It is only added when `MATNEO_CHROME` is set when CMake configures, and the dumps exist.
    Run `source /pis/tools/chrome/env.sh` first; it also sets `FONTCONFIG_FILE`, without
    which headless Chrome crashes on the first text.
  - It serves `build-web/site` from a small Node HTTP server on a free local port, in a
    fresh browser profile, so IndexedDB starts empty.
  - It uploads the firmware and applets through the page's file input, the same files as
    `FlashImage::fromBackup`, and waits until `body[data-state="running"]`.
  - It answers Y and Enter and types `hej`, timed by the Neo's clock (`matneo_status().seconds`)
    so a slow machine only makes it slower. Keys are held for 150 ms: a press and release
    inside one frame is not seen by the Neo.
  - It taps the on-screen A and checks that `Module._matneo_key` got `(4, 1)` and `(4, 0)`.
  - It saves `build-web/page-test.png` (the page) and `build-web/page-test-lcd.png`
    (`#canvas`).
  - It fails when the LCD is one colour, when `matneo_status().power` is not true, or on a page
    error, a `console.error` or a failed request.
  - Run it by hand: `node test/web/page_test.mjs build-web/site DUMP_DIR OUT_DIR`. With
    `MATNEO_PAGE_TEST_VERBOSE=1` it shows Chrome's own output.
- `app.js` and `keyboard.js` are checked with `node --check`.
- `web_infrared` (native and web ctest, needs Node) runs `web/infrared.js` in three Node VM
  contexts with a fake module and checks delivery between them.
