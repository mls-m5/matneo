// Headless-browser test of the web page (docs/web.md, "Page test").
//
//   node test/web/page_test.mjs SITE_DIR DUMP_DIR OUT_DIR
//
// Serves SITE_DIR (build-web) on a free local port and opens it in chrome-headless-shell
// (MATNEO_CHROME, puppeteer-core from NODE_PATH: source /pis/tools/chrome/env.sh). One session
// boots the real firmware from DUMP_DIR and drives the panels: typing, the on-screen keyboard,
// Send over the USB cable, the printer, importing and exporting files, downloading and
// restoring the state, a phone with touch, installing and opening an applet, fullscreen.
// Screenshots go to OUT_DIR (page-test.png, page-test-lcd.png, page-test-<step>.png on
// failure). MATNEO_PAGE_STEPS=send,print,... runs only some steps (boot always runs).
// Exit 0: passed, 1: failed, 77: skipped (no browser or no dumps).
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { requirements, serveSite, launchBrowser } from './page_helpers.mjs';

const [siteDir, dumpDir, outDir] = process.argv.slice(2);
if (!siteDir || !dumpDir || !outDir) {
  console.error('usage: page_test.mjs SITE_DIR DUMP_DIR OUT_DIR');
  process.exit(2);
}
const { firmware, applets, puppeteer } = requirements(dumpDir);
const server = await serveSite(siteDir);
const url = server.url;

// ---- Helpers ----

const wanted = process.env.MATNEO_PAGE_STEPS ? new Set(['boot', ...process.env.MATNEO_PAGE_STEPS.split(',')]) : null;
const failures = [];
const errors = [];
const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));
const work = fs.mkdtempSync(path.join(os.tmpdir(), 'matneo-page-test-'));
const started = Date.now();
let browser;
let page;

function check(condition, message) {
  if (!condition) throw new Error(message);
}

async function step(name, body) {
  if (wanted && !wanted.has(name)) return;
  const begin = Date.now();
  try {
    await body();
    console.log(`ok   ${name} (${((Date.now() - begin) / 1000).toFixed(1)} s)`);
  } catch (error) {
    failures.push(`${name}: ${error.message}`);
    console.log(`FAIL ${name}: ${error.message}`);
    try {
      await page.screenshot({ path: path.join(outDir, `page-test-${name}.png`) });
    } catch (e) { /* the page is gone */ }
  }
}

const status = () => page.evaluate(() => JSON.parse(Module.UTF8ToString(Module._matneo_status())));

// Waits until the Neo's own clock reaches `seconds` (matneo_status().seconds), so a slow
// machine only makes the test take longer.
async function until(seconds) {
  while ((await status()).seconds < seconds) await sleep(50);
}
const later = async (seconds) => until((await status()).seconds + seconds);

async function waitStatus(predicate, what, timeout = 20000) {
  const end = Date.now() + timeout;
  for (;;) {
    const current = await status();
    if (predicate(current)) return current;
    if (Date.now() > end) throw new Error(`timed out waiting for ${what}: ${JSON.stringify(current)}`);
    await sleep(100);
  }
}

// A physical key, held for 150 ms like a finger (C++ also holds every key at least 50 ms).
async function tap(key) {
  await page.keyboard.down(key);
  await sleep(150);
  await page.keyboard.up(key);
  await sleep(100);
}

async function typeKeys(text) {
  for (const ch of text) await tap(ch === ' ' ? 'Space' : 'Key' + ch.toUpperCase());
}

async function showTab(name) {
  await page.click(`[role="tab"][data-tab="${name}"]`);
  await page.waitForSelector(`.tab[data-tab="${name}"]:not([hidden])`);
}

// The Output entries, newest first: { kind, name, text }.
const outputs = () => page.$$eval('#outputs > li', (items) => items.map((item) => ({
  kind: item.querySelector('.kind')?.textContent,
  name: item.querySelector('strong')?.textContent,
  text: item.querySelector('pre')?.textContent ?? null,
})));

