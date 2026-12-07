// Headless-browser test of the web page (docs/web.md, "Page test").
//
//   node test/web/page_test.mjs SITE_DIR DUMP_DIR OUT_DIR
//
// Serves SITE_DIR (build-web/site) on a free local port, opens it in chrome-headless-shell
// (MATNEO_CHROME, puppeteer-core from NODE_PATH: source /pis/tools/chrome/env.sh), uploads
// the firmware and applets from DUMP_DIR, answers the battery question, types "hej", clicks
// an on-screen key and saves OUT_DIR/page-test.png (the page) and page-test-lcd.png (the
// canvas). Exit 0: passed, 1: failed, 77: skipped (no browser or no dumps).
import { createRequire } from 'node:module';
import fs from 'node:fs';
import http from 'node:http';
import path from 'node:path';

const require = createRequire(import.meta.url); // honours NODE_PATH, unlike import
const [siteDir, dumpDir, outDir] = process.argv.slice(2);
if (!siteDir || !dumpDir || !outDir) {
  console.error('usage: page_test.mjs SITE_DIR DUMP_DIR OUT_DIR');
  process.exit(2);
}

// The files FlashImage::fromBackup (src/firmware.cpp) uses.
const romDir = path.join(dumpDir, 'neo-manager-files-uk', 'applets');
const appletDir = path.join(dumpDir, 'applets-uk');
const firmware = [path.join(romDir, 'smallos3kneorom.os3kos'), path.join(romDir, 'os3kneorom.os3kos')];
const applets = [
  'AlphaWordPlus.os3kapp', 'KazTypingTutor.os3kapp', 'Calculator.os3kapp', 'Beamer.os3kapp',
  'ControlPanelUk.os3kapp', 'SpellCheckUK.os3kapp', 'ThesarousLargeUk.os3kapp', 'NeoFontSmall.os3kapp',
  'NeoFontMedium.os3kapp', 'NeoFontLarge.os3kapp', 'NeoFontVeryLarge.os3kapp', 'NeoFontExtraLarge.os3kapp',
].map((name) => path.join(appletDir, name)).filter((file) => fs.existsSync(file));

if (!process.env.MATNEO_CHROME || !fs.existsSync(process.env.MATNEO_CHROME)) {
  console.log('skipped: MATNEO_CHROME is not set (source /pis/tools/chrome/env.sh)');
  process.exit(77);
}
if (!firmware.every((file) => fs.existsSync(file))) {
  console.log('skipped: no firmware in ' + romDir);
  process.exit(77);
}
let puppeteer;
try {
  puppeteer = require('puppeteer-core');
} catch (error) {
  console.log('skipped: puppeteer-core not found (NODE_PATH)');
  process.exit(77);
}

const types = {
  '.html': 'text/html', '.js': 'text/javascript', '.mjs': 'text/javascript', '.wasm': 'application/wasm',
  '.json': 'application/json', '.css': 'text/css', '.png': 'image/png', '.svg': 'image/svg+xml',
};
const root = path.resolve(siteDir);
const server = http.createServer((request, response) => {
  const urlPath = decodeURIComponent(new URL(request.url, 'http://localhost').pathname);
  let file = path.join(root, urlPath.endsWith('/') ? urlPath + 'index.html' : urlPath);
  if (!file.startsWith(root + path.sep) || !fs.existsSync(file) || !fs.statSync(file).isFile()) {
    response.writeHead(404).end('not found');
    return;
  }
  response.writeHead(200, { 'Content-Type': types[path.extname(file)] || 'application/octet-stream' });
  fs.createReadStream(file).pipe(response);
});
await new Promise((resolve) => server.listen(0, '127.0.0.1', resolve));
const url = `http://127.0.0.1:${server.address().port}/`;

const errors = [];
const failures = [];
const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));
let browser;

