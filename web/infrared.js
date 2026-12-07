// Infrared between browser tabs and windows of the matneo page (docs/web.md,
// docs/infrared.md). Each byte that leaves the Neo's UART 2 goes, with the
// UART's baud rate and IrDA flag, over BroadcastChannel('matneo-ir') to every
// other tab of the same origin. There matneo_ir_receive queues it and the
// emulator feeds it into UART 2 at that baud rate, so Beamer and IR Terminal
// work between two tabs as between two Neos facing each other.
//
//   MatneoInfrared.start(Module);        // once, after the module is ready
//   MatneoInfrared.setEnabled(true);     // IR on: 1 ms emulation slices
//   MatneoInfrared.onActivity(({direction, count}) => ...); // 'send' | 'receive'
//
// The C++ side calls window.matneoInfrared(byte, baud, irda) for each sent byte.
(function () {
    'use strict';

    const channelName = 'matneo-ir';
    // Tells this tab's own messages apart (another BroadcastChannel object in
    // the same tab would get them).
    const self = Math.random().toString(36).slice(2) + Date.now().toString(36);
    let module = null;
    let channel = null;
    let enabled = false;
    let outgoing = []; // [byte, baud, irda, ...] not yet posted
    let flushQueued = false;
    const listeners = [];

    function notify(direction, count) {
        for (const listener of listeners) {
            try {
                listener({direction, count});
            } catch (error) {
                console.error('matneo infrared listener:', error);
            }
        }
    }

    // One message per burst: the emulator sends many bytes within one frame.
    function flush() {
        flushQueued = false;
        if (!channel || outgoing.length === 0) return;
        const bytes = outgoing;
        outgoing = [];
        channel.postMessage({from: self, bytes});
        notify('send', bytes.length / 3);
    }

    function send(byte, baud, irda) {
        if (!enabled || !channel) return;
        outgoing.push(byte & 0xff, baud | 0, irda ? 1 : 0);
        if (!flushQueued) {
            flushQueued = true;
            setTimeout(flush, 0);
        }
    }

    function receive(event) {
        const message = event.data;
        if (!enabled || !module || !message || message.from === self || !Array.isArray(message.bytes)) return;
        const bytes = message.bytes;
        for (let i = 0; i + 2 < bytes.length; i += 3) module._matneo_ir_receive(bytes[i], bytes[i + 1], bytes[i + 2]);
        notify('receive', Math.floor(bytes.length / 3));
    }

    function setEnabled(on) {
        on = !!on;
        if (on && typeof BroadcastChannel === 'undefined') {
            console.warn('matneo infrared: this browser has no BroadcastChannel');
            on = false;
        }
        enabled = on;
        if (on && !channel) {
            channel = new BroadcastChannel(channelName);
            channel.onmessage = receive;
        } else if (!on && channel) {
            outgoing = [];
            channel.close();
            channel = null;
        }
        if (module) module._matneo_ir_enable(on ? 1 : 0);
        return enabled;
    }

    window.matneoInfrared = send;
    window.MatneoInfrared = {
        start(emscriptenModule) {
            module = emscriptenModule;
            if (enabled) module._matneo_ir_enable(1);
        },
        setEnabled,
        get enabled() {
            return enabled;
        },
        onActivity(callback) {
            listeners.push(callback);
        },
    };
})();
