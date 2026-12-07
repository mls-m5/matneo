# Guide: what you can do with matneo

Short walkthroughs; the details are in the linked documents.

## 1. Run the Neo

```sh
cmake --preset native && cmake --build --preset native
build/matneo
```

- The firmware comes from `alphasmart-neo-backup/` (Small ROM 1.05, OS 3.14
  and the applets from NEO Manager 3.9). The OS on the device itself (3.2) was
  not dumped completely, see [hardware.md](hardware.md#the-users-romdump).
- First start: the OS asks about the lithium battery; press `Y`, then `Enter`.
  AlphaWord opens. Everything you write is kept in
  `~/.local/share/matneo/neo.state`.
- The PC keyboard is the Neo's keyboard by key *position*. Neo keys without a
  PC key: `Pause` (or keypad Enter) = Applets, `Insert` = Send, F1–F8 = File
  1–8, F9 Print, F10 Spell Check, F11 Find, F12 Clear File
  ([frontends.md](frontends.md)).

## 2. Our own applets

The desktop program installs our own applets into the flash (open them with
the Applets key):

| Applet | What it does | Doc |
|---|---|---|
| matneo Edit | text editor, 8 files in the OS file system, US, Swedish and Swedish Dvorak layouts (å ä ö on the keys right of P and L, or on Q W E in Dvorak), Cmd-L switches | [editor.md](editor.md) |
| IR Terminal | sends and receives arbitrary bytes over the infrared port (IrDA SIR, 9600–115200 baud), text or hex | [ir-terminal.md](ir-terminal.md) |

With a saved state from before an applet existed, or after the applet was rebuilt, the
desktop program installs it through the emulated USB cable a few seconds after start
(a changed applet is removed and installed again); the other applets' files are kept
([frontends.md](frontends.md)).

On a real Neo the `.os3kapp` files in `build/` can be installed with
[neotools](https://github.com/lykahb/neotools) (`neotools applets install
build/applets/editor.os3kapp`).

## 3. Write an applet

C with the stock m68k gcc in `/pis/tools/m68k`; see
[applet-sdk.md](applet-sdk.md). `examples/hello` is the smallest example,
`applets/editor` and `applets/irterm` are larger ones. `matneo-check` runs the
firmware headless with key presses and screenshots, and logs the OS calls an
applet makes ([debugging.md](debugging.md)).

## 4. Infrared between two Neos

```sh
build/matneo --ir-socket /tmp/neo-ir --state a.state
build/matneo --ir-socket /tmp/neo-ir --state b.state
```

Then use Beamer (the stock applet) or IR Terminal on both
([infrared.md](infrared.md)).

## 5. Files between a Neo and the computer

- Why the keyboard layout matters, and how to avoid it:
  [usb-transfer.md](usb-transfer.md).
- A real Neo: `build/matneo-usb get-all DIR` reads every AlphaWord file as
  UTF-8 text over USB direct mode (Linux; not yet tried on hardware).
- The emulated Neo has a USB controller too ([usb.md](usb.md)).

## 6. Web version

[web.md](web.md): the same program in the browser; you choose the firmware
files once and they stay in the browser.

## 7. Swedish (å ä ö)

[swedish.md](swedish.md): Option-A, Option-U A and Option-U O in AlphaWord on the
stock firmware; the Swedish fonts from the backup (`build/matneo --extra-fonts`,
then Ctrl-Option-Cmd-F), which show `[ ; '` as å ö ä for Send to a Swedish PC;
and matneo Edit's Swedish layout.