// Number of distinct colours in a PNG screenshot, counted in the page.
async function colours(page, png) {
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

try {
  browser = await puppeteer.launch({
    executablePath: process.env.MATNEO_CHROME,
    headless: 'shell',
    dumpio: !!process.env.MATNEO_PAGE_TEST_VERBOSE,
    args: ['--no-sandbox', '--use-angle=swiftshader', '--enable-unsafe-swiftshader'],
  });
  const page = await browser.newPage();
  await page.setViewport({ width: 1000, height: 900 });
  page.on('pageerror', (error) => errors.push('pageerror: ' + error.message));
  page.on('console', (message) => {
    if (message.type() === 'error') errors.push('console.error: ' + message.text());
  });
  page.on('requestfailed', (request) => errors.push('request failed: ' + request.url()));

  await page.goto(url, { waitUntil: 'load' });
  // The page's file input (#files on the first version of the page).
  const input = await page.waitForSelector('#firmware-files, #files', { timeout: 30000 });
  const hasState = await page.evaluate(() => !!document.getElementById('firmware-files'));
  await input.uploadFile(...firmware, ...applets);
  if (hasState) {
    await page.waitForFunction(() => document.body.dataset.state === 'running', { timeout: 60000 });
  } else {
    await page.waitForFunction(() => window.Module && Module.calledRun && Module._matneo_status
      && Module.UTF8ToString(Module._matneo_status()) !== '{}', { timeout: 60000 });
  }
  console.log(`running (${applets.length} applets uploaded)`);

  // Keys are held for a while: the Neo scans its matrix every few milliseconds of its own
  // time, and a press and release inside one browser frame would never be seen.
  const tap = async (key) => {
    await page.keyboard.down(key);
    await sleep(150);
    await page.keyboard.up(key);
    await sleep(150);
  };
  // Steps follow the Neo's own clock (matneo_status().seconds), as in the native
  // boot_alphaword test, so a slow browser only makes the test take longer.
  const neoSeconds = () => page.evaluate(() => JSON.parse(Module.UTF8ToString(Module._matneo_status())).seconds);
  const until = async (seconds) => {
    while ((await neoSeconds()) < seconds) await sleep(100);
  };
  const canvas = await page.$('#canvas');
  await page.focus('#canvas');
  await until(4);
  const question = await canvas.screenshot();
  await tap('KeyY');
  await until(5);
  await tap('Enter');
  await until(14);
  for (const key of ['KeyH', 'KeyE', 'KeyJ']) await tap(key);
  await until(17);
  if (Buffer.compare(question, await canvas.screenshot()) === 0) failures.push('the keys did not change the LCD');

  const keyboardKey = await page.$('#keyboard .nk-key[data-usage="4"]');
  if (keyboardKey) {
    // Record what the page sends to the emulator; the LCD alone cannot tell (the cursor blinks).
    await page.evaluate(() => {
      window.pageTestKeys = [];
      // An accessor: Emscripten's export stub replaces Module._matneo_key on its first call.
      let send = Module._matneo_key;
      const wrapper = (usage, down) => { window.pageTestKeys.push([usage, down ? 1 : 0]); return send(usage, down); };
      Object.defineProperty(Module, '_matneo_key', { configurable: true, get: () => wrapper, set: (f) => { send = f; } });
    });
    await keyboardKey.scrollIntoView();
    // A tap of 150 ms, like a finger: a press and release inside one frame would be lost.
    const box = await keyboardKey.boundingBox();
    await page.mouse.move(box.x + box.width / 2, box.y + box.height / 2);
    await page.mouse.down();
    await sleep(150);
    await page.mouse.up();
    await until((await neoSeconds()) + 1);
    const sent = JSON.stringify(await page.evaluate(() => window.pageTestKeys));
    if (sent !== '[[4,1],[4,0]]') failures.push('the on-screen A sent ' + sent + ' to Module._matneo_key, not [[4,1],[4,0]]');
    else console.log('on-screen key: A down and up reached Module._matneo_key');
  } else {
    console.log('note: no on-screen keyboard (#keyboard .nk-key) on this page');
  }

  fs.mkdirSync(outDir, { recursive: true });
  const pagePath = path.join(outDir, 'page-test.png');
  const lcdPath = path.join(outDir, 'page-test-lcd.png');
  await page.screenshot({ path: pagePath, fullPage: true });
  const lcd = await canvas.screenshot({ path: lcdPath });
  console.log('screenshots: ' + pagePath + ', ' + lcdPath);

  const colourCount = await colours(page, lcd);
  if (colourCount < 2) failures.push('the LCD canvas is a single colour');
  const status = await page.evaluate(() => Module.UTF8ToString(Module._matneo_status()));
  console.log('status: ' + status);
  let power;
  try {
    power = JSON.parse(status).power;
  } catch (error) {
    failures.push('matneo_status is not JSON: ' + status);
  }
  if (power !== true) failures.push('the Neo is not powered on (power: ' + power + ')');
} catch (error) {
  failures.push('error: ' + (error && error.stack || error));
} finally {
  if (browser) await browser.close();
  server.close();
}

for (const error of errors) failures.push(error);
for (const failure of failures) console.error('FAIL ' + failure);
console.log(failures.length ? 'page test failed' : 'page test passed');
process.exit(failures.length ? 1 : 0);