async function waitOutput(kind, count, timeout = 30000) {
  await page.waitForFunction((kind, count) => [...document.querySelectorAll('#outputs > li .kind')]
    .filter((badge) => badge.textContent === kind).length >= count, { timeout }, kind, count);
  return (await outputs()).find((item) => item.kind === kind);
}

const kindCount = async (kind) => (await outputs()).filter((item) => item.kind === kind).length;

// Distinct colours (up to 16) of a PNG screenshot, counted in the page.
async function colours(png) {
  return page.evaluate(async (data) => {
    const image = new Image();
    image.src = 'data:image/png;base64,' + data;
    await image.decode();
    const canvas = document.createElement('canvas');
    canvas.width = image.width;
    canvas.height = image.height;
    const context = canvas.getContext('2d');
    context.drawImage(image, 0, 0);
    const pixels = context.getImageData(0, 0, image.width, image.height).data;
    const seen = new Set();
    for (let i = 0; i < pixels.length && seen.size < 16; i += 4) seen.add((pixels[i] << 16) | (pixels[i + 1] << 8) | pixels[i + 2]);
    return seen.size;
  }, Buffer.from(png).toString('base64'));
}

// Records what the page hands to Module._matneo_key. An accessor, because Emscripten's
// export stub replaces Module._matneo_key on its first call.
async function recordKeys() {
  await page.evaluate(() => {
    window.pageTestKeys = [];
    if (window.pageTestKeysHooked) return;
    window.pageTestKeysHooked = true;
    let send = Module._matneo_key;
    const wrapper = (usage, down) => { window.pageTestKeys.push([usage, down ? 1 : 0]); return send(usage, down); };
    Object.defineProperty(Module, '_matneo_key', { configurable: true, get: () => wrapper, set: (f) => { send = f; } });
  });
}
const recordedKeys = () => page.evaluate(() => window.pageTestKeys);

// Exports every file over USB (Ports, Export) and returns the text.
async function exportText() {
  await showTab('usb');
  const before = await kindCount('Export');
  await page.click('[data-command="E"]');
  const item = await waitOutput('Export', before + 1);
  await afterRestart();
  return item.text;
}

// A USB session ends with a restart (AlphaWord's version screen; after an applet install the
// whole OS initialises again), and so does loading a state. Keys typed meanwhile are lost.
// matneo_status().ready turns true when the OS sends the focused applet its first IDLE
// message again; the page shows "Starting…" over the LCD until then.
async function afterRestart() {
  await page.waitForFunction(() => document.getElementById('busy').hidden, { timeout: 30000 });
  await waitStatus((s) => s.ready, 'the Neo to take keys again');
  await page.waitForFunction(() => document.getElementById('starting').hidden, { timeout: 2000 });
}

async function waitRunning() {
  await page.waitForFunction(() => document.body.dataset.state === 'running' && window.Module?._matneo_status
    && Module.UTF8ToString(Module._matneo_status()) !== '{}', { timeout: 60000 });
}

function watch(target) {
  target.on('pageerror', (error) => errors.push('pageerror: ' + error.message));
  target.on('console', (message) => {
    if (message.type() === 'error') errors.push('console.error: ' + message.text());
  });
  target.on('requestfailed', (request) => {
    if (!request.url().startsWith('blob:')) errors.push('request failed: ' + request.url());
  });
}

// ---- The test ----

