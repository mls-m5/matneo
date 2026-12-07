'use strict';
// matneo USB page (web/usb.html, docs/web-usb.md): NEO Manager's jobs for a
// real Neo in the browser. WebUSB carries the bytes; the protocol is the C++
// code of matneo-usb (src/webusb_main.cpp, compiled to matneo-webusb.wasm),
// which awaits the transfers below through JSPI.

const vendorId = 0x081e;
const keyboardProduct = 0xbd04; // the Neo as a USB keyboard (Send)
const directProduct = 0xbd01;   // direct mode, NEO Manager's protocol
const $ = (id) => document.getElementById(id);

// ---- Messages ----

function log(text, kind) {
  const item = document.createElement('li');
  item.textContent = new Date().toLocaleTimeString() + '  ' + text;
  if (kind) item.className = kind;
  $('log').prepend(item);
}

function toast(text, error) {
  const element = document.createElement('div');
  element.className = 'toast' + (error ? ' error' : '');
  element.textContent = text;
  $('toasts').appendChild(element);
  setTimeout(() => element.remove(), error ? 9000 : 5000);
}

function setConnection(label, on) {
  const pill = $('pill-connection');
  pill.querySelector('b').textContent = label;
  pill.classList.toggle('on', on === true);
  pill.classList.toggle('busy', on === 'busy');
}

const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

// ---- The transport: bulk transfers of at most 8 bytes, as on real Neos ----

const neoUsb = {
  device: null,
  endpointIn: 0,
  endpointOut: 0,
  pendingIn: null, // a transferIn still running after a receive timed out
  surplus: [],     // bytes of a packet beyond what a receive asked for

  async send(bytes) {
    for (let offset = 0; offset < bytes.length; offset += 8) {
      const result = await this.device.transferOut(this.endpointOut, bytes.slice(offset, offset + 8));
      if (result.status !== 'ok') throw new Error('USB write: ' + result.status);
    }
  },

  // Up to `length` bytes; fewer on a short packet or after `timeoutMs`.
  // WebUSB cannot cancel a transfer, so one that times out is kept and its
  // data goes to the next receive.
  async receive(length, timeoutMs) {
    const data = this.surplus.splice(0, length);
    if (data.length === length) return new Uint8Array(data);
    const deadline = performance.now() + timeoutMs;
    while (data.length < length) {
      if (!this.pendingIn) this.pendingIn = this.device.transferIn(this.endpointIn, 8);
      const left = deadline - performance.now();
      if (left <= 0) break;
      let timer;
      const result = await Promise.race([
        this.pendingIn,
        new Promise((resolve) => { timer = setTimeout(() => resolve(null), left); }),
      ]);
      clearTimeout(timer);
      if (!result) break; // timeout: keep pendingIn
      this.pendingIn = null;
      if (result.status !== 'ok' || !result.data) {
        if (result.status === 'stall') await this.device.clearHalt('in', this.endpointIn).catch(() => {});
        break;
      }
      const packet = new Uint8Array(result.data.buffer, result.data.byteOffset, result.data.byteLength);
      const wanted = length - data.length;
      data.push(...packet.subarray(0, wanted));
      this.surplus.push(...packet.subarray(wanted));
      if (packet.length < 8) break; // a short packet ends the transfer
    }
    return new Uint8Array(data);
  },
};

// ---- The C++ module ----

let resolveReady;
const moduleReady = new Promise((resolve) => { resolveReady = resolve; });
var Module = {
  neoUsb,
  print: (text) => console.log(text),
  printErr: (text) => console.warn(text),
  onRuntimeInitialized: () => resolveReady(),
};

// One job at a time; each returns the parsed JSON or throws its error.
let working = false;
async function job(label, run) {
  if (working) throw new Error('Another USB job is running');
  working = true;
  document.body.classList.add('working');
  setConnection(label + '…', 'busy');
  try {
    await moduleReady;
    const result = JSON.parse(Module.UTF8ToString(await run()));
    if (result.error) throw new Error(result.error);
    return result;
  } finally {
    working = false;
    document.body.classList.remove('working');
    if (neoUsb.device) setConnection('Connected', true);
  }
}

function hex(value) {
  return value.toString(16).toUpperCase().padStart(4, '0');
}

function writeUpload(bytes) {
  Module.FS.writeFile('/upload', bytes);
  return '/upload';
}

// ---- Connecting ----

async function grantedDirectDevice() {
  const devices = await navigator.usb.getDevices();
  return devices.find((device) => device.vendorId === vendorId && device.productId === directProduct) || null;
}

