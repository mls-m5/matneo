'use strict';
// matneo web page (docs/web.md): keeps the user's firmware and the emulator
// state in IndexedDB (IDBFS at /neo), starts the C++ frontend once the
// firmware is there, and drives it through the exported functions:
// matneo_key, matneo_command, matneo_import, matneo_install, matneo_status,
// matneo_save. The firmware never leaves the browser.

let firmwareDir = '/neo/firmware';
let statePath = '/neo/neo.state';
// Each open tab is its own Neo: the first one uses neo.state, a second tab
// (while the first runs) neo-2.state and so on, held with a Web Lock so two
// tabs never write the same state. Two tabs can beam to each other over IR.
let neoNumber = 1;

async function claimNeo() {
  if (!navigator.locks) return;
  for (let number = 1; number <= 8; number++) {
    const claimed = await new Promise((resolve) => {
      navigator.locks.request('matneo-neo-' + number, { ifAvailable: true }, (lock) => {
        resolve(Boolean(lock));
        return lock ? new Promise(() => {}) : undefined; // held while the page lives
      });
    });
    if (claimed) {
      neoNumber = number;
      return;
    }
  }
}
const $ = (id) => document.getElementById(id);
const canvas = $('canvas');
let started = false;
let restoring = false; // a restored state is being written: do not save over it

// ---- Settings (localStorage, a per-viewer convenience) ----

const settings = Object.assign(
  { layout: 'us', keyboard: true, lcd: 'classic', grid: true, tab: 'device', infrared: false },
  (() => { try { return JSON.parse(localStorage.getItem('matneo-settings')) || {}; } catch (e) { return {}; } })());

function storeSettings() {
  try { localStorage.setItem('matneo-settings', JSON.stringify(settings)); } catch (e) { /* private mode */ }
}

function applySettings() {
  document.body.classList.toggle('show-keyboard', settings.keyboard);
  document.body.classList.toggle('grid', settings.grid);
  document.body.dataset.lcd = settings.lcd;
  $('layout').value = settings.layout;
  $('show-keyboard').checked = settings.keyboard;
  $('lcd-style').value = settings.lcd;
  $('pixel-grid').checked = settings.grid;
  if (keyboard) keyboard.setLayout(settings.layout);
}

// ---- Toasts ----

function toast(text, error) {
  const element = document.createElement('div');
  element.className = 'toast' + (error ? ' error' : '');
  element.textContent = text;
  $('toasts').appendChild(element);
  setTimeout(() => element.remove(), error ? 9000 : 5000);
}

// Messages from the C++ side worth showing ("matneo: ..." on stderr).
function emulatorMessage(text) {
  console.warn(text);
  if (!text.startsWith('matneo: ')) return;
  const message = text.slice(8);
  if (/^(state loaded|firmware loaded|USB cable plugged|USB cable unplugged|screenshot|printer)/.test(message)) return;
  if (/^cannot load the firmware/.test(message)) {
    showSetup('The firmware could not be loaded: ' + message);
    return;
  }
  toast(message.charAt(0).toUpperCase() + message.slice(1),
        /fail|cannot|did not|refused|not a SmartApplet/.test(message));
}

// ---- The emulator module ----

var Module = {
  canvas,
  print: (text) => console.log(text),
  printErr: emulatorMessage,
  onRuntimeInitialized() {
    const fs = Module.FS;
    const synced = (populate) => new Promise((resolve) => fs.syncfs(populate, (error) => {
      if (error) console.error('matneo: syncing IndexedDB failed', error);
      resolve();
    }));
    (async () => {
      await claimNeo();
      fs.mkdir('/neo');
      fs.mount(IDBFS, {}, '/neo');
      await synced(true);
      try { fs.mkdir('/neo/firmware'); } catch (e) { /* already there */ }
      if (neoNumber > 1) {
        // A second Neo: IDBFS writes a whole mount back, so this tab must not
        // keep /neo (Neo 1's state) mounted. It copies the firmware into
        // memory and keeps its own state in its own database, /neo-N.
        fs.mkdir('/firmware');
        for (const name of fs.readdir('/neo/firmware')) {
          if (name !== '.' && name !== '..') fs.writeFile('/firmware/' + name, fs.readFile('/neo/firmware/' + name));
        }
        fs.unmount('/neo');
        firmwareDir = '/firmware';
        const own = '/neo-' + neoNumber;
        fs.mkdir(own);
        fs.mount(IDBFS, {}, own);
        await synced(true);
        statePath = own + '/neo.state';
        const pill = $('pill-neo');
        pill.hidden = false;
        pill.querySelector('b').textContent = 'Neo ' + neoNumber;
        document.title = 'matneo – Neo ' + neoNumber;
      }
      checkFirmware();
    })();
  },
};