fs.mkdirSync(outDir, { recursive: true });
// Screenshots of an earlier run, failures above all, would mislead.
for (const name of fs.readdirSync(outDir)) {
  if (/^page-test.*\.png$/.test(name)) fs.rmSync(path.join(outDir, name));
}
try {
  browser = await launchBrowser(puppeteer);
  page = await browser.newPage();
  await page.setViewport({ width: 1100, height: 900 });
  watch(page);
  const cdp = await page.createCDPSession();
  await cdp.send('Browser.setDownloadBehavior', { behavior: 'allow', downloadPath: work });

  await step('boot', async () => {
    await page.goto(url, { waitUntil: 'load' });
    const input = await page.waitForSelector('#firmware-files', { timeout: 30000 });
    await input.uploadFile(...firmware, ...applets);
    await waitRunning();
    const canvas = await page.$('#canvas');
    await page.focus('#canvas');
    await until(4);
    const question = await canvas.screenshot();
    check(await colours(question) >= 2, 'the battery question is not on the LCD');
    await tap('KeyY');
    await until(5);
    await tap('Enter');
    await until(13);
    await typeKeys('hej');
    await later(1);
    check(Buffer.compare(question, await canvas.screenshot()) !== 0, 'the keys did not change the LCD');
  });
  if (failures.length) throw new Error('the Neo did not boot into AlphaWord');

  await step('onscreen-key', async () => {
    await recordKeys();
    const key = await page.$('#keyboard .nk-key[data-usage="4"]');
    check(key, 'no on-screen A (#keyboard .nk-key[data-usage="4"])');
    await key.scrollIntoView();
    const box = await key.boundingBox();
    await page.mouse.move(box.x + box.width / 2, box.y + box.height / 2);
    await page.mouse.down();
    await sleep(150);
    await page.mouse.up();
    await later(0.5);
    const sent = JSON.stringify(await recordedKeys());
    check(sent === '[[4,1],[4,0]]', 'the on-screen A sent ' + sent + ', not [[4,1],[4,0]]');
  });

  // Clicks an on-screen key like a finger (150 ms).
  async function press(usage) {
    const key = await page.$(`#keyboard .nk-key[data-usage="${usage}"]`);
    check(key, `no on-screen key ${usage}`);
    await key.scrollIntoView();
    const box = await key.boundingBox();
    await page.mouse.move(box.x + box.width / 2, box.y + box.height / 2);
    await page.mouse.down();
    await sleep(150);
    await page.mouse.up();
  }

  // Puts the cable and the printer back as they were, whatever a step left behind.
  async function unplugAll() {
    const current = await status();
    if (current.usb !== 'unplugged') {
      await showTab('usb');
      await page.click('#usb-switch');
      await waitStatus((s) => s.usb === 'unplugged', 'the cable unplugged');
    }
    if (current.printer) {
      await showTab('usb');
      await page.click('#printer-switch');
      await waitStatus((s) => !s.printer, 'the printer unplugged');
    }
  }

  // Ports: the cable in keyboard mode, Send in AlphaWord, the text under Output.
  await step('send', async () => {
    try {
      await showTab('usb');
      await page.click('#usb-switch');
      await waitStatus((s) => s.usb === 'keyboard', 'USB keyboard mode');
      // The Neo ignores Send for about 3 s after the host has enumerated it (native too).
      await later(3.5);
      await press(0x49); // the on-screen Send key
      const item = await waitOutput('Send', 1);
      check(item.text.includes('hej'), 'the Send text is ' + JSON.stringify(item.text));
      const badge = await page.$eval('#output-badge', (b) => (b.hidden ? '' : b.textContent));
      check(Number(badge) >= 1, 'the Output badge shows ' + JSON.stringify(badge));
    } finally {
      await unplugAll();
    }
  });

  // Ports: the printer, Print (F9) in AlphaWord, the job under Output.
  await step('print', async () => {
    try {
      await showTab('usb');
      await page.click('#printer-switch');
      await waitStatus((s) => s.printer, 'the printer');
      await later(1); // the Neo finds the printer on its USB host port
      await page.focus('#canvas');
      await press(0x42); // the on-screen Print (F9)
      const item = await waitOutput('Print', 1, 40000);
      check(item.text.includes('hej'), 'the print job is ' + JSON.stringify(item.text));
    } finally {
      await unplugAll();
    }
  });

  // Ports: import a text file with å ä ö into File 2; F2 shows it; the export has it.
  await step('import', async () => {
    await showTab('usb');
    const canvas = await page.$('#canvas');
    const file1 = await canvas.screenshot();
    const file = path.join(work, 'svenska.txt');
    fs.writeFileSync(file, 'Blåbär och smörgås: åäö ÅÄÖ\n');
    await page.select('#import-slot', '2');
    const input = await page.$('#import-file');
    await input.uploadFile(file);
    await page.waitForFunction(() => document.getElementById('busy').hidden === false, { timeout: 5000 }).catch(() => {});
    await page.waitForFunction(() => document.getElementById('busy').hidden, { timeout: 30000 });
    await afterRestart();
    // After the import the Neo already shows File 2; F2 keeps it there.
    await page.focus('#canvas');
    await tap('F2');
    await later(1.5);
    const after = await canvas.screenshot({ path: path.join(outDir, 'page-test-file2.png') });
    check(Buffer.compare(file1, after) !== 0, 'File 2 looks like File 1');
    // The export in the next step checks the text.
  });

  // Settings: download the state, change the text, restore: the text is back as it was.
  await step('state', async () => {
    await showTab('settings');
    await page.click('#backup');
    let stateFile;
    for (let i = 0; i < 100 && !stateFile; ++i) {
      stateFile = fs.readdirSync(work).find((name) => name.endsWith('.state'));
      if (!stateFile) await sleep(100);
    }
    check(stateFile, 'no state file was downloaded');
    await page.focus('#canvas');
    const canvas = await page.$('#canvas');
    const box = await canvas.boundingBox();
    // The first line (the cursor blinks at its end, so compare only its left part).
    const line = () => page.screenshot({ clip: { x: box.x, y: box.y, width: box.width * 0.3, height: box.height * 0.3 } });
    const before = await line();
    await typeKeys('zzz');
    await later(0.5);
    check(Buffer.compare(before, await line()) !== 0, 'typing zzz did not change the first line');
    await showTab('settings');
    const input = await page.$('#restore');
    await Promise.all([page.waitForNavigation({ timeout: 30000 }), input.uploadFile(path.join(work, stateFile))]);
    await waitRunning();
    await afterRestart();
    const text = await exportText();
    check(text.includes('heja') && text.includes('Blåbär och smörgås: åäö ÅÄÖ'),
          'the restored export lacks the text (File 1 "heja", the imported File 2): ' + JSON.stringify(text));
    check(!text.includes('zzz'), 'the restored state still has the zzz typed after the download');
  });

  // Typing is saved 1.5 s after the last key, so the reload in the next step keeps it
  // without Save now. Also measures what a save costs in the browser: writing the state file
  // to the in-memory file system (inside matneo_save) and FS.syncfs to IndexedDB (async).
  let typedBeforeReload = '';
  await step('reload', async () => {
    await page.evaluate(() => {
      window.pageTestSyncs = [];
      const syncfs = Module.FS.syncfs;
      Module.FS.syncfs = function (populate, callback) {
        const begin = performance.now();
        return syncfs.call(this, populate, (error) => {
          window.pageTestSyncs.push(performance.now() - begin);
          if (callback) callback(error);
        });
      };
    });
    await page.focus('#canvas');
    await typeKeys('r');
    const save = await page.evaluate(() => { // the state changed: a real save
      const begin = performance.now();
      Module._matneo_save();
      return performance.now() - begin;
    });
    await typeKeys('l');
    await later(2.5);
    const syncs = await page.evaluate(() => window.pageTestSyncs);
    console.log(`     a save: ${save.toFixed(1)} ms in matneo_save; FS.syncfs ${syncs.map((t) => t.toFixed(0) + ' ms').join(', ')}`);
    check(syncs.length >= 2, 'the typing was not saved within 2.5 s of the last key');
    typedBeforeReload = 'rl';
  });

  // A phone: 390x844 with touch; taps on the on-screen keyboard type. The page stays a
  // phone for the steps after this one.
  await step('phone', async () => {
    await page.setViewport({ width: 390, height: 844, isMobile: true, hasTouch: true, deviceScaleFactor: 2 });
    await page.reload({ waitUntil: 'load' });
    await waitRunning();
    await afterRestart();
    await recordKeys();
    for (const usage of [0x12, 0x0e]) { // O K
      const key = await page.$(`#keyboard .nk-key[data-usage="${usage}"]`);
      check(key, `no on-screen key ${usage}`);
      await key.scrollIntoView();
      const box = await key.boundingBox();
      check(box.width >= 18, `the on-screen keys are only ${box.width.toFixed(1)} px wide`);
      await page.touchscreen.tap(box.x + box.width / 2, box.y + box.height / 2);
      await later(0.3);
    }
    const sent = JSON.stringify(await recordedKeys());
    check(sent === '[[18,1],[18,0],[14,1],[14,0]]', 'the taps sent ' + sent);
    const overflow = await page.evaluate(() => document.documentElement.scrollWidth - window.innerWidth);
    check(overflow <= 0, `the page is ${overflow} px wider than the phone`);
    await page.screenshot({ path: path.join(outDir, 'page-test-phone.png'), fullPage: true });
    const text = await exportText();
    check(text.includes('ok'), 'the taps did not type "ok": ' + JSON.stringify(text.slice(0, 160)));
    check(text.includes(typedBeforeReload), 'the reload lost the typing saved before it: ' + JSON.stringify(text.slice(0, 160)));
  });

  // Applets: install matneo Edit, listed as installed, opened from the Applets menu.
  await step('applets', async () => {
    await showTab('applets');
    const install = await page.waitForSelector('#applet-list li[data-id="FF71"] button', { timeout: 10000 });
    await install.click();
    await page.waitForSelector('#applet-list li[data-id="FF71"].installed', { timeout: 30000 });
    // The OS initialises again for about 4.5 s: "Starting…" over the LCD.
    await page.waitForFunction(() => document.getElementById('busy').hidden, { timeout: 30000 });
    await page.waitForFunction(() => !document.getElementById('starting').hidden, { timeout: 2000 });
    const listed = await page.$eval('#installed-list', (list) => list.textContent);
    check(listed.includes('matneo Edit'), '"On the Neo" does not list matneo Edit: ' + listed);
    await afterRestart();
    await page.focus('#canvas');
    await tap('Pause'); // Applets
    await later(1);
    for (let i = 0; i < 5; ++i) await tap('ArrowDown');
    await tap('Enter');
    await later(2);
    const canvas = await page.$('#canvas');
    await canvas.screenshot({ path: path.join(outDir, 'page-test-editor.png') });
    // matneo Edit draws a status line at the bottom ("File 1  Swedish  0 chars"); AlphaWord
    // leaves those rows empty.
    const box = await canvas.boundingBox();
    const bottom = await page.screenshot({ clip: { x: box.x, y: box.y + box.height * 0.75, width: box.width, height: box.height * 0.25 } });
    check(await colours(bottom) >= 2, 'no status line at the bottom: matneo Edit did not open');
  });

  await step('fullscreen', async () => {
    await showTab('device');
    await page.click('#fullscreen');
    await page.waitForFunction(() => document.fullscreenElement?.id === 'device', { timeout: 5000 });
    await page.evaluate(() => document.exitFullscreen());
    await page.waitForFunction(() => !document.fullscreenElement, { timeout: 5000 });
  });

  await page.screenshot({ path: path.join(outDir, 'page-test.png'), fullPage: true });
  const lcd = await (await page.$('#canvas')).screenshot({ path: path.join(outDir, 'page-test-lcd.png') });
  if (await colours(lcd) < 2) failures.push('the LCD canvas is a single colour');
  const final = await status();
  console.log('status: ' + JSON.stringify(final));
  if (final.power !== true) failures.push('the Neo is not powered on');
  console.log('screenshots: ' + path.join(outDir, 'page-test.png') + ', ' + path.join(outDir, 'page-test-lcd.png'));
} catch (error) {
  failures.push('error: ' + (error && error.stack || error));
} finally {
  if (browser) await browser.close();
  server.close();
  fs.rmSync(work, { recursive: true, force: true });
}

for (const error of errors) failures.push(error);
for (const failure of failures) console.error('FAIL ' + failure);
console.log(`${failures.length ? 'page test failed' : 'page test passed'} in ${((Date.now() - started) / 1000).toFixed(1)} s`);
process.exit(failures.length ? 1 : 0);