// The Neo as a keyboard: the same five SET_REPORT requests as NEO Manager
// (output report, one byte $E0..$E4, to the device). It then re-enumerates
// as BD01 after about 2.6 s. Its OS ignores the switch during its first
// seconds after being plugged in (docs/usb.md), hence the wait first.
async function switchToDirectMode(device) {
  setConnection('Switching…', 'busy');
  log('The Neo is in keyboard mode; switching it to direct mode (about 8 s)');
  await sleep(4000);
  await device.open();
  if (!device.configuration) await device.selectConfiguration(1);
  let sent = 0;
  let lastError = null;
  for (const value of [0xe0, 0xe1, 0xe2, 0xe3, 0xe4]) {
    try {
      await device.controlTransferOut(
        { requestType: 'class', recipient: 'device', request: 9, value: 0x0200, index: 1 }, new Uint8Array([value]));
      sent += 1;
    } catch (error) {
      lastError = error; // the last ones can race the Neo's disconnect
    }
  }
  await device.close().catch(() => {});
  if (sent === 0 && lastError && /not allowed/i.test(lastError.message)) {
    // Chrome does not let pages send requests to a device that is only a
    // keyboard (seen on a real Neo, Chrome 158). Once in direct mode the Neo
    // is no keyboard, and the page can talk to it.
    throw new Error('The browser does not allow the switch to direct mode. Switch the Neo on the computer with '
      + '"build/matneo-usb direct" (it stays in direct mode until unplugged), then press Connect again.');
  }
  if (sent === 0) throw new Error('The Neo refused the switch to direct mode: ' + (lastError && lastError.message));
  for (let wait = 0; wait < 60; wait++) {
    const direct = await grantedDirectDevice();
    if (direct) return direct;
    await sleep(100);
  }
  return null; // there, but this page may not use it yet: a second permission
}

async function openDirect(device) {
  await device.open();
  if (!device.configuration) await device.selectConfiguration(1);
  await device.claimInterface(0);
  const endpoints = device.configuration.interfaces[0].alternate.endpoints;
  const bulkIn = endpoints.find((endpoint) => endpoint.type === 'bulk' && endpoint.direction === 'in');
  const bulkOut = endpoints.find((endpoint) => endpoint.type === 'bulk' && endpoint.direction === 'out');
  if (!bulkIn || !bulkOut) throw new Error('No bulk endpoints on the Neo');
  Object.assign(neoUsb, {
    device, endpointIn: bulkIn.endpointNumber, endpointOut: bulkOut.endpointNumber, pendingIn: null, surplus: [],
  });
  log('Connected to the Neo in direct mode', 'ok');
  const info = await job('Reading', () => Module._neo_web_info());
  showInfo(info);
  for (const id of ['files-card', 'applets-card', 'disconnect']) $(id).hidden = false;
  $('connect').hidden = true;
  $('allow-direct').hidden = true;
  $('connect-status').textContent = 'Connected. The Neo shows that it is attached; leave it plugged in while you work.';
}

async function connect() {
  let device;
  try {
    device = await navigator.usb.requestDevice({ filters: [{ vendorId }] });
  } catch (error) {
    return; // no device chosen
  }
  try {
    if (device.productId === keyboardProduct) {
      const direct = await switchToDirectMode(device);
      if (!direct) {
        setConnection('Allow direct mode', 'busy');
        $('allow-direct').hidden = false;
        $('connect-status').textContent = 'The Neo is in direct mode now and the browser needs your permission once '
          + 'more: press "Allow direct mode" and choose the AlphaSmart device again.';
        return;
      }
      device = direct;
    } else if (device.productId !== directProduct) {
      throw new Error('This AlphaSmart device (' + hex(device.productId) + ') is not a Neo');
    }
    await openDirect(device);
  } catch (error) {
    fail(error);
  }
}

async function allowDirect() {
  try {
    const device = await navigator.usb.requestDevice({ filters: [{ vendorId, productId: directProduct }] });
    await openDirect(device);
  } catch (error) {
    if (error.name !== 'NotFoundError') fail(error);
  }
}

async function disconnect() {
  try {
    await job('Leaving', () => Module._neo_web_restart());
  } catch (error) {
    log('Leaving direct mode: ' + error.message, 'error');
  }
  await neoUsb.device?.close().catch(() => {});
  forget();
  log('Disconnected; the Neo is a keyboard again');
}

function forget() {
  neoUsb.device = null;
  setConnection('Not connected', false);
  for (const id of ['files-card', 'applets-card', 'disconnect', 'allow-direct']) $(id).hidden = true;
  $('connect').hidden = false;
  $('device-info').hidden = true;
}

function fail(error) {
  log(error.message, 'error');
  toast(error.message, true);
  if (!neoUsb.device) setConnection('Not connected', false);
}

