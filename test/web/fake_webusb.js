// A fake WebUSB (navigator.usb) whose only device is the emulated Neo in another tab of
// the same origin (docs/web.md, "Raw USB bridge"). Two roles, one file:
//
// - installFakeWebUsb() in the tab under test (usb.html), before its scripts run
//   (puppeteer: page.evaluateOnNewDocument(source + 'installFakeWebUsb();')). It replaces
//   navigator.usb; every device call goes as a message over
//   BroadcastChannel('matneo-usb-bridge').
// - serveUsbBridge() in the emulator tab (index.html, once Module runs). It answers the
//   messages through the module's matneo_usb_bridge_* exports, which run the emulated
//   Neo until each transfer is done.
//
// requestDevice() plugs the cable in and enumerates (keyboard mode, 081E:BD04). After
// the fifth HID SET_REPORT (E0..E4) the Neo leaves the bus and comes back in direct
// mode (081E:BD01): the fake fires 'disconnect' for the old device and 'connect' for
// the new one, which getDevices() and requestDevice() then return.
'use strict';

const matneoUsbBridgeChannel = 'matneo-usb-bridge';

// ---- Emulator tab ----

function serveUsbBridge() {
  const channel = new BroadcastChannel(matneoUsbBridgeChannel);
  const M = window.Module;
  const withBuffer = (bytes, size, f) => {
    const pointer = M._malloc(Math.max(size, 1));
    try {
      if (bytes) M.HEAPU8.set(bytes, pointer);
      const result = f(pointer);
      // HEAPU8 may be a new view after memory growth: read it after the call.
      return { result, bytes: result > 0 ? Array.from(M.HEAPU8.subarray(pointer, pointer + result)) : [] };
    } finally {
      M._free(pointer);
    }
  };
  const ops = {
    plug() {
      const product = M._matneo_usb_bridge_plug();
      return { product, info: JSON.parse(M.UTF8ToString(M._matneo_usb_bridge_info())) };
    },
    control({ requestType, request, value, index, data, length }) {
      const out = !(requestType & 0x80);
      const size = out ? data.length : length;
      return withBuffer(out ? data : null, size,
        (pointer) => M._matneo_usb_bridge_control(requestType, request, value, index, pointer, size));
    },
    out({ data }) {
      return withBuffer(data, data.length, (pointer) => M._matneo_usb_bridge_out(pointer, data.length));
    },
    in({ length, timeoutMs }) {
      return withBuffer(null, length, (pointer) => M._matneo_usb_bridge_in(pointer, length, timeoutMs));
    },
    unplug() {
      M._matneo_usb_bridge_unplug();
      return {};
    },
  };
  channel.onmessage = (event) => {
    const { id, client, op, args } = event.data || {};
    if (!id || !client || !ops[op]) return;
    let reply;
    try {
      reply = { id, client, result: ops[op](args || {}) };
      // window.matneoUsbBridgeLog = true logs every call (console of the emulator tab).
      if (window.matneoUsbBridgeLog) {
        const r = reply.result;
        console.log(`usb bridge ${op} ${JSON.stringify(args && args.data || args)} -> ${JSON.stringify(r.bytes ? [r.result, r.bytes] : r)}`);
      }
    } catch (error) {
      reply = { id, client, error: String(error && error.message || error) };
    }
    channel.postMessage(reply);
  };
  window.matneoUsbBridgeServing = true;
  return channel;
}

// ---- Tab under test ----