function exists(path) {
  try { Module.FS.stat(path); return true; } catch (e) { return false; }
}

function hasFirmware() {
  return exists(firmwareDir + '/smallos3kneorom.os3kos') && exists(firmwareDir + '/os3kneorom.os3kos');
}

// AlphaWord Plus (applet ID $A000) among the firmware files. Without any
// applet the OS starts in "Updater Mode" ("Attach an Updater cable").
function hasAlphaWord() {
  let names = [];
  try { names = Module.FS.readdir(firmwareDir).filter((name) => name.endsWith('.os3kapp')); } catch (e) { return false; }
  return names.some((name) => {
    const bytes = Module.FS.readFile(firmwareDir + '/' + name);
    return bytes.length > 0x16 && bytes[0x14] === 0xa0 && bytes[0x15] === 0x00;
  });
}

let startWithoutAlphaWord = false;

function checkFirmware() {
  if (started) return;
  // A saved state already has its applets in the flash.
  if (hasFirmware() && (exists(statePath) || hasAlphaWord() || startWithoutAlphaWord)) start();
  else showSetup();
}

function showSetup(error) {
  document.body.dataset.state = 'setup';
  $('setup').hidden = false;
  listFirmware();
  if (error) toast(error, true);
}

function start() {
  started = true;
  $('setup').hidden = true;
  document.body.dataset.state = 'running';
  Module.callMain(['--firmware', firmwareDir, '--state', statePath, '--scale', '1']);
  canvas.focus();
  setInterval(updateStatus, 250);
  loadBundledApplets();
  setTimeout(refreshApplets, 500);
  if (window.MatneoInfrared) {
    MatneoInfrared.start(Module);
    MatneoInfrared.setEnabled(settings.infrared);
    MatneoInfrared.onActivity(({ direction }) => {
      const pill = $('pill-ir');
      pill.classList.add('busy');
      pill.querySelector('b').textContent = direction === 'send' ? 'IR ↑' : 'IR ↓';
      clearTimeout(irTimer);
      irTimer = setTimeout(() => { pill.classList.remove('busy'); pill.querySelector('b').textContent = 'IR'; }, 600);
    });
  }
}

// ---- Firmware files ----

function text(bytes, offset, length) {
  return String.fromCharCode(...bytes.subarray(offset, offset + length));
}

// Decides by content, not only by name, where a file belongs.
function classify(name, bytes) {
  const signature = bytes.length >= 4 ? ((bytes[0] << 24) | (bytes[1] << 16) | (bytes[2] << 8) | bytes[3]) >>> 0 : 0;
  if (signature === 0xc0ffeead) {
    const id = (bytes[0x14] << 8) | bytes[0x15];
    if (id === 0) return null; // the System dump read from a device: not an applet
    return name.toLowerCase().replace(/\.os3kapp$/i, '') + '.os3kapp';
  }
  if (bytes.length > 0x412 && text(bytes, 0x400, 18) === 'OS 3KNeo Small ROM') return 'smallos3kneorom.os3kos';
  if (bytes.length > 0x60000 && text(bytes, 6, 12) === 'System 3 Neo') return 'os3kneorom.os3kos';
  return null;
}

let skippedFiles = [];

