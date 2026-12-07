#!/usr/bin/env python3
"""Copies SmartApplet images to a directory and writes its applets.json.

    python3 tools/applet_index.py --out DIR APPLET.os3kapp...

applets.json lists, in the order given, each file with the name, ID, version
and description from its 0x94-byte header (sdk/include/neo/applet.h):

    [{"file": "editor.os3kapp", "name": "matneo Edit", "id": "FF71",
      "version": "0.1", "description": "..."}]

The web build uses it for site/applets (docs/web.md). Standard library only.
"""
import argparse
import json
import os
import shutil
import struct
import sys

SIGNATURE = 0xC0FFEEAD
HEADER_SIZE = 0x94


def text(raw):
    return raw.split(b'\0', 1)[0].decode('latin-1').strip()


def describe(path):
    with open(path, 'rb') as file:
        header = file.read(HEADER_SIZE)
    if len(header) < HEADER_SIZE or struct.unpack_from('>I', header, 0)[0] != SIGNATURE:
        sys.exit('%s: not a SmartApplet (no C0FFEEAD header)' % path)
    applet_id = struct.unpack_from('>H', header, 0x14)[0]
    major, minor, revision = header[0x3C], header[0x3D], chr(header[0x3E])
    version = '%d.%d%s' % (major, minor, revision.strip() if revision.isprintable() else '')
    return {
        'file': os.path.basename(path),
        'name': text(header[0x18:0x3C]),
        'id': '%04X' % applet_id,
        'version': version,
        'description': text(header[0x40:0x7C]),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--out', required=True, help='directory for the images and applets.json')
    parser.add_argument('applets', nargs='+')
    options = parser.parse_args()
    os.makedirs(options.out, exist_ok=True)
    entries = [describe(path) for path in options.applets]
    for path in options.applets:
        shutil.copyfile(path, os.path.join(options.out, os.path.basename(path)))
    with open(os.path.join(options.out, 'applets.json'), 'w', encoding='utf-8') as file:
        json.dump(entries, file, indent=1, ensure_ascii=False)
        file.write('\n')
    return 0


if __name__ == '__main__':
    sys.exit(main())
