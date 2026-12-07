// web/infrared.js in Node: two "tabs" (separate VM contexts with their own
// window) beam bytes to each other over BroadcastChannel. The emulator module
// is a fake that records the exported calls.
'use strict';
const assert = require('assert');
const fs = require('fs');
const vm = require('vm');

const source = fs.readFileSync(process.argv[2], 'utf8');

function tab() {
    const module = {enabled: [], received: []};
    module._matneo_ir_enable = (on) => module.enabled.push(on);
    module._matneo_ir_receive = (byte, baud, irda) => module.received.push([byte, baud, irda]);
    const window = {};
    vm.runInNewContext(source, {window, BroadcastChannel, setTimeout, console, Math, Date, Array});
    return {window, module, ir: window.MatneoInfrared};
}

const settle = () => new Promise((resolve) => setTimeout(resolve, 50));

(async () => {
    const a = tab();
    const b = tab();
    const c = tab(); // stays off
    const activity = [];
    a.ir.onActivity((event) => activity.push(['a', event.direction, event.count]));
    b.ir.onActivity((event) => activity.push(['b', event.direction, event.count]));
    a.ir.start(a.module);
    a.ir.setEnabled(true);
    b.ir.setEnabled(true); // enabled before start: start passes it on
    b.ir.start(b.module);
    c.ir.start(c.module);
    assert.deepStrictEqual(a.module.enabled, [1]);
    assert.deepStrictEqual(b.module.enabled, [1]);

    for (const byte of [0xc0, 0x01, 0xc1]) a.window.matneoInfrared(byte, 9600, 1);
    await settle();
    assert.deepStrictEqual(b.module.received, [[0xc0, 9600, 1], [0x01, 9600, 1], [0xc1, 9600, 1]]);
    assert.deepStrictEqual(a.module.received, [], 'a tab does not receive its own bytes');
    assert.deepStrictEqual(c.module.received, [], 'a tab with IR off receives nothing');
    assert.deepStrictEqual(activity, [['a', 'send', 3], ['b', 'receive', 3]]);

    b.window.matneoInfrared(0x55, 115200, 0);
    await settle();
    assert.deepStrictEqual(a.module.received, [[0x55, 115200, 0]]);

    a.ir.setEnabled(false);
    assert.deepStrictEqual(a.module.enabled, [1, 0]);
    b.window.matneoInfrared(0x66, 9600, 1);
    a.window.matneoInfrared(0x77, 9600, 1); // off: not sent
    await settle();
    assert.strictEqual(a.module.received.length, 1);
    assert.strictEqual(b.module.received.length, 3);
    b.ir.setEnabled(false);
    console.log('infrared.js: ok');
})().catch((error) => {
    console.error(error);
    process.exit(1);
});
