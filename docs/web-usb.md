# A real Neo in the browser (WebUSB)

`usb.html` (next to the emulator page in `build-web/`) does NEO Manager's jobs for a **real**
Neo from Chrome or Edge, on a computer or on an Android phone with a USB OTG adapter:

- read every AlphaWord or matneo Edit file as UTF-8 text (copy, download one or all),
- replace a file with a UTF-8 text file (written, then read back and compared),
- list, install (also our own applets from `applets/`) and remove applets.

Text goes through the direct-mode protocol, not as key presses, so the PC's or phone's
keyboard layout does not matter: å, ä and ö arrive as they are.

**Status:** the switch from keyboard to direct mode is refused by Chromium (see below); the rest is untested on a real Neo. The protocol code is the one `matneo-usb` uses and is
tested against the emulated Neo; the WebUSB part is new.

## How it works

- `src/webusb_main.cpp` → `matneo-webusb.js`/`.wasm`: the jobs (`neo_web_info`,
  `neo_web_read_files`, `neo_web_write_file`, `neo_web_check_applet`,
  `neo_web_install_applet`, `neo_web_remove_applet`, `neo_web_restart`). Each returns a JSON
  string, `{"error": "..."}` on failure. They use `NeoProtocol` and `neo_manager.h`, shared
  with `matneo-usb`.
- WebUSB is asynchronous and the protocol code is not, so the transfers are awaited with
  WebAssembly JSPI (`-sJSPI`, `EM_ASYNC_JS`): each job is a promise. JSPI is in Chrome and Edge
  137 and newer; the page says so when it is missing.
- `web/neo-usb.js` is the transport (`Module.neoUsb.send/receive`) and the page:
  - bulk transfers of at most 8 bytes, as neotools does on real Neos;
  - WebUSB cannot cancel a transfer, so an IN transfer that times out is kept and its data
    goes to the next receive.

## Connecting

1. The Neo (on, in AlphaWord) appears as a USB keyboard, `081E:BD04`. **Connect** asks the
   browser for it.
2. The page waits 4 s (the OS ignores the switch during its first seconds after being plugged
   in, [usb.md](usb.md)), then sends NEO Manager's five SET_REPORT requests (class, to the
   device, report 2, bytes `E0`–`E4`).
   - **Chrome does not allow this** (tried on a real Neo with Brave / Chromium 158:
     `controlTransferOut` fails with "The transfer was not allowed"). Chromium refuses
     requests to a device whose interfaces are all of a protected class, and in keyboard mode
     the Neo has only its HID keyboard interface. The page then says so.
   - The way around it: switch the Neo with **`build/matneo-usb direct`** on a computer (or
     any NEO Manager-like tool). The Neo stays in direct mode until it is unplugged, and is no
     keyboard then, so the browser may use it: press Connect and choose it.
   - On a phone there is no such tool yet, so the page cannot reach a Neo that is plugged in
     fresh. Text still reaches a phone through the Neo's Send key over USB OTG (keyboard mode).
3. The Neo re-enumerates as `081E:BD01` (direct mode). That is another device for the
   browser: when it has no permission for it yet, the page shows **Allow direct mode**, which
   asks once more.
4. The page claims interface 0 and finds the bulk endpoints.
5. **Disconnect** sends the restart command: the Neo leaves direct mode and is a keyboard again.

**The page must be secure:** browsers only offer WebUSB on `https://` pages and on
`http://localhost`. Opened as `http://192.168.…:8000` or `http://hostname:8000`, the page says
"Missing: a secure page" and WebUSB is not there at all. Locally, run the web server on the
same computer as the browser and open `http://localhost:8000/usb.html` (or forward the port with
`ssh -L 8000:localhost:8000`); for a phone, put `build-web/` on an https host.

On Linux, Chrome needs the same udev permissions as `matneo-usb` and neotools: run
`tools/install_udev_rule.sh` ([usb-transfer.md](usb-transfer.md)). On Android no setup is needed; the browser asks.

## When it does not work

- **Nothing to choose in the browser's list:** check the cable and the udev rule; the Neo has
  to show that it is attached.
- **"refused the switch to direct mode":** the browser blocked the requests to the keyboard.
  Then a Neo already in direct mode still works: switch it with `matneo-usb info` or neotools
  on a computer first, or tell us what the log said.
- **Timeouts:** unplug, wait, plug in, wait 5 s and connect again.

## Test

`web_usb_page` (web ctest, under the same conditions as `web_page`; `test/web/usb_page_test.mjs`)
runs this page in headless Chrome against the **emulated** Neo. A fake `navigator.usb`
(`test/web/fake_webusb.js`) forwards every WebUSB call to a second tab that runs the
emulator, through its raw USB bridge ([web.md](web.md#raw-usb-bridge-testing-the-webusb-page)).

1. The emulator tab boots and types `hello usb` into AlphaWord File 1.
2. Connect: the page sees BD04 and sends the five SET_REPORTs. The fake fires `disconnect`
   and `connect`, and the page opens BD01.
3. Read all files: File 1 has `hello usb`.
4. File 2 is replaced with a UTF-8 file with å ä ö Å Ä Ö. The page reads it back.
5. Install… Hello matneo from the bundled applets. The emulated Neo's `matneo_applets()`
   then lists `FF70`.
6. Disconnect: the restart command must be answered.

Any error line in the page's log fails the test. The test saves `.tmp/build-web/usb-page.png`;
`MATNEO_PAGE_TEST_VERBOSE=1` also logs every bridge call.

The test found that the restart command (Disconnect) is only answered in the system applet:
`neo_web_restart` now sends `reset` and switches to it first, as `matneo-usb` does.