function listFirmware() {
  const list = $('found');
  list.textContent = '';
  const add = (label, className) => {
    const item = document.createElement('li');
    item.textContent = label;
    if (className) item.className = className;
    list.appendChild(item);
  };
  for (const name of ['smallos3kneorom.os3kos', 'os3kneorom.os3kos']) {
    add(name + (exists(firmwareDir + '/' + name) ? '' : ' (missing)'), exists(firmwareDir + '/' + name) ? '' : 'missing');
  }
  const alphaWord = hasAlphaWord();
  add('AlphaWord Plus (alphawordplus*.os3kapp)' + (alphaWord ? '' : ' (missing)'), alphaWord ? '' : 'missing');
  let applets = [];
  try { applets = Module.FS.readdir(firmwareDir).filter((name) => name.endsWith('.os3kapp')); } catch (e) { /* none */ }
  if (applets.length) add(applets.length + ' applet' + (applets.length === 1 ? '' : 's') + ' in all');
  for (const name of skippedFiles) add(name + ' (not used)', 'skipped');
  $('start-anyway').hidden = !(hasFirmware() && !alphaWord);
}

async function addFirmwareFiles(files) {
  if (started) return;
  for (const file of files) {
    let bytes;
    try {
      bytes = new Uint8Array(await file.arrayBuffer());
    } catch (error) {
      toast('Could not read ' + file.name + ': ' + error.message, true);
      continue;
    }
    const target = classify(file.name, bytes);
    if (target) Module.FS.writeFile(firmwareDir + '/' + target, bytes);
    else skippedFiles.push(file.name);
  }
  listFirmware();
  Module.FS.syncfs(false, (error) => {
    if (error) console.error('matneo: saving to IndexedDB failed', error);
    checkFirmware();
  });
}

$('firmware-files').addEventListener('change', (event) => addFirmwareFiles(event.target.files));
$('start-anyway').addEventListener('click', () => {
  startWithoutAlphaWord = true;
  checkFirmware();
});
document.addEventListener('dragover', (event) => {
  event.preventDefault();
  $('drop').classList.add('drag');
});
document.addEventListener('dragleave', () => $('drop').classList.remove('drag'));
document.addEventListener('drop', (event) => {
  event.preventDefault();
  $('drop').classList.remove('drag');
  const files = Array.from(event.dataTransfer.files);
  if (!started) {
    addFirmwareFiles(files);
  } else if (files.length === 1 && /\.os3kapp$/i.test(files[0].name)) {
    installFile(files[0]);
  } else if (files.length === 1 && /\.txt$/i.test(files[0].name)) {
    importFile(files[0]);
  }
});

// ---- Commands ----

// USB jobs and resets run synchronously inside the call: show the busy
// overlay first and let the browser paint it.
function command(letter, busyText) {
  if (!started) return;
  if (!busyText) {
    Module._matneo_command(letter.charCodeAt(0));
    updateStatus();
    return;
  }
  busy(busyText, () => Module._matneo_command(letter.charCodeAt(0)));
}

function busy(label, work) {
  $('busy-text').textContent = label;
  $('busy').hidden = false;
  requestAnimationFrame(() => setTimeout(() => {
    try { work(); } finally {
      $('busy').hidden = true;
      updateStatus();
    }
  }, 0));
}

const busyLabels = { E: 'Exporting over USB…', U: 'USB cable…' };

for (const button of document.querySelectorAll('[data-command]')) {
  button.addEventListener('click', () => {
    const letter = button.dataset.command;
    command(letter, busyLabels[letter]);
    canvas.focus();
  });
}
$('power').addEventListener('click', () => command('P'));
$('usb-switch').addEventListener('click', () => command('U', lastStatus.usb === 'unplugged' ? 'Plugging in…' : null));
$('printer-switch').addEventListener('click', () => command('L'));
let irTimer = 0;
$('ir-switch').addEventListener('click', () => {
  settings.infrared = !settings.infrared;
  storeSettings();
  if (started && window.MatneoInfrared) MatneoInfrared.setEnabled(settings.infrared);
  updateStatus();
});

function toggleFullscreen() {
  const device = $('device');
  if (document.fullscreenElement) document.exitFullscreen();
  else device.requestFullscreen?.().catch(() => toast('Fullscreen is not allowed here.', true));
}
$('fullscreen').addEventListener('click', toggleFullscreen);

async function writeTemporary(file, name) {
  const bytes = new Uint8Array(await file.arrayBuffer());
  try { Module.FS.mkdir('/upload'); } catch (e) { /* there */ }
  const path = '/upload/' + name;
  Module.FS.writeFile(path, bytes);
  return path;
}

