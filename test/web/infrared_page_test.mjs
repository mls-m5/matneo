// Infrared between two tabs of the real page in headless Chrome (docs/web.md,
// "Infrared between tabs"): the same steps as the native ir_beam test.
//
//   node test/web/infrared_page_test.mjs SITE_DIR DUMP_DIR OUT_DIR
//
// Two pages of one origin boot the firmware and turn Infrared on with the switch under
// Ports. Tab A types "hello beam" and sends File 1 with Beamer; tab B receives it into
// File 1 over BroadcastChannel and opens it in AlphaWord. Checks: both sides counted
// received bytes (IrLAP talks both ways), B's emulated RAM holds "hello beam", and
// saves OUT_DIR/infrared-a.png and infrared-b.png (the LCDs).
// Exit 0: passed, 1: failed, 77: skipped (no browser or no dumps).
import fs from 'node:fs';
import path from 'node:path';
import { launchBrowser, openPage, requirements, serveSite, startNeo, usage } from './page_helpers.mjs';

const [siteDir, dumpDir, outDir] = process.argv.slice(2);
if (!siteDir || !dumpDir || !outDir) {
  console.error('usage: infrared_page_test.mjs SITE_DIR DUMP_DIR OUT_DIR');
  process.exit(2);
}
const { firmware, applets, puppeteer } = requirements(dumpDir);
const site = await serveSite(siteDir);
const errors = [];
const failures = [];
let browser;

// Presses `keys` (HID usages) at the Neo times given, on one Neo.
// MATNEO_PAGE_TEST_STEPS=1 saves the LCD after every key (OUT_DIR/steps-LABEL-N.png).
async function script(neo, steps, label) {
  let n = 0;
  for (const [seconds, key] of steps) {
    await neo.until(seconds);
    await neo.tap(key);
    if (process.env.MATNEO_PAGE_TEST_STEPS) {
      fs.mkdirSync(outDir, { recursive: true });
      await neo.canvas.screenshot({ path: path.join(outDir, `steps-${label}-${String(++n).padStart(2, '0')}.png`) });
    }
  }
}

async function infraredOn(neo, label) {
  await neo.page.click('button[data-tab="usb"]');
  await neo.page.click('#ir-switch');
  const on = await neo.page.$eval('#ir-switch', (element) => element.getAttribute('aria-checked'));
  if (on !== 'true' || !(await neo.status()).ir) failures.push(`${label}: the Infrared switch did not turn IR on`);
  await neo.page.focus('#canvas');
}

try {
  browser = await launchBrowser(puppeteer);
  // One context: same origin, same storage, so BroadcastChannel reaches the other tab.
  // Both tabs share IndexedDB: open both on the setup screen first and start them
  // together, so neither boots from the other's saved state.
  const pageA = await openPage(browser, site.url, errors, 'A');
  const pageB = await openPage(browser, site.url, errors, 'B');
  const files = [...firmware, ...applets];
  const [a, b] = await Promise.all([startNeo(pageA, files), startNeo(pageB, files)]);
  console.log(`two tabs running (${applets.length} applets uploaded)`);
  await infraredOn(a, 'A');
  await infraredOn(b, 'B');

  const typing = [...'hello beam'].map((c, i) => [12 + i * 0.3, c === ' ' ? usage.Space : usage.letter(c)]);
  // The page sorts the applets by file name: the menu is AlphaWord Plus, Beamer, ...
  // A: battery question, AlphaWord, type, Applets > Beamer > Send File 1 (as ir_beam).
  const sideA = script(a, [[2, usage.letter('y')], [3, usage.Enter], ...typing, [16, usage.Applets],
    [17, usage.Down], [20, usage.Enter], [21, usage.Enter], [22, usage.Enter], [25, usage.Send]], 'a');
  // B: Applets > Beamer > Receive into File 1, then open File 1 in AlphaWord.
  const sideB = script(b, [[2, usage.letter('y')], [3, usage.Enter], [14, usage.Applets], [15, usage.Down],
    [18, usage.Enter], [19, usage.Down], [20, usage.Enter], [33, usage.Enter], [38, usage.Esc],
    [40, usage.Applets], [41, usage.Up], [44, usage.Enter]], 'b');
  await Promise.all([sideA, sideB]);
  await b.until(50);

  fs.mkdirSync(outDir, { recursive: true });
  await a.canvas.screenshot({ path: path.join(outDir, 'infrared-a.png') });
  await b.canvas.screenshot({ path: path.join(outDir, 'infrared-b.png') });
  const statusA = await a.status();
  const statusB = await b.status();
  console.log('A: ' + JSON.stringify(statusA));
  console.log('B: ' + JSON.stringify(statusB));
  if (!(statusB.irReceived > 0)) failures.push('B received no IR bytes');
  if (!(statusA.irReceived > 0)) failures.push('A received no IR bytes (no IrLAP answer from B)');
  // Only B's emulated Neo can hold the text: B never typed it.
  const found = await b.page.evaluate((text) => {
    const needle = new TextEncoder().encode(text);
    const heap = Module.HEAPU8;
    for (let i = heap.indexOf(needle[0]); i >= 0; i = heap.indexOf(needle[0], i + 1)) {
      let j = 1;
      while (j < needle.length && heap[i + j] === needle[j]) ++j;
      if (j === needle.length) return true;
    }
    return false;
  }, 'hello beam');
  if (!found) failures.push('"hello beam" did not reach B');
  else console.log('B received "hello beam"');
} catch (error) {
  failures.push('error: ' + (error && error.stack || error));
} finally {
  if (browser) await browser.close();
  site.close();
}

for (const error of errors) failures.push(error);
for (const failure of failures) console.error('FAIL ' + failure);
console.log(failures.length ? 'infrared page test failed' : 'infrared page test passed');
process.exit(failures.length ? 1 : 0);