if (navigator.usb) {
  navigator.usb.addEventListener('disconnect', (event) => {
    if (event.device === neoUsb.device) {
      log('The Neo was unplugged', 'error');
      forget();
    }
  });
}

// ---- Applets ----

let installedApplets = [];

function showInfo(info) {
  $('device-info').hidden = false;
  $('device-info').textContent = info.os;
  installedApplets = info.applets;
  const list = $('applets');
  list.textContent = '';
  for (const applet of info.applets) {
    const item = document.createElement('li');
    if (!applet.present) item.className = 'removed';
    const meta = document.createElement('div');
    meta.className = 'meta';
    meta.textContent = applet.name + ' ' + applet.version + (applet.present ? '' : ' (removed)');
    const id = document.createElement('code');
    id.textContent = applet.id;
    item.append(meta, id);
    if (applet.present && applet.id !== '0000') {
      const remove = document.createElement('button');
      remove.type = 'button';
      remove.className = 'danger';
      remove.textContent = 'Remove';
      remove.dataset.job = '';
      remove.addEventListener('click', () => removeApplet(applet, remove));
      item.appendChild(remove);
    }
    list.appendChild(item);
  }
  markBundled();
}

async function refreshApplets() {
  showInfo(await job('Reading', () => Module._neo_web_info()));
}

async function removeApplet(applet, button) {
  if (button.dataset.confirm !== 'yes') {
    button.dataset.confirm = 'yes';
    button.textContent = applet.id === 'A000' ? 'Sure? All AlphaWord texts go' : 'Click again to remove';
    setTimeout(() => { button.dataset.confirm = ''; button.textContent = 'Remove'; }, 4000);
    return;
  }
  try {
    await job('Removing', () => Module._neo_web_remove_applet(parseInt(applet.id, 16)));
    log('Removed ' + applet.name, 'ok');
    await refreshApplets();
  } catch (error) {
    fail(error);
  }
}

let pendingInstall = null;

async function checkInstall(bytes, label) {
  try {
    await moduleReady;
    const path = writeUpload(bytes);
    const check = await job('Checking', () => Module.ccall('neo_web_check_applet', 'number', ['string'], [path], { async: true }));
    pendingInstall = { bytes, name: check.name, replace: Boolean(check.installed) };
    $('install-question').textContent = check.installed
      ? `${check.name} ${check.version} (ID ${check.id}) is installed already as ${check.installed.name} `
        + `${check.installed.version}. Replace it? Its files may be lost.`
      : `Install ${check.name} ${check.version} (ID ${check.id}, ${Math.round(check.size / 1024)} KiB) from ${label}?`;
    $('install-yes').textContent = check.installed ? 'Replace' : 'Install';
    $('install-confirm').hidden = false;
  } catch (error) {
    fail(error);
  }
}

async function install() {
  const request = pendingInstall;
  $('install-confirm').hidden = true;
  pendingInstall = null;
  if (!request) return;
  try {
    const path = writeUpload(request.bytes);
    await job('Installing', () => Module.ccall('neo_web_install_applet', 'number', ['string', 'number'],
                                                [path, request.replace ? 1 : 0], { async: true }));
    log('Installed ' + request.name + '; it is in the Applets menu now', 'ok');
    toast(request.name + ' installed.');
    await refreshApplets();
  } catch (error) {
    fail(error);
  }
}

async function loadBundled() {
  let list;
  try {
    const response = await fetch('applets/applets.json');
    if (!response.ok) return;
    list = await response.json();
  } catch (e) {
    return;
  }
  const element = $('bundled');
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
    button.textContent = 'Install…';
    button.dataset.job = '';
    button.addEventListener('click', async () => {
      try {
        const response = await fetch('applets/' + applet.file);
        if (!response.ok) throw new Error(response.statusText);
        checkInstall(new Uint8Array(await response.arrayBuffer()), applet.file);
      } catch (error) {
        fail(error);
      }
    });
    item.append(meta, button);
    element.appendChild(item);
  }
  markBundled();
}

function markBundled() {
  const ids = new Set(installedApplets.filter((applet) => applet.present).map((applet) => applet.id));
  for (const item of document.querySelectorAll('#bundled li[data-id]')) {
    item.classList.toggle('installed', ids.has(item.dataset.id));
  }
}

// ---- Files ----

let lastFiles = [];

function download(name, text) {
  const link = document.createElement('a');
  link.href = URL.createObjectURL(new Blob([text], { type: 'text/plain;charset=utf-8' }));
  link.download = name;
  link.click();
  setTimeout(() => URL.revokeObjectURL(link.href), 1000);
}