async function importFile(file) {
  const slot = Number($('import-slot').value);
  const path = await writeTemporary(file, 'import.txt');
  busy('Importing into File ' + slot + '…', () => {
    Module.ccall('matneo_import', null, ['number', 'string'], [slot, path]);
    Module.FS.unlink(path);
  });
}

function installImage(path, name) {
  busy('Installing ' + name + '…', () => {
    Module.ccall('matneo_install', null, ['string'], [path]);
    Module.FS.unlink(path);
    refreshApplets();
  });
}

// The applets in the Neo's flash, and the bundled ones marked as installed.
let bundled = [];
function refreshApplets() {
  if (!started || !Module._matneo_applets) return;
  let installed = [];
  try { installed = JSON.parse(Module.UTF8ToString(Module._matneo_applets())); } catch (e) { return; }
  const ids = new Set(installed.map((applet) => applet.id));
  for (const item of document.querySelectorAll('#applet-list li[data-id]')) {
    const present = ids.has(item.dataset.id);
    item.classList.toggle('installed', present);
    item.querySelector('button').textContent = present ? 'Reinstall' : 'Install';
  }
  const list = $('installed-list');
  list.textContent = '';
  for (const applet of installed) {
    const item = document.createElement('li');
    item.textContent = applet.name;
    const id = document.createElement('code');
    id.textContent = applet.id;
    item.appendChild(id);
    list.appendChild(item);
  }
}

async function installFile(file) {
  installImage(await writeTemporary(file, 'applet.os3kapp'), file.name);
}

$('import-file').addEventListener('change', (event) => {
  if (event.target.files[0]) importFile(event.target.files[0]);
  event.target.value = '';
});
$('applet-file').addEventListener('change', (event) => {
  if (event.target.files[0]) installFile(event.target.files[0]);
  event.target.value = '';
});

// Our own applets, built with the page (site/applets/applets.json).
async function loadBundledApplets() {
  let list;
  try {
    const response = await fetch('applets/applets.json');
    if (!response.ok) return;
    list = await response.json();
  } catch (e) {
    return;
  }
  const element = $('applet-list');
  element.textContent = '';
  for (const applet of list) {
    const item = document.createElement('li');
    item.dataset.id = applet.id;
    const meta = document.createElement('div');
    meta.className = 'meta';
    const name = document.createElement('strong');
    name.textContent = applet.name;
    const description = document.createElement('span');
    description.textContent = applet.description + ' · v' + applet.version;
    meta.append(name, description);
    const button = document.createElement('button');
    button.type = 'button';
    button.textContent = 'Install';
    button.dataset.usb = '';
    button.addEventListener('click', async () => {
      try {
        const response = await fetch('applets/' + applet.file);
        if (!response.ok) throw new Error(response.statusText);
        try { Module.FS.mkdir('/upload'); } catch (e) { /* there */ }
        const path = '/upload/' + applet.file;
        Module.FS.writeFile(path, new Uint8Array(await response.arrayBuffer()));
        installImage(path, applet.name);
      } catch (error) {
        toast('Could not load ' + applet.name + ': ' + error.message, true);
      }
    });
    item.append(meta, button);
    element.appendChild(item);
  }
  refreshApplets();
}

// ---- Status ----

let lastStatus = { power: false, usb: 'unplugged', busy: false, printer: false };
let lastSample = null;

function setPill(id, on, label) {
  const pill = $(id);
  pill.classList.toggle('on', on);
  if (label !== undefined) pill.querySelector('b').textContent = label;
}

