#!/usr/bin/env python3
"""Show the glyphs of a Neo font applet (.os3kapp), or the glyphs two fonts draw differently.

    tools/neo_font.py FONT.os3kapp [CODES]        header and glyphs (CODES: hex list, e.g. 5B,3B,27;
                                                  default: every code with a non-empty glyph)
    tools/neo_font.py --diff FONT BASE            codes whose glyphs differ, both drawn side by side

Format (docs/file-formats.md, "Font applets"): a 16-byte font header sits just before the
applet's footer word CAFEFEED (after a two-byte word, plus two bytes of padding in some
fonts): height, maximum width, maximum glyph bytes, a pad byte, then the file offsets of the
width table (256 bytes), the offset table (256 big-endian words) and the bitmap. A glyph of
width w is stored column by column like the LCD: for each band of 8 rows, w bytes with bit 0
on top.
"""

import struct
import sys

FOOTER = bytes.fromhex("cafefeed")


def load(path):
    data = open(path, "rb").read()
    if data[:4] != bytes.fromhex("c0ffeead"):
        raise SystemExit(f"{path}: not a SmartApplet")
    end = data.rfind(FOOTER)
    for back in (16, 18):
        h = end - back
        height, max_width, max_bytes = data[h], data[h + 1], data[h + 2]
        widths, offsets, bitmap = struct.unpack(">III", data[h + 4:h + 16])
        if offsets - widths == 256 and 0 < bitmap < widths < len(data) and offsets + 512 <= len(data):
            return dict(data=data, height=height, max_width=max_width, max_bytes=max_bytes,
                        widths=widths, offsets=offsets, bitmap=bitmap)
    raise SystemExit(f"{path}: no font header in front of the footer")


def glyph(font, code):
    data = font["data"]
    width = data[font["widths"] + code]
    offset = struct.unpack(">H", data[font["offsets"] + 2 * code:font["offsets"] + 2 * code + 2])[0]
    base = font["bitmap"] + offset
    return ["".join("#" if data[base + (y // 8) * width + x] >> (y % 8) & 1 else "." for x in range(width))
            for y in range(font["height"])]


def label(code):
    text = bytes([code]).decode("cp1252", "replace") if code > 0x20 else " "
    return f"{code:02X} {text}"


def draw(columns, height):
    """columns: list of (label, rows); prints them in groups of 8 side by side."""
    for start in range(0, len(columns), 8):
        part = columns[start:start + 8]
        widths = [max(len(title), max((len(r) for r in rows), default=0)) for title, rows in part]
        print("  ".join(title.ljust(w) for (title, _), w in zip(part, widths)))
        for y in range(height):
            print("  ".join((rows[y] if y < len(rows) else "").ljust(w) for (_, rows), w in zip(part, widths)))
        print()


def main(argv):
    if len(argv) == 4 and argv[1] == "--diff":
        font, base = load(argv[2]), load(argv[3])
        codes = [c for c in range(256) if glyph(font, c) != glyph(base, c)]
        print("differ:", " ".join(label(c) for c in codes))
        height = max(font["height"], base["height"])
        draw([(label(c), [a + " | " + b for a, b in zip(glyph(font, c), glyph(base, c))]) for c in codes], height)
        return 0
    if len(argv) not in (2, 3):
        print(__doc__)
        return 2
    font = load(argv[1])
    print({k: font[k] for k in ("height", "max_width", "max_bytes", "widths", "offsets", "bitmap")})
    codes = ([int(c, 16) for c in argv[2].split(",")] if len(argv) == 3
             else [c for c in range(256) if "#" in "".join(glyph(font, c))])
    draw([(label(c), glyph(font, c)) for c in codes], font["height"])
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
