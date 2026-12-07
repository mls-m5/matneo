// On-screen AlphaSmart Neo 2 keyboard for the web page (docs/web.md).
//
//   const kb = NeoKeyboard.create(container, { onKey(usage, down) { ... } });
//   kb.setPressed(usage, down);   // highlight, e.g. on physical keydown/keyup
//   kb.setLayout('us' | 'sv');    // key cap labels for the PC layout
//   NeoKeyboard.usageForCode(event.code)  // KeyboardEvent.code -> HID usage (0: none)
//   NeoKeyboard.css               // the style sheet; the page injects it once
//
// Every key carries the HID usage from src/keymap.cpp (Applets 0x48, Send 0x49). The
// on/off key is not in the matrix and has no key here. Shift, Ctrl, Option and Command
// are sticky: a click latches them until the next other key is released.
(function () {
  'use strict';

  const MODIFIERS = new Set([0xe0, 0xe1, 0xe2, 0xe3, 0xe5]);

  // PC keys without a Neo key of their own, shown on the nearest Neo key (keymap.cpp aliases).
  const ALIASES = { 0xe4: 0xe0, 0xe6: 0xe2, 0xe7: 0xe3, 0x58: 0x48, 0x65: 0x48 };

  // Key cap labels by usage: [normal, shift] for 'us' and 'sv'. Letters are upper case only.
  const PUNCTUATION = {
    0x35: [['`', '~'], ['§', '½']],
    0x1e: [['1', '!'], ['1', '!']],
    0x1f: [['2', '@'], ['2', '"']],
    0x20: [['3', '#'], ['3', '#']],
    0x21: [['4', '$'], ['4', '¤']],
    0x22: [['5', '%'], ['5', '%']],
    0x23: [['6', '^'], ['6', '&']],
    0x24: [['7', '&'], ['7', '/']],
    0x25: [['8', '*'], ['8', '(']],
    0x26: [['9', '('], ['9', ')']],
    0x27: [['0', ')'], ['0', '=']],
    0x2d: [['-', '_'], ['+', '?']],
    0x2e: [['=', '+'], ['´', '`']],
    0x2f: [['[', '{'], ['Å', '']],
    0x30: [[']', '}'], ['¨', '^']],
    0x31: [['\\', '|'], ["'", '*']],
    0x33: [[';', ':'], ['Ö', '']],
    0x34: [["'", '"'], ['Ä', '']],
    0x64: [['\\', '|'], ['<', '>']],
    0x36: [[',', '<'], [',', ';']],
    0x37: [['.', '>'], ['.', ':']],
    0x38: [['/', '?'], ['-', '_']],
  };

  // The rows, left to right: [usage, label, width (key units), sub-label].
  const letter = (ch) => [ch.charCodeAt(0) - 65 + 0x04, ch, 1];
  const ROWS = [
    [
      [0x29, 'Esc', 1],
      [0x3a, 'File 1', 1, 'F1'], [0x3b, 'File 2', 1, 'F2'], [0x3c, 'File 3', 1, 'F3'], [0x3d, 'File 4', 1, 'F4'],
      [0x3e, 'File 5', 1, 'F5'], [0x3f, 'File 6', 1, 'F6'], [0x40, 'File 7', 1, 'F7'], [0x41, 'File 8', 1, 'F8'],
      [0x42, 'Print', 1, 'F9'], [0x43, 'Spell Check', 1, 'F10'], [0x44, 'Find', 1, 'F11'],
      [0x45, 'Clear File', 1, 'F12'],
      [0x4a, 'Home', 1], [0x4d, 'End', 1], [0x48, 'Applets', 1], [0x49, 'Send', 1],
    ],
    [
      [0x35, null, 1], [0x1e, null, 1], [0x1f, null, 1], [0x20, null, 1], [0x21, null, 1], [0x22, null, 1],
      [0x23, null, 1], [0x24, null, 1], [0x25, null, 1], [0x26, null, 1], [0x27, null, 1], [0x2d, null, 1],
      [0x2e, null, 1], [0x2a, 'Backspace', 2],
    ],
    [
      [0x2b, 'Tab', 1.5], ...'QWERTYUIOP'.split('').map(letter),
      [0x2f, null, 1], [0x30, null, 1], [0x31, null, 1.5],
    ],
    [
      [0x39, 'Caps Lock', 1.75], ...'ASDFGHJKL'.split('').map(letter),
      [0x33, null, 1], [0x34, null, 1], [0x28, 'Enter', 2.25],
    ],
    [
      [0xe1, 'Shift', 1.25], [0x64, null, 1], ...'ZXCVBNM'.split('').map(letter),
      [0x36, null, 1], [0x37, null, 1], [0x38, null, 1], [0xe5, 'Shift', 1.75], [0x52, '↑', 1],
    ],
    [
      [0xe0, 'Ctrl', 1.5], [0xe2, 'Option', 1.5], [0xe3, 'Command', 1.75], [0x2c, '', 6.25],
      [0x4c, 'Delete', 1], [0x50, '←', 1], [0x51, '↓', 1], [0x4f, '→', 1],
    ],
  ];

  // KeyboardEvent.code -> HID usage (the same numbers as SDL scancodes).
  const CODES = {
    Enter: 0x28, Escape: 0x29, Backspace: 0x2a, Tab: 0x2b, Space: 0x2c, Minus: 0x2d, Equal: 0x2e,
    BracketLeft: 0x2f, BracketRight: 0x30, Backslash: 0x31, IntlHash: 0x32, Semicolon: 0x33, Quote: 0x34,
    Backquote: 0x35, Comma: 0x36, Period: 0x37, Slash: 0x38, CapsLock: 0x39,
    PrintScreen: 0x46, ScrollLock: 0x47, Pause: 0x48, Insert: 0x49, Home: 0x4a, PageUp: 0x4b, Delete: 0x4c,
    End: 0x4d, PageDown: 0x4e, ArrowRight: 0x4f, ArrowLeft: 0x50, ArrowDown: 0x51, ArrowUp: 0x52,
    NumpadEnter: 0x58, IntlBackslash: 0x64, ContextMenu: 0x65,
    ControlLeft: 0xe0, ShiftLeft: 0xe1, AltLeft: 0xe2, MetaLeft: 0xe3, OSLeft: 0xe3,
    ControlRight: 0xe4, ShiftRight: 0xe5, AltRight: 0xe6, MetaRight: 0xe7, OSRight: 0xe7,
  };
  for (let i = 0; i < 26; ++i) CODES['Key' + String.fromCharCode(65 + i)] = 0x04 + i;
  for (let i = 1; i <= 9; ++i) CODES['Digit' + i] = 0x1d + i;
  CODES.Digit0 = 0x27;
  for (let i = 1; i <= 12; ++i) CODES['F' + i] = 0x39 + i;

  function usageForCode(code) {
    return CODES[code] || 0;
  }

  const css = `
.nk-keyboard { container-type: inline-size; box-sizing: border-box; width: 100%; padding: 8px;
  background: #1b1c1d; border-radius: 0.6em; user-select: none; -webkit-user-select: none;
  -webkit-touch-callout: none; touch-action: none; font: 600 13px/1.1 system-ui, sans-serif; }
/* Sizes in cqw belong to the rows: an element's own cqw refer to an outer container. */
.nk-row { display: grid; gap: 0.35em; margin-bottom: 0.35em; font-size: clamp(5px, 1.55cqw, 13px); }
.nk-row:last-child { margin-bottom: 0; }
.nk-row-fn { font-size: clamp(4.5px, 1.27cqw, 10.7px); }
.nk-key { box-sizing: border-box; min-width: 0; height: 3.4em; padding: 0.25em 0.3em; margin: 0;
  display: flex; flex-direction: column; justify-content: center; align-items: center; overflow: hidden;
  border: 1px solid #111213; border-radius: 0.35em; color: #c9ccd0; font: inherit; text-align: center;
  background: linear-gradient(#34373a, #2a2c2e 40%, #242628); cursor: pointer; touch-action: none;
  box-shadow: inset 0 1px 0 rgba(255,255,255,0.10), 0 0.15em 0 #0c0d0e, 0 0.2em 0.3em rgba(0,0,0,0.45);
  transition: transform 40ms, box-shadow 40ms; -webkit-tap-highlight-color: transparent; }
.nk-row-fn .nk-key { height: 3.2em; }
.nk-key span { display: block; max-width: 100%; white-space: normal; overflow-wrap: normal; word-break: keep-all;
  hyphens: none; }
.nk-key.nk-long span:not(.nk-sub) { font-size: 0.8em; letter-spacing: -0.02em; }
.nk-row-fn .nk-key.nk-long span:not(.nk-sub) { font-size: 0.72em; }
.nk-sub { font-size: 0.75em; font-weight: 400; color: #8d9196; margin-top: 0.15em; }
@container (max-width: 480px) { .nk-sub { display: none; } }
.nk-shift { font-size: 0.85em; color: #9da1a6; }
.nk-mod.nk-latched { color: var(--accent, #6fb3ff); box-shadow: inset 0 0 0 1px var(--accent, #6fb3ff),
  0 0.15em 0 #0c0d0e, 0 0.2em 0.3em rgba(0,0,0,0.45); }
.nk-key.nk-down { transform: translateY(0.12em); color: #0e1114; background: var(--accent, #6fb3ff);
  box-shadow: inset 0 0.15em 0.3em rgba(0,0,0,0.5); }
.nk-key:focus { outline: none; }
`;

  function create(container, options) {
    const onKey = (options && options.onKey) || function () {};
    const root = document.createElement('div');
    root.className = 'nk-keyboard';
    const keys = new Map(); // usage -> element
    const physical = new Set(); // usages highlighted by setPressed
    const pointers = new Map(); // pointerId -> usage held by that pointer
    const latched = new Set(); // sticky modifiers that are down
    let layout = 'us';

    ROWS.forEach((row, index) => {
      const rowElement = document.createElement('div');
      rowElement.className = 'nk-row' + (index === 0 ? ' nk-row-fn' : '');
      rowElement.style.gridTemplateColumns = row.map((key) => key[2] + 'fr').join(' ');
      for (const [usage, label, , sub] of row) {
        const key = document.createElement('button');
        key.type = 'button';
        key.tabIndex = -1;
        // Legends never break inside a word; long ones get a smaller font instead.
        const long = label && label.split(' ').some((word) => word.length > 5);
        key.className = 'nk-key' + (MODIFIERS.has(usage) ? ' nk-mod' : '') + (long ? ' nk-long' : '');
        key.dataset.usage = usage;
        key.dataset.label = label === null ? '' : label;
        key.dataset.sub = sub || '';
        keys.set(usage, key);
        rowElement.appendChild(key);
      }
      root.appendChild(rowElement);
    });

    function render(key) {
      const usage = Number(key.dataset.usage);
      let main = key.dataset.label;
      let small = key.dataset.sub;
      let above = '';
      const pair = PUNCTUATION[usage];
      if (pair) {
        const [normal, shifted] = pair[layout === 'sv' ? 1 : 0];
        main = normal;
        above = shifted;
      }
      key.textContent = '';
      if (above) key.appendChild(Object.assign(document.createElement('span'), { className: 'nk-shift', textContent: above }));
      key.appendChild(Object.assign(document.createElement('span'), { textContent: main }));
      if (small) key.appendChild(Object.assign(document.createElement('span'), { className: 'nk-sub', textContent: small }));
      key.setAttribute('aria-label', main || (usage === 0x2c ? 'Space' : '') || above);
    }

    function updateLook(usage) {
      const key = keys.get(usage);
      if (!key) return;
      let held = physical.has(usage) || latched.has(usage);
      for (const u of pointers.values()) held = held || u === usage;
      key.classList.toggle('nk-down', held && !latched.has(usage));
      key.classList.toggle('nk-latched', latched.has(usage));
    }

    function release(pointerId) {
      if (!pointers.has(pointerId)) return;
      const usage = pointers.get(pointerId);
      pointers.delete(pointerId);
      if (MODIFIERS.has(usage)) return; // stays latched
      onKey(usage, false);
      updateLook(usage);
      for (const modifier of Array.from(latched)) {
        latched.delete(modifier);
        onKey(modifier, false);
        updateLook(modifier);
      }
    }

    root.addEventListener('pointerdown', (event) => {
      const key = event.target.closest('.nk-key');
      if (!key || !root.contains(key)) return;
      event.preventDefault(); // keep the focus (and the page's keyboard) where it is
      if (event.button !== undefined && event.button > 0) return;
      const usage = Number(key.dataset.usage);
      if (MODIFIERS.has(usage)) {
        if (latched.has(usage)) {
          latched.delete(usage);
          onKey(usage, false);
        } else {
          latched.add(usage);
          onKey(usage, true);
        }
        pointers.set(event.pointerId, usage);
        updateLook(usage);
        return;
      }
      release(event.pointerId);
      pointers.set(event.pointerId, usage);
      onKey(usage, true);
      updateLook(usage);
    });
    for (const type of ['pointerup', 'pointercancel']) {
      root.addEventListener(type, (event) => release(event.pointerId));
    }
    root.addEventListener('pointerout', (event) => {
      // Leaving the key that was pressed (pointerleave does not bubble).
      const usage = pointers.get(event.pointerId);
      const key = keys.get(usage);
      if (key && event.target.closest('.nk-key') === key && !key.contains(event.relatedTarget)) {
        release(event.pointerId);
        updateLook(usage);
      }
    });
    root.addEventListener('contextmenu', (event) => event.preventDefault());

    keys.forEach(render);
    container.appendChild(root);

    return {
      element: root,
      setPressed(usage, down) {
        usage = ALIASES[usage] || usage;
        if (down) physical.add(usage);
        else physical.delete(usage);
        updateLook(usage);
      },
      setLayout(name) {
        layout = name === 'sv' ? 'sv' : 'us';
        keys.forEach(render);
      },
      // Releases every key held by the pointer and every latched modifier (e.g. on blur).
      releaseAll() {
        for (const id of Array.from(pointers.keys())) release(id);
        for (const modifier of Array.from(latched)) {
          latched.delete(modifier);
          onKey(modifier, false);
          updateLook(modifier);
        }
        pointers.clear();
      },
      destroy() {
        this.releaseAll();
        root.remove();
      },
    };
  }

  window.NeoKeyboard = { create, usageForCode, css };
})();