function updateStatus() {
  if (!started || !Module._matneo_status) return;
  let status;
  try { status = JSON.parse(Module.UTF8ToString(Module._matneo_status())); } catch (e) { return; }
  if (!('power' in status)) return;
  lastStatus = status;
  setPill('pill-power', status.power, status.power ? 'On' : 'Off');
  $('led').classList.toggle('on', status.power);
  // The OS does not take keys yet (C++ watches for its first IDLE message after a restart).
  $('starting').hidden = status.ready !== false || !$('busy').hidden;
  const usbLabel = { unplugged: 'USB', plugged: 'USB plugged', keyboard: 'USB keyboard' }[status.usb];
  setPill('pill-usb', status.usb !== 'unplugged', usbLabel);
  $('pill-printer').hidden = !status.printer;
  setPill('pill-printer', status.printer);
  $('usb-switch').setAttribute('aria-checked', String(status.usb !== 'unplugged'));
  $('printer-switch').setAttribute('aria-checked', String(status.printer));
  $('ir-switch').setAttribute('aria-checked', String(settings.infrared));
  $('pill-ir').hidden = !settings.infrared;
  setPill('pill-ir', settings.infrared);
  const now = performance.now();
  if (lastSample && now - lastSample.time > 900) {
    const ratio = (status.cycles - lastSample.cycles) / ((now - lastSample.time) / 1000) / 33161216;
    $('pill-speed').querySelector('b').textContent = Math.round(ratio * 100) + ' %';
    lastSample = { time: now, cycles: status.cycles };
  } else if (!lastSample) {
    lastSample = { time: now, cycles: status.cycles };
  }
}

// ---- Output: Send text, exports, print jobs, screenshots ----

let unseen = 0;
const kindLabels = { send: 'Send', export: 'Export', print: 'Print', screenshot: 'Screenshot' };

function download(name, blob) {
  const link = document.createElement('a');
  link.href = URL.createObjectURL(blob);
  link.download = name;
  link.click();
  setTimeout(() => URL.revokeObjectURL(link.href), 1000);
}

// Called by the C++ side with a file it wrote to the in-memory file system.
window.matneoFile = (name, type, kind) => {
  const data = Module.FS.readFile(name);
  Module.FS.unlink(name);
  const blob = new Blob([data], { type });
  if (kind === 'screenshot') download(name, blob);
  const item = document.createElement('li');
  const header = document.createElement('header');
  const badge = document.createElement('span');
  badge.className = 'kind';
  badge.textContent = kindLabels[kind] || kind;
  const title = document.createElement('strong');
  title.textContent = name;
  header.append(badge, title);
  if (type.startsWith('text/')) {
    const content = new TextDecoder().decode(data);
    const copy = document.createElement('button');
    copy.type = 'button';
    copy.textContent = 'Copy';
    copy.addEventListener('click', () => navigator.clipboard?.writeText(content).then(
      () => toast('Copied.'), () => toast('The browser did not allow copying.', true)));
    header.appendChild(copy);
    const pre = document.createElement('pre');
    pre.textContent = content;
    item.append(header, pre);
  } else {
    const image = document.createElement('img');
    image.src = URL.createObjectURL(blob);
    image.alt = 'Screenshot';
    item.append(header, image);
  }
  const save = document.createElement('button');
  save.type = 'button';
  save.textContent = 'Download';
  save.addEventListener('click', () => download(name, blob));
  header.appendChild(save);
  $('outputs').prepend(item);
  $('output-empty').hidden = true;
  if (currentTab !== 'output') {
    unseen += 1;
    $('output-badge').textContent = unseen;
    $('output-badge').hidden = false;
  }
  if (kind === 'send') toast('The Neo sent ' + data.length + ' characters (see Output).');
  if (kind === 'export') toast('Files exported (see Output).');
  if (kind === 'print') toast('The Neo printed a page (see Output).');
};
window.matneoDownload = (name, type) => window.matneoFile(name, type || 'image/png', 'file');

// ---- Tabs ----

let currentTab = 'device';
function showTab(name) {
  currentTab = name;
  for (const button of document.querySelectorAll('[role="tab"]')) {
    button.setAttribute('aria-selected', String(button.dataset.tab === name));
  }
  for (const tab of document.querySelectorAll('.tab')) tab.hidden = tab.dataset.tab !== name;
  if (name === 'applets') refreshApplets();
  if (name === 'output') {
    unseen = 0;
    $('output-badge').hidden = true;
  }
  settings.tab = name;
  storeSettings();
}
for (const button of document.querySelectorAll('[role="tab"]')) {
  button.addEventListener('click', () => showTab(button.dataset.tab));
}

// ---- Settings tab ----

