// The WebUSB page (usb.html, docs/web-usb.md) against the emulated Neo in a second tab,
// through the fake navigator.usb of fake_webusb.js and the raw USB bridge (docs/web.md).
//
//   node test/web/usb_page_test.mjs SITE_DIR DUMP_DIR OUT_DIR
//
// The emulator tab boots and types "hello usb" into AlphaWord File 1. In usb.html:
// Connect (keyboard mode, the switch, direct mode), Read all files (File 1 has the text),
// write File 2 from a UTF-8 file with å ä ö (the page reads it back), Install… Hello
// matneo from the bundled applets (the emulated Neo then lists FF70), Disconnect.
// Saves OUT_DIR/usb-page.png. Exit 0: passed, 1: failed, 77: skipped.
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { launchBrowser, openPage, requirements, serveSite, sleep, startNeo, usage } from './page_helpers.mjs';

const [siteDir, dumpDir, outDir] = process.argv.slice(2);
if (!siteDir || !dumpDir || !outDir) {
  console.error('usage: usb_page_test.mjs SITE_DIR DUMP_DIR OUT_DIR');
  process.exit(2);
}
const { firmware, applets, puppeteer } = requirements(dumpDir);
if (!fs.existsSync(path.join(siteDir, 'usb.html')) || !fs.existsSync(path.join(siteDir, 'applets', 'hello.os3kapp'))) {
  console.log('skipped: no usb.html or applets/hello.os3kapp in ' + siteDir);
  process.exit(77);
}
const fake = fs.readFileSync(path.join(path.dirname(fileURLToPath(import.meta.url)), 'fake_webusb.js'), 'utf8');
const site = await serveSite(siteDir);
const errors = [];
const failures = [];
const text2 = 'Smörgås på öns ägg: å ä ö Å Ä Ö';
let browser;
let tab;

// Runs `action` in the usb.html tab and waits for a new log line matching `pattern`;
// a new error line fails at once.
async function step(name, action, pattern, timeout = 120000) {
  const before = await tab.$$eval('#log li', (items) => items.length);
  await action();
  const deadline = Date.now() + timeout;
  for (;;) {
    const lines = await tab.$$eval('#log li', (items, count) => items.slice(0, items.length - count)
      .map((item) => ({ text: item.textContent, error: item.classList.contains('error') })), before);
    const error = lines.find((line) => line.error);
    if (error) throw new Error(`${name}: ${error.text}`);
    if (lines.some((line) => pattern.test(line.text))) {
      // The page may start a follow-up job (a refresh after an install): wait until it
      // has been idle for a second.
      let idle = 0;
      while (idle < 5) {
        idle = (await tab.evaluate(() => document.body.classList.contains('working'))) ? 0 : idle + 1;
        await sleep(200);
      }
      const late = await tab.$$eval('#log li.error', (items) => items.map((item) => item.textContent));
      if (late.length) throw new Error(`${name}: ${late[0]}`);
      console.log(`${name}: ok`);
      return;
    }
    if (Date.now() > deadline) throw new Error(`${name}: no log line matching ${pattern} within ${timeout / 1000} s`);
    await sleep(200);
  }
}

const files = () => tab.$$eval('#files li', (items) => items.map((item) => ({
  name: item.querySelector('header strong').textContent, text: item.querySelector('pre').textContent })));

