// Shared helpers for the headless-browser tests of the web page (docs/web.md).
// page_test.mjs has the same steps inline; new tests import them from here.
//
//   import { requirements, serveSite, launchBrowser, openPage, startNeo, usage } from './page_helpers.mjs';
import { createRequire } from 'node:module';
import fs from 'node:fs';
import http from 'node:http';
import path from 'node:path';

const require = createRequire(import.meta.url); // honours NODE_PATH, unlike import

export const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

// The firmware and applets FlashImage::fromBackup (src/firmware.cpp) uses, the browser
// and puppeteer-core. Exits with 77 (skipped) when something is missing.
export function requirements(dumpDir) {
  const romDir = path.join(dumpDir, 'neo-manager-files-uk', 'applets');
  const appletDir = path.join(dumpDir, 'applets-uk');
  const firmware = [path.join(romDir, 'smallos3kneorom.os3kos'), path.join(romDir, 'os3kneorom.os3kos')];
  const applets = [
    'AlphaWordPlus.os3kapp', 'KazTypingTutor.os3kapp', 'Calculator.os3kapp', 'Beamer.os3kapp',
    'ControlPanelUk.os3kapp', 'SpellCheckUK.os3kapp', 'ThesarousLargeUk.os3kapp', 'NeoFontSmall.os3kapp',
    'NeoFontMedium.os3kapp', 'NeoFontLarge.os3kapp', 'NeoFontVeryLarge.os3kapp', 'NeoFontExtraLarge.os3kapp',
  ].map((name) => path.join(appletDir, name)).filter((file) => fs.existsSync(file));
  const skip = (why) => {
    console.log('skipped: ' + why);
    process.exit(77);
  };
  if (!process.env.MATNEO_CHROME || !fs.existsSync(process.env.MATNEO_CHROME)) {
    skip('MATNEO_CHROME is not set (source /pis/tools/chrome/env.sh)');
  }
  if (!firmware.every((file) => fs.existsSync(file))) skip('no firmware in ' + romDir);
  let puppeteer;
  try {
    puppeteer = require('puppeteer-core');
  } catch (error) {
    skip('puppeteer-core not found (NODE_PATH)');
  }
  return { firmware, applets, puppeteer };
}

const types = {
  '.html': 'text/html', '.js': 'text/javascript', '.mjs': 'text/javascript', '.wasm': 'application/wasm',
  '.json': 'application/json', '.css': 'text/css', '.png': 'image/png', '.svg': 'image/svg+xml',
};

// Serves `siteDir` on a free local port: { url, close() }.
export async function serveSite(siteDir) {
  const root = path.resolve(siteDir);
  const server = http.createServer((request, response) => {
    const urlPath = decodeURIComponent(new URL(request.url, 'http://localhost').pathname);
    const file = path.join(root, urlPath.endsWith('/') ? urlPath + 'index.html' : urlPath);
    if (!file.startsWith(root + path.sep) || !fs.existsSync(file) || !fs.statSync(file).isFile()) {
      response.writeHead(404).end('not found');
      return;
    }
    response.writeHead(200, { 'Content-Type': types[path.extname(file)] || 'application/octet-stream' });
    fs.createReadStream(file).pipe(response);
  });
  await new Promise((resolve) => server.listen(0, '127.0.0.1', resolve));
  return { url: `http://127.0.0.1:${server.address().port}/`, close: () => server.close() };
}

export function launchBrowser(puppeteer) {
  return puppeteer.launch({
    executablePath: process.env.MATNEO_CHROME,
    headless: 'shell',
    dumpio: !!process.env.MATNEO_PAGE_TEST_VERBOSE,
    args: ['--no-sandbox', '--use-angle=swiftshader', '--enable-unsafe-swiftshader',
      // Several pages run at once: none of them may be throttled as a background tab.
      '--disable-background-timer-throttling', '--disable-renderer-backgrounding',
      '--disable-backgrounding-occluded-windows'],
  });
}

// Opens the page in a new tab (`context`: a browser or browser context) and waits for
// the setup screen or the running emulator. Page errors go to `errors` with `label`.
export async function openPage(context, url, errors, label = 'page') {
  const page = await context.newPage();
  await page.setViewport({ width: 1000, height: 900 });
  page.on('pageerror', (error) => errors.push(`${label} pageerror: ${error.message}`));
  page.on('console', (message) => {
    if (message.type() === 'error') errors.push(`${label} console.error: ${message.text()}`);
  });
  page.on('requestfailed', (request) => errors.push(`${label} request failed: ${request.url()}`));
  await page.goto(url, { waitUntil: 'load' });
  await page.waitForFunction(() => ['setup', 'running'].includes(document.body.dataset.state), { timeout: 30000 });
  return page;
}

// Uploads `files` on the setup screen (skipped when the page already runs, e.g. a later
// tab that found the firmware in IndexedDB) and waits until the emulator runs.
// Returns { page, canvas, status(), neoSeconds(), until(seconds), tap(usage) }.
export async function startNeo(page, files) {
  if (await page.evaluate(() => document.body.dataset.state === 'setup')) {
    const input = await page.$('#firmware-files');
    await input.uploadFile(...files);
  }
  await page.waitForFunction(() => document.body.dataset.state === 'running', { timeout: 60000 });
  await page.waitForFunction(() => window.Module && Module._matneo_status
    && Module.UTF8ToString(Module._matneo_status()) !== '{}', { timeout: 60000 });

  const status = () => page.evaluate(() => JSON.parse(Module.UTF8ToString(Module._matneo_status())));
  const neoSeconds = async () => (await status()).seconds;
  // Steps follow the Neo's own clock, so a slow browser only makes a test take longer.
  const until = async (seconds) => {
    while ((await neoSeconds()) < seconds) await sleep(100);
  };
  // Keys go straight to the emulator (HID usage), so several pages need no focus. They
  // are held for 150 ms: the Neo scans its matrix every few milliseconds of its own
  // time, and a press and release inside one browser frame would never be seen.
  const tap = async (usage) => {
    await page.evaluate((u) => Module._matneo_key(u, 1), usage);
    await sleep(150);
    await page.evaluate((u) => Module._matneo_key(u, 0), usage);
    await sleep(150);
  };
  return { page, canvas: await page.$('#canvas'), status, neoSeconds, until, tap };
}

// HID usages of the keys the tests press (SDL scancodes).
export const usage = {
  Enter: 40, Esc: 41, Down: 81, Up: 82, Applets: 72 /* Pause */, Send: 73 /* Insert */,
  letter: (c) => 4 + c.toLowerCase().charCodeAt(0) - 97, Space: 44,
};