$('layout').addEventListener('change', (event) => { settings.layout = event.target.value; storeSettings(); applySettings(); });
$('show-keyboard').addEventListener('change', (event) => { settings.keyboard = event.target.checked; storeSettings(); applySettings(); });
$('lcd-style').addEventListener('change', (event) => { settings.lcd = event.target.value; storeSettings(); applySettings(); });
$('pixel-grid').addEventListener('change', (event) => { settings.grid = event.target.checked; storeSettings(); applySettings(); });

$('backup').addEventListener('click', () => {
  if (!started) return;
  Module._matneo_save();
  if (!exists(statePath)) {
    toast('Nothing saved yet.', true);
    return;
  }
  const stamp = new Date().toISOString().slice(0, 19).replace(/[-:T]/g, '');
  download('matneo-' + stamp + '.state', new Blob([Module.FS.readFile(statePath)]));
});

$('restore').addEventListener('change', async (event) => {
  const file = event.target.files[0];
  event.target.value = '';
  if (!file) return;
  const bytes = new Uint8Array(await file.arrayBuffer());
  if (text(bytes, 0, 8) !== 'MATNEO1\n') {
    toast(file.name + ' is not a matneo state file.', true);
    return;
  }
  restoring = true;
  Module.FS.writeFile(statePath, bytes);
  Module.FS.syncfs(false, () => location.reload());
});

$('forget').addEventListener('click', () => {
  const button = $('forget');
  if (button.dataset.confirm !== 'yes') {
    button.dataset.confirm = 'yes';
    button.textContent = 'Click again: all files on the Neo are lost';
    setTimeout(() => { button.dataset.confirm = ''; button.textContent = 'Forget firmware and state'; }, 4000);
    return;
  }
  restoring = true;
  // IDBFS keeps the mount point's files in a database named after it.
  // Neo 1 is /neo, further tabs' Neos /neo-2 ... /neo-8.
  const names = ['/neo'];
  for (let number = 2; number <= 8; number++) names.push('/neo-' + number);
  let left = names.length;
  for (const name of names) {
    const request = indexedDB.deleteDatabase(name);
    request.onsuccess = request.onerror = request.onblocked = () => { if (--left === 0) location.reload(); };
  }
});

// ---- Keyboard ----

let keyboard = null;
if (window.NeoKeyboard) {
  const style = document.createElement('style');
  style.textContent = NeoKeyboard.css;
  document.head.appendChild(style);
  keyboard = NeoKeyboard.create($('keyboard'), {
    onKey(usage, down) {
      if (started) Module._matneo_key(usage, down ? 1 : 0);
    },
  });
}

function isFormField(target) {
  return target instanceof HTMLInputElement || target instanceof HTMLSelectElement ||
         target instanceof HTMLTextAreaElement;
}

// All keys belong to the Neo while it runs (F1-F12, Tab, Backspace, arrows,
// Ctrl+Shift+R...): stop the browser's own actions. SDL still gets the events.
// Ctrl+Shift+F is fullscreen of the device, done here.
window.addEventListener('keydown', (event) => {
  if (!started || isFormField(event.target)) return;
  if (event.ctrlKey && event.shiftKey && event.code === 'KeyF') toggleFullscreen();
  event.preventDefault();
  if (keyboard && !event.repeat) keyboard.setPressed(NeoKeyboard.usageForCode(event.code), true);
}, true);
window.addEventListener('keyup', (event) => {
  if (keyboard) keyboard.setPressed(NeoKeyboard.usageForCode(event.code), false);
}, true);
window.addEventListener('blur', () => keyboard?.releaseAll());

// Save as early as possible when the page may go away: hidden (tab switch,
// minimised, phone screen off), frozen, or closed. Writing IndexedDB is
// asynchronous, so when the browser kills the tab right away the last
// seconds can be lost; the C++ side also saves every 10 s (docs/web.md).
function saveNow() {
  if (started && !restoring) Module._matneo_save();
}
document.addEventListener('visibilitychange', () => { if (document.visibilityState === 'hidden') saveNow(); });
document.addEventListener('freeze', saveNow);
window.addEventListener('pagehide', saveNow);
window.addEventListener('beforeunload', saveNow);

applySettings();
showTab(settings.tab || 'device');