function installFakeWebUsb() {
  const channel = new BroadcastChannel(matneoUsbBridgeChannel);
  const client = Math.random().toString(36).slice(2);
  const pending = new Map();
  let nextId = 1;
  channel.onmessage = (event) => {
    const message = event.data || {};
    if (message.client !== client || !pending.has(message.id) || !('result' in message || 'error' in message)) return;
    const { resolve, reject } = pending.get(message.id);
    pending.delete(message.id);
    if ('error' in message) reject(new Error('USB bridge: ' + message.error));
    else resolve(message.result);
  };
  // One request at a time, in order, as the emulator handles them.
  let queue = Promise.resolve();
  const call = (op, args) => {
    const run = () => new Promise((resolve, reject) => {
      const id = nextId++;
      pending.set(id, { resolve, reject });
      channel.postMessage({ id, client, op, args });
    });
    const result = queue.then(run, run);
    queue = result.catch(() => {});
    return result;
  };
  const bytesOf = (data) => {
    if (data === undefined || data === null) return [];
    if (ArrayBuffer.isView(data)) return Array.from(new Uint8Array(data.buffer, data.byteOffset, data.byteLength));
    return Array.from(new Uint8Array(data));
  };
  const dataView = (bytes) => new DataView(new Uint8Array(bytes).buffer);
  const disconnected = () => new DOMException('The device was disconnected.', 'NetworkError');
  const types = { standard: 0, class: 1, vendor: 2 };
  const recipients = { device: 0, interface: 1, endpoint: 2, other: 3 };
  const requestTypeOf = (setup, deviceToHost) =>
    (deviceToHost ? 0x80 : 0) | (types[setup.requestType] << 5) | recipients[setup.recipient];

  class FakeUsbDevice {
    constructor(product, info) {
      const endpoints = info.endpoints.map((e) => ({
        endpointNumber: e.address & 0x0f,
        direction: e.address & 0x80 ? 'in' : 'out',
        type: ['control', 'isochronous', 'bulk', 'interrupt'][e.attributes & 3],
        packetSize: e.maxPacket,
      }));
      const alternate = {
        alternateSetting: 0, interfaceClass: info.interfaceClass, interfaceSubclass: 0, interfaceProtocol: 0,
        interfaceName: null, endpoints,
      };
      this._interface = { interfaceNumber: 0, alternate, alternates: [alternate], claimed: false };
      this._configuration = { configurationValue: 1, configurationName: null, interfaces: [this._interface] };
      this.vendorId = info.vendor;
      this.productId = product;
      this.manufacturerName = 'AlphaSmart, Inc.';
      this.productName = product === 0xbd01 ? 'AlphaSmart Neo (direct)' : 'AlphaSmart Neo';
      this.serialNumber = '';
      this.usbVersionMajor = 1;
      this.usbVersionMinor = 1;
      this.deviceClass = 0;
      this.opened = false;
      this.gone = false;
      this._selected = false;
    }
    // null until selectConfiguration, as Chrome reports a device it has not configured.
    get configuration() { return this._selected ? this._configuration : null; }
    get configurations() { return [this._configuration]; }
    check() {
      if (this.gone) throw disconnected();
      if (!this.opened) throw new DOMException('The device must be opened first.', 'InvalidStateError');
    }
    async open() {
      if (this.gone) throw disconnected();
      this.opened = true;
    }
    async close() {
      this.opened = false;
      this._interface.claimed = false;
    }
    async forget() { await this.close(); }
    async reset() { this.check(); }
    async selectConfiguration(value) {
      this.check();
      if (value !== 1) throw new DOMException('Configuration not found.', 'NotFoundError');
      this._selected = true;
    }
    async claimInterface(number) {
      this.check();
      if (number !== 0) throw new DOMException('Interface not found.', 'NotFoundError');
      this._interface.claimed = true;
    }
    async releaseInterface() { this._interface.claimed = false; }
    async selectAlternateInterface() { this.check(); }
    async clearHalt() { this.check(); }
    async controlTransferOut(setup, data) {
      this.check();
      const bytes = bytesOf(data);
      const requestType = requestTypeOf(setup, false);
      const reply = await call('control', { requestType, request: setup.request, value: setup.value,
        index: setup.index, data: bytes });
      if (reply.result < 0) return { status: 'stall', bytesWritten: 0 };
      // HID SET_REPORT E4, the last of the five: the Neo switches to direct mode.
      if ((requestType & 0x60) === 0x20 && setup.request === 9 && bytes.length === 1 && bytes[0] === 0xe4) {
        usb.reenumerate(this);
      }
      return { status: 'ok', bytesWritten: bytes.length };
    }
    async controlTransferIn(setup, length) {
      this.check();
      const reply = await call('control', { requestType: requestTypeOf(setup, true), request: setup.request,
        value: setup.value, index: setup.index, length });
      if (reply.result < 0) return { status: 'stall', data: dataView([]) };
      return { status: 'ok', data: dataView(reply.bytes) };
    }
    async transferOut(endpoint, data) {
      this.check();
      const bytes = bytesOf(data);
      const reply = await call('out', { data: bytes });
      if (this.gone) throw disconnected();
      if (reply.result < 0) return { status: 'stall', bytesWritten: 0 };
      return { status: 'ok', bytesWritten: bytes.length };
    }
    // Waits like a real transfer: until data comes, the device goes or it is closed.
    async transferIn(endpoint, length) {
      for (;;) {
        this.check();
        const reply = await call('in', { length, timeoutMs: 250 });
        if (this.gone) throw disconnected();
        if (reply.result >= 0) return { status: 'ok', data: dataView(reply.bytes) };
      }
    }
  }

  class FakeUsb extends EventTarget {
    constructor() {
      super();
      this.onconnect = null;
      this.ondisconnect = null;
      this.device = null;
      this.plugging = null;
    }
    fire(type, device) {
      const event = new Event(type);
      event.device = device;
      this.dispatchEvent(event);
      const handler = this['on' + type];
      if (typeof handler === 'function') handler.call(this, event);
    }
    async plug() {
      const { product, info } = await call('plug', {});
      if (!product || !info) return null;
      this.device = new FakeUsbDevice(product, info);
      return this.device;
    }
    reenumerate(old) {
      this.plugging = (async () => {
        old.gone = true;
        old.opened = false;
        this.device = null;
        this.fire('disconnect', old);
        const device = await this.plug();
        if (device) this.fire('connect', device);
        return device;
      })();
      this.plugging.finally(() => { this.plugging = null; });
    }
    async getDevices() {
      return this.device && !this.device.gone ? [this.device] : [];
    }
    async requestDevice(options = {}) {
      const filters = options.filters || [];
      if (filters.length && !filters.some((f) => f.vendorId === undefined || f.vendorId === 0x081e)) {
        throw new DOMException('No device selected.', 'NotFoundError');
      }
      if (this.plugging) await this.plugging;
      const device = this.device && !this.device.gone ? this.device : await this.plug();
      if (!device) throw new DOMException('No device selected.', 'NotFoundError');
      return device;
    }
  }

  const usb = new FakeUsb();
  Object.defineProperty(Navigator.prototype, 'usb', { configurable: true, get: () => usb });
  window.matneoFakeUsb = usb;
  return usb;
}
