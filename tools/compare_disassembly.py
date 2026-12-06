#!/usr/bin/env python3
"""Compare matneo-dis with capstone over a binary file (default: the 2012 OS).

Runs `matneo-dis FILE BASE` once (a linear sweep), disassembles each of its
instruction addresses with capstone (68000 mode) and compares length,
mnemonic and operands. Capstone decodes some 68020 forms even in 68000 mode
(scaled index, memory indirect, bit fields, bra.l); those are counted apart.

  PYTHONPATH=/pis/tools/pylib python3 tools/compare_disassembly.py \
      [--dis build/matneo-dis] [--show N] [FILE [BASE]]
"""

import argparse
import collections
import os
import re
import subprocess
import sys

try:
    import capstone
except ImportError:
    sys.path.insert(0, "/pis/tools/pylib")
    import capstone

DEFAULT_FILE = os.path.join(os.path.dirname(__file__), "..", "alphasmart-neo-backup",
                            "neo-manager-files-uk", "applets", "os3kneorom.os3kos")

# Capstone output that is not 68000: memory indirect, scaled index, bit
# fields, 68020 index forms it cannot name.
CAPSTONE_68020 = re.compile(r"\[|\* \d|\{|invalid")
BIT_OPERATIONS = re.compile(r"^(btst|bchg|bclr|bset)\.[bl]$")


def normalize(mnemonic):
    # Capstone sizes bit operations loosely (btst.l with memory, bset.b with
    # Dn); matneo uses .l for Dn and .b for memory as the manual does.
    if BIT_OPERATIONS.match(mnemonic):
        return mnemonic.split(".")[0]
    return mnemonic


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("file", nargs="?", default=DEFAULT_FILE)
    parser.add_argument("base", nargs="?", default="0x410000")
    parser.add_argument("--dis", default=os.path.join(os.path.dirname(__file__), "..", "build", "matneo-dis"))
    parser.add_argument("--show", type=int, default=10, help="examples per difference kind")
    args = parser.parse_args()

    base = int(args.base, 0)
    data = open(args.file, "rb").read()
    output = subprocess.run([args.dis, args.file, hex(base)], check=True, capture_output=True, text=True).stdout

    md = capstone.Cs(capstone.CS_ARCH_M68K, capstone.CS_MODE_BIG_ENDIAN | capstone.CS_MODE_M68K_000)
    counts = collections.Counter()
    examples = collections.defaultdict(list)
    for line in output.splitlines():
        address = int(line[:8], 16)
        text = line[41:].strip()
        ours_mnemonic, _, ours_operands = text.partition(" ")
        words = line[10:40].split()
        ours_length = 2 * len(words)
        offset = address - base
        found = list(md.disasm(data[offset:offset + 16], address, 1))
        counts["instructions"] += 1
        if not found:
            kind = "capstone: none" if ours_mnemonic != "dc.w" else "both invalid"
        else:
            insn = found[0]
            theirs = f"{insn.mnemonic} {insn.op_str}".strip()
            if CAPSTONE_68020.search(insn.op_str) or insn.mnemonic.startswith("bf"):
                kind = "capstone uses 68020 syntax"
            elif insn.mnemonic == "dc.w" and ours_mnemonic == "dc.w":
                kind = "both invalid"
            elif insn.size != ours_length:
                kind = "length differs"
            elif normalize(insn.mnemonic) != normalize(ours_mnemonic):
                kind = "mnemonic differs"
            elif insn.op_str != ours_operands:
                kind = "operands differ"
            else:
                kind = "same"
            if kind not in ("same", "both invalid") and len(examples[kind]) < args.show:
                examples[kind].append(f"{address:08x}  {' '.join(words):<24} ours: {text:<40} capstone: {theirs}")
        counts[kind] += 1
        if kind == "capstone: none" and len(examples[kind]) < args.show:
            examples[kind].append(f"{address:08x}  {' '.join(words):<24} ours: {text}")

    total = counts.pop("instructions")
    print(f"{total} instructions (linear sweep of {os.path.basename(args.file)} at {base:#x})")
    for kind, n in counts.most_common():
        print(f"  {kind:<28} {n:7}  {100.0 * n / total:6.2f} %")
    for kind, lines in examples.items():
        print(f"\n{kind}:")
        for line in lines:
            print("  " + line)
    agree = counts["same"] + counts["both invalid"]
    compared = total - counts["capstone uses 68020 syntax"]
    print(f"\nagreement where capstone stays 68000: {agree} of {compared} ({100.0 * agree / compared:.2f} %)")


if __name__ == "__main__":
    main()
