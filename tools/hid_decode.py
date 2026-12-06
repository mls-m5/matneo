#!/usr/bin/env python3
"""Decodes the Neo's USB keyboard reports as a computer with a given layout
would (docs/editor.md, Send). Reads `matneo-check --usb-verbose` output
("usb host: IN  ep2 [8] mm 00 k1 .. k6") or runs matneo-check itself:

  hid_decode.py --layout swedish [--expect TEXT] [-- matneo-check ARGS...]

A key counts when it appears in a report and was not in the previous one.
Swedish is the Windows layout: AltGr is Right Alt or Ctrl+Left Alt; ´ ` ¨ ^ ~
are dead keys (with Space they type themselves, with a vowel they compose).
Exit code 0 when the text equals --expect, 1 otherwise, 77 when matneo-check
skips (no firmware). Python standard library only.
"""

import argparse
import re
import subprocess
import sys

LETTERS = {0x04 + i: chr(ord("a") + i) for i in range(26)}

# usage: (normal, shift, altgr)
US = {**{u: (c, c.upper(), None) for u, c in LETTERS.items()},
      0x1E: ("1", "!", None), 0x1F: ("2", "@", None), 0x20: ("3", "#", None), 0x21: ("4", "$", None),
      0x22: ("5", "%", None), 0x23: ("6", "^", None), 0x24: ("7", "&", None), 0x25: ("8", "*", None),
      0x26: ("9", "(", None), 0x27: ("0", ")", None), 0x2D: ("-", "_", None), 0x2E: ("=", "+", None),
      0x2F: ("[", "{", None), 0x30: ("]", "}", None), 0x31: ("\\", "|", None), 0x32: ("\\", "|", None),
      0x33: (";", ":", None), 0x34: ("'", '"', None), 0x35: ("`", "~", None), 0x36: (",", "<", None),
      0x37: (".", ">", None), 0x38: ("/", "?", None), 0x64: ("\\", "|", None)}

SWEDISH = {**{u: (c, c.upper(), None) for u, c in LETTERS.items()},
           0x08: ("e", "E", "€"), 0x10: ("m", "M", "µ"),
           0x1E: ("1", "!", None), 0x1F: ("2", '"', "@"), 0x20: ("3", "#", "£"), 0x21: ("4", "¤", "$"),
           0x22: ("5", "%", "€"), 0x23: ("6", "&", None), 0x24: ("7", "/", "{"), 0x25: ("8", "(", "["),
           0x26: ("9", ")", "]"), 0x27: ("0", "=", "}"), 0x2D: ("+", "?", "\\"), 0x2E: ("´", "`", None),
           0x2F: ("å", "Å", None), 0x30: ("¨", "^", "~"), 0x31: ("'", "*", None), 0x32: ("'", "*", None),
           0x33: ("ö", "Ö", None), 0x34: ("ä", "Ä", None), 0x35: ("§", "½", None), 0x36: (",", ";", None),
           0x37: (".", ":", None), 0x38: ("-", "_", None), 0x64: ("<", ">", "|")}
SWEDISH_DEAD = {"´", "`", "¨", "^", "~"}
COMPOSE = {("´", c): r for c, r in zip("aeiouyAEIOUY", "áéíóúýÁÉÍÓÚÝ")}
COMPOSE.update({("`", c): r for c, r in zip("aeiouAEIOU", "àèìòùÀÈÌÒÙ")})
COMPOSE.update({("^", c): r for c, r in zip("aeiouAEIOU", "âêîôûÂÊÎÔÛ")})
COMPOSE.update({("¨", c): r for c, r in zip("aeiouyAEIOU", "äëïöüÿÄËÏÖÜ")})
COMPOSE.update({("~", c): r for c, r in zip("anoANO", "ãñõÃÑÕ")})

REPORT = re.compile(r"usb host(?: [0-9.]+)?: IN\s+ep2 \[8\]((?: [0-9A-Fa-f]{2}){8})")


def decode(lines, layout):
    table = SWEDISH if layout == "swedish" else US
    text = []
    held = set()
    dead = None
    for line in lines:
        match = REPORT.search(line)
        if not match:
            continue
        data = [int(x, 16) for x in match.group(1).split()]
        modifiers, keys = data[0], [k for k in data[2:] if k > 1]
        shift = bool(modifiers & 0x22)
        altgr = bool(modifiers & 0x40) or (modifiers & 0x11 and modifiers & 0x04)
        for key in keys:
            if key in held:
                continue
            if key == 0x2C:
                char = " "
            elif key == 0x28:
                char = "\n"
            elif key == 0x2B:
                char = "\t"
            elif key in table:
                normal, shifted, alt = table[key]
                char = alt if altgr else shifted if shift else normal
                if char is None:
                    continue
            else:
                continue
            if layout == "swedish" and dead is not None:
                text.append(dead if char == " " else COMPOSE.get((dead, char), dead + char))
                dead = None
                continue
            if layout == "swedish" and char in SWEDISH_DEAD:
                dead = char
                continue
            text.append(char)
        held = set(keys)
    return "".join(text)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--layout", choices=("us", "swedish"), default="swedish")
    parser.add_argument("--expect")
    parser.add_argument("command", nargs=argparse.REMAINDER)
    args = parser.parse_args()
    command = args.command[1:] if args.command[:1] == ["--"] else args.command
    if command:
        result = subprocess.run(command, capture_output=True, text=True, errors="replace")
        if result.returncode == 77:
            print(result.stdout, end="")
            return 77
        lines = result.stdout.splitlines()
    else:
        lines = sys.stdin.read().splitlines()
    text = decode(lines, args.layout)
    print(f"decoded ({args.layout}): {text!r}")
    if args.expect is not None:
        if text != args.expect:
            print(f"expected: {args.expect!r}")
            return 1
        print("matches")
    return 0


if __name__ == "__main__":
    sys.exit(main())
