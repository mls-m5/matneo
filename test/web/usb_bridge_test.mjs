// The raw USB bridge (docs/web.md) without the WebUSB page: a tab with the fake
// navigator.usb (fake_webusb.js) talks to the emulator tab as NEO Manager would.
//
//   node test/web/usb_bridge_test.mjs SITE_DIR DUMP_DIR
//
// requestDevice() gives the keyboard-mode Neo (081E:BD04); five HID SET_REPORTs (E0..E4)
// make it come back as 081E:BD01 ('disconnect', then 'connect'); on its bulk endpoints
// "?\xFF\0reset" and "?Swtch\0\0" must be answered with "Switched".
// Exit 0: passed, 1: failed, 77: skipped (no browser or no dumps).
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { launchBrowser, openPage, requirements, serveSite, startNeo, usage } from './page_helpers.mjs';

const [siteDir, dumpDir] = process.argv.slice(2);
if (!siteDir || !dumpDir) {
  console.error('usage: usb_bridge_test.mjs SITE_DIR DUMP_DIR');
  process.exit(2);
}
const { firmware, applets, puppeteer } = requirements(dumpDir);
const fake = fs.readFileSync(path.join(path.dirname(fileURLToPath(import.meta.url)), 'fake_webusb.js'), 'utf8');
const site = await serveSite(siteDir);
const errors = [];
const failures = [];
let browser;
try {
  browser = await launchBrowser(puppeteer);
  const neo = await startNeo(await openPage(browser, site.url, errors, 'neo'), [...firmware, ...applets]);
  await neo.until(2);
  await neo.tap(usage.letter('y'));
  await neo.until(3);
  await neo.tap(usage.Enter);
  await neo.until(8);
  await neo.page.evaluate(fake + '\nserveUsbBridge();');

  // Any page of the same origin will do (BroadcastChannel); this one is a 404.
  const tab = await browser.newPage();
  await tab.evaluateOnNewDocument(fake + '\ninstallFakeWebUsb();');
  await tab.goto(site.url + 'fake-webusb-test');
  const log = await tab.evaluate(async () => {
    const log = [];
    const keyboard = await navigator.usb.requestDevice({ filters: [{ vendorId: 0x081e }] });
    log.push('first ' + keyboard.productId.toString(16));
    await keyboard.open();
    await keyboard.selectConfiguration(1);
    // NEO Manager starts after the Neo has been plugged in for a while: right after
    // enumeration the OS is still in its keyboard start-up (docs/usb.md).
    await new Promise((resolve) => setTimeout(resolve, 4000));
    const events = [];
    navigator.usb.addEventListener('disconnect', (event) => events.push('disconnect ' + event.device.productId.toString(16)));
    const connected = new Promise((resolve) => navigator.usb.addEventListener('connect', (event) => resolve(event.device)));
    for (let value = 0xe0; value <= 0xe4; ++value) {
      const result = await keyboard.controlTransferOut(
        { requestType: 'class', recipient: 'device', request: 9, value: 0x0200, index: 1 }, new Uint8Array([value]));
      if (result.status !== 'ok') log.push('report ' + value.toString(16) + ' ' + result.status);
    }
    const direct = await connected;
    log.push(...events, 'connect ' + direct.productId.toString(16));
    await direct.open();
    await direct.selectConfiguration(1);
    await direct.claimInterface(0);
    const endpoints = direct.configuration.interfaces[0].alternate.endpoints;
    const out = endpoints.find((e) => e.direction === 'out' && e.type === 'bulk').endpointNumber;
    const inEndpoint = endpoints.find((e) => e.direction === 'in' && e.type === 'bulk').endpointNumber;
    const ascii = (text) => Uint8Array.from(text, (c) => c.charCodeAt(0));
    await direct.transferOut(out, ascii('?\xff\0reset'));
    await direct.transferOut(out, ascii('?Swtch\0\0'));
    const reply = await direct.transferIn(inEndpoint, 8);
    log.push('reply ' + String.fromCharCode(...new Uint8Array(reply.data.buffer)));
    log.push('devices ' + (await navigator.usb.getDevices()).map((d) => d.productId.toString(16)).join(','));
    return log;
  });
  console.log(log.join('\n'));
  const expected = ['first bd04', 'disconnect bd04', 'connect bd01', 'reply Switched', 'devices bd01'];
  if (JSON.stringify(log) !== JSON.stringify(expected)) failures.push('expected ' + JSON.stringify(expected));
  const status = JSON.parse(await neo.page.evaluate(() => Module.UTF8ToString(Module._matneo_status())));
  if (status.usb !== 'bridge') failures.push('matneo_status().usb is ' + status.usb + ', not bridge');
  await neo.page.evaluate(() => Module._matneo_usb_bridge_unplug());
} catch (error) {
  failures.push('error: ' + (error && error.stack || error));
} finally {
  if (browser) await browser.close();
  site.close();
}
for (const error of errors) failures.push(error);
for (const failure of failures) console.error('FAIL ' + failure);
console.log(failures.length ? 'USB bridge test failed' : 'USB bridge test passed');
process.exit(failures.length ? 1 : 0);