async function readFiles() {
  const applet = parseInt($('files-applet').value, 16);
  try {
    const result = await job('Reading files', () => Module._neo_web_read_files(applet));
    lastFiles = result.files;
    const list = $('files');
    list.textContent = '';
    for (const file of result.files) {
      const item = document.createElement('li');
      const header = document.createElement('header');
      const title = document.createElement('strong');
      title.textContent = file.name;
      const size = document.createElement('span');
      size.textContent = file.text.length + ' characters';
      const copy = document.createElement('button');
      copy.type = 'button';
      copy.textContent = 'Copy';
      copy.addEventListener('click', () => navigator.clipboard?.writeText(file.text).then(
        () => toast('Copied.'), () => toast('The browser did not allow copying.', true)));
      const save = document.createElement('button');
      save.type = 'button';
      save.textContent = 'Download';
      save.addEventListener('click', () => download(file.fileName, file.text));
      header.append(title, size, copy, save);
      const pre = document.createElement('pre');
      pre.textContent = file.text || '(empty)';
      item.append(header, pre);
      list.appendChild(item);
    }
    $('files-empty').hidden = result.files.length > 0;
    $('files-empty').textContent = result.files.length ? '' : 'This applet has no files on the Neo.';
    $('files-actions').hidden = result.files.length === 0;
    log('Read ' + result.files.length + ' files', 'ok');
  } catch (error) {
    fail(error);
  }
}

let pendingWrite = null;

async function chooseWrite(file) {
  const index = Number($('write-index').value);
  pendingWrite = { index, bytes: new Uint8Array(await file.arrayBuffer()), name: file.name };
  const known = lastFiles.find((entry) => entry.index === index);
  $('write-question').textContent = `Replace File ${index}${known ? ' ("' + known.name + '", '
    + known.text.length + ' characters)' : ''} with ${file.name}? The old text on the Neo is lost.`;
  $('write-confirm').hidden = false;
}

async function write() {
  const request = pendingWrite;
  $('write-confirm').hidden = true;
  pendingWrite = null;
  if (!request) return;
  try {
    await moduleReady;
    const path = writeUpload(request.bytes);
    const applet = parseInt($('files-applet').value, 16);
    await job('Writing', () => Module.ccall('neo_web_write_file', 'number', ['number', 'number', 'string'],
                                             [applet, request.index, path], { async: true }));
    log('Wrote ' + request.name + ' to File ' + request.index + ' and read it back', 'ok');
    toast('File ' + request.index + ' written.');
    await readFiles();
  } catch (error) {
    fail(error);
  }
}

// ---- Wiring ----

$('connect').addEventListener('click', connect);
$('allow-direct').addEventListener('click', allowDirect);
$('disconnect').addEventListener('click', disconnect);
$('read-files').addEventListener('click', readFiles);
$('read-applets').addEventListener('click', () => refreshApplets().catch(fail));
$('download-all').addEventListener('click', () => {
  const all = lastFiles.map((file) => '===== ' + file.fileName + ' =====\n' + file.text + '\n').join('');
  download('neo-files.txt', all);
});
$('write-file').addEventListener('change', (event) => {
  if (event.target.files[0]) chooseWrite(event.target.files[0]);
  event.target.value = '';
});
$('write-yes').addEventListener('click', write);
$('write-no').addEventListener('click', () => { $('write-confirm').hidden = true; pendingWrite = null; });
$('applet-file').addEventListener('change', async (event) => {
  const file = event.target.files[0];
  event.target.value = '';
  if (file) checkInstall(new Uint8Array(await file.arrayBuffer()), file.name);
});
$('install-yes').addEventListener('click', install);
$('install-no').addEventListener('click', () => { $('install-confirm').hidden = true; pendingInstall = null; });

// What this browser lacks, said plainly (Brave, for one, is Chromium but may
// have WebUSB switched off).
function checkSupport() {
  const missing = [];
  if (!window.isSecureContext) missing.push('a secure page (https:// or http://localhost)');
  if (!navigator.usb) missing.push('WebUSB (navigator.usb)');
  if (typeof WebAssembly.Suspending !== 'function') missing.push('WebAssembly JSPI (Chrome/Edge 137 or newer)');
  if (!missing.length) return;
  const brand = navigator.userAgentData?.brands?.map((entry) => entry.brand + ' ' + entry.version)
    .filter((name) => !/Not.A.Brand/i.test(name)).join(', ') || navigator.userAgent;
  $('unsupported-details').textContent = 'Missing: ' + missing.join('; ') + '. Browser: ' + brand + '.';
  $('unsupported').hidden = false;
  $('connect').disabled = true;
}
checkSupport();
loadBundled();