try {
  browser = await launchBrowser(puppeteer);
  const neoPage = await openPage(browser, site.url, errors, 'neo');
  if (process.env.MATNEO_PAGE_TEST_VERBOSE) neoPage.on('console', (message) => console.log('neo: ' + message.text()));
  const neo = await startNeo(neoPage, [...firmware, ...applets]);
  await neo.until(2);
  await neo.tap(usage.letter('y'));
  await neo.until(3);
  await neo.tap(usage.Enter);
  await neo.until(12);
  for (const c of 'hello usb') await neo.tap(c === ' ' ? usage.Space : usage.letter(c));
  await neo.until(16);
  await neo.page.evaluate(fake + '\nserveUsbBridge();');
  if (process.env.MATNEO_PAGE_TEST_VERBOSE) await neo.page.evaluate(() => { window.matneoUsbBridgeLog = true; });

  tab = await browser.newPage();
  await tab.setViewport({ width: 1000, height: 1200 });
  tab.on('pageerror', (error) => errors.push('usb.html pageerror: ' + error.message));
  tab.on('console', (message) => {
    if (message.type() === 'error') errors.push('usb.html console.error: ' + message.text());
  });
  await tab.evaluateOnNewDocument(fake + '\ninstallFakeWebUsb();');
  await tab.goto(site.url + 'usb.html', { waitUntil: 'load' });
  if (await tab.$eval('#connect', (button) => button.disabled)) throw new Error('usb.html says WebUSB or JSPI is missing');

  await step('connect', () => tab.click('#connect'), /Connected to the Neo in direct mode/);
  await tab.waitForFunction(() => !document.body.classList.contains('working'), { timeout: 60000 });

  await step('read files', () => tab.click('#read-files'), /^.*Read \d+ files/);
  const first = await files();
  const file1 = first.find((file) => file.text.includes('hello usb'));
  if (!file1) failures.push('"hello usb" is not among the files read: ' + JSON.stringify(first));
  else console.log(`read: "${file1.name}" has "hello usb"`);

  const upload = path.join(outDir, 'usb-page-file2.txt');
  fs.mkdirSync(outDir, { recursive: true });
  fs.writeFileSync(upload, text2 + '\n');
  await tab.select('#write-index', '2');
  const input = await tab.$('#write-file');
  await input.uploadFile(upload);
  await tab.waitForSelector('#write-confirm:not([hidden])', { timeout: 10000 });
  await step('write File 2', () => tab.click('#write-yes'), /Read \d+ files/, 180000);
  const second = await files();
  if (second.length < 2 || !second[1].text.includes(text2)) {
    failures.push('File 2 does not read back as "' + text2 + '": ' + JSON.stringify(second[1]));
  } else {
    console.log('write: File 2 reads back with å ä ö');
  }

  await tab.click('#bundled li[data-id="FF70"] button');
  await tab.waitForSelector('#install-confirm:not([hidden])', { timeout: 60000 });
  await step('install Hello matneo', () => tab.click('#install-yes'), /Installed/, 180000);
  const installed = JSON.parse(await neo.page.evaluate(() => Module.UTF8ToString(Module._matneo_applets())));
  if (!installed.some((applet) => applet.id === 'FF70')) {
    failures.push('the emulated Neo does not list FF70: ' + JSON.stringify(installed));
  } else {
    console.log('install: the emulated Neo lists FF70');
  }

  await step('disconnect', () => tab.click('#disconnect'), /Disconnected/);
  await tab.screenshot({ path: path.join(outDir, 'usb-page.png'), fullPage: true });
  await neo.page.evaluate(() => Module._matneo_usb_bridge_unplug());
  const status = JSON.parse(await neo.page.evaluate(() => Module.UTF8ToString(Module._matneo_status())));
  if (status.power !== true) failures.push('the emulated Neo is not on after the session');
} catch (error) {
  failures.push('error: ' + (error && error.stack || error));
  if (tab) console.log('usb.html log (newest first):\n' + (await tab.$$eval('#log li', (items) => items.map((item) => item.textContent).join('\n')).catch(() => '')));
  if (tab) await tab.screenshot({ path: path.join(outDir, 'usb-page.png'), fullPage: true }).catch(() => {});
} finally {
  if (browser) await browser.close();
  site.close();
}
for (const error of errors) failures.push(error);
for (const failure of failures) console.error('FAIL ' + failure);
console.log(failures.length ? 'USB page test failed' : 'USB page test passed');
process.exit(failures.length ? 1 : 0);
