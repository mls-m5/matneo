'use strict';
// matneo web page: keeps the user's firmware and the emulator state in
// IndexedDB (IDBFS at /neo) and starts the C++ frontend once the firmware is
// there. The firmware never leaves the browser. See docs/web.md.

const firmwareDir = '/neo/firmware';
const setupBox = document.getElementById('setup');
const statusLine = document.getElementById('status');
const canvas = document.getElementById('canvas');
let started = false;

function status(text) {
  statusLine.textContent = text;
}

var Module = {
  canvas,
  print: (text) => console.log(text),
  printErr: (text) => console.warn(text),
  onRuntimeInitialized() {
    const fs = Module.FS;
    fs.mkdir('/neo');
    fs.mount(IDBFS, {}, '/neo');
    fs.syncfs(true, (error) => {
      if (error) console.error('matneo: reading IndexedDB failed', error);
      try { fs.mkdir(firmwareDir); } catch (e) { /* already there */ }
      checkFirmware();
    });
  },
};

function exists(path) {
  try { Module.FS.stat(path); return true; } catch (e) { return false; }
}

function checkFirmware() {
  if (started) return;
  if (exists(firmwareDir + '/smallos3kneorom.os3kos') && exists(firmwareDir + '/os3kneorom.os3kos')) {
    start();
  } else {
    setupBox.hidden = false;
    status('Waiting for the firmware files.');
  }
}

function start() {
  started = true;
  setupBox.hidden = true;
  status('Running. Click the screen if the keyboard does not respond.');
  Module.callMain(['--firmware', firmwareDir]);
  canvas.focus();
}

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

async function addFiles(files) {
  if (started) {
    status('The emulator is running; use "Forget firmware and state" to start over with other files.');
    return;
  }
  const skipped = [];
  const failed = [];
  for (const file of files) {
    let bytes;
    try {
      bytes = new Uint8Array(await file.arrayBuffer());
    } catch (error) {
      failed.push(file.name + ' (' + error.message + ')');
      continue;
    }
    const target = classify(file.name, bytes);
    if (target) Module.FS.writeFile(firmwareDir + '/' + target, bytes);
    else skipped.push(file.name);
  }
  const notes = [];
  if (failed.length) notes.push('Could not read: ' + failed.join(', '));
  if (skipped.length) notes.push('Not used: ' + skipped.join(', '));
  if (notes.length) status(notes.join('. '));
  Module.FS.syncfs(false, (error) => {
    if (error) console.error('matneo: saving to IndexedDB failed', error);
    checkFirmware();
  });
}

document.getElementById('files').addEventListener('change', (event) => addFiles(event.target.files));
document.addEventListener('dragover', (event) => { event.preventDefault(); setupBox.classList.add('drag'); });
document.addEventListener('dragleave', () => setupBox.classList.remove('drag'));
document.addEventListener('drop', (event) => {
  event.preventDefault();
  setupBox.classList.remove('drag');
  addFiles(event.dataTransfer.files);
});

document.getElementById('forget').addEventListener('click', () => {
  // IDBFS keeps the mount point's files in a database named after it.
  const request = indexedDB.deleteDatabase('/neo');
  request.onsuccess = request.onerror = request.onblocked = () => location.reload();
});

// All keys belong to the Neo while it runs (F1-F12, Tab, Backspace, arrows,
// Ctrl+Shift+R...): stop the browser's own actions. SDL still gets the events.
window.addEventListener('keydown', (event) => {
  if (started && !(event.target instanceof HTMLInputElement) && !(event.target instanceof HTMLButtonElement)) {
    event.preventDefault();
  }
}, true);

// Save as early as possible when the page may go away: hidden (tab switch,
// minimised, phone screen off), frozen, or closed. Writing IndexedDB is
// asynchronous, so when the browser kills the tab right away the last
// seconds can be lost; the C++ side also saves every 10 s (docs/web.md).
function saveNow() {
  if (started) Module._matneo_save();
}
document.addEventListener('visibilitychange', () => { if (document.visibilityState === 'hidden') saveNow(); });
document.addEventListener('freeze', saveNow);
window.addEventListener('pagehide', saveNow);
window.addEventListener('beforeunload', saveNow);

// Screenshots, Send text and exports: the C++ side writes the file to the
// in-memory file system and hands it over as a download.
window.matneoDownload = (name, type) => {
  const data = Module.FS.readFile(name);
  Module.FS.unlink(name);
  const link = document.createElement('a');
  link.href = URL.createObjectURL(new Blob([data], { type: type || 'image/png' }));
  link.download = name;
  link.click();
  setTimeout(() => URL.revokeObjectURL(link.href), 1000);
};
