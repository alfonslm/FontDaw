#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# FontDaw (0.1.3 step 0): merges FONTDAW_LAYOUT_TRAP_OUT TSV files into a Markdown table.
"""Usage: trap_summary.py FILE.tsv [FILE.tsv ...]

Each line: count, kind, type, generated, detail (tab separated).

       trap_summary.py --stacks FILE.stacks.tsv [FILE.stacks.tsv ...]

Each line: count, kind, type, site, first_label, stack (frames joined by " <- ").
Prints count, kind/type, caller site, first score and the top 6 frames, by count.
"""
import re
import sys
from collections import Counter


def normalise_detail(detail):
    """'Add:    <Chord> 0x5190...' -> 'Add'; addresses removed elsewhere too."""
    detail = re.sub(r"0x[0-9a-fA-F]+", "", detail)
    detail = re.sub(r"<[A-Za-z]+>", "", detail)
    detail = re.sub(r":\s*$", "", detail.strip())
    detail = re.sub(r"\s+", " ", detail).strip()
    return detail.rstrip(":").strip()


def main(paths):
    rows = Counter()
    per_kind = Counter()
    for p in paths:
        with open(p, encoding="utf-8") as f:
            for line in f:
                parts = line.rstrip("\n").split("\t", 4)
                if len(parts) < 4:
                    continue
                if len(parts) == 4:
                    parts.append("")
                try:
                    n = int(parts[0])
                except ValueError:
                    continue
                # object addresses and repeated type tags make one kind of command look like many
                parts[4] = normalise_detail(parts[4])
                key = tuple(parts[1:])
                rows[key] += n
                per_kind[parts[1]] += n

    print("| count | kind | type | generated | detail |")
    print("|---:|---|---|---:|---|")
    for key, n in sorted(rows.items(), key=lambda kv: (-kv[1], kv[0])):
        kind, typ, gen, detail = key
        print(f"| {n} | {kind} | {typ} | {gen} | {detail.replace('|', '\\|')} |")
    print()
    print("| kind | total |")
    print("|---|---:|")
    for kind, n in sorted(per_kind.items(), key=lambda kv: (-kv[1], kv[0])):
        print(f"| {kind} | {n} |")
    return 0


def main_stacks(paths):
    # (kind, type, site) -> [count, first_label, stack]
    rows = {}
    for p in paths:
        with open(p, encoding="utf-8") as f:
            for line in f:
                parts = line.rstrip("\n").split("\t", 5)
                if len(parts) < 6:
                    continue
                try:
                    n = int(parts[0])
                except ValueError:
                    continue
                key = (parts[1], parts[2], parts[3])
                if key in rows:
                    rows[key][0] += n
                else:
                    rows[key] = [n, parts[4], parts[5]]

    print("| count | kind/type | caller site | first score | top frames |")
    print("|---:|---|---|---|---|")
    for (kind, typ, site), (n, label, stack) in sorted(rows.items(), key=lambda kv: (-kv[1][0], kv[0])):
        top = " <- ".join(stack.split(" <- ")[:6])
        cells = [f"{kind} {typ}", site, label, top]
        cells = [c.replace("|", "\\|") for c in cells]
        print(f"| {n} | " + " | ".join(cells) + " |")
    return 0


if __name__ == "__main__":
    if len(sys.argv) >= 3 and sys.argv[1] == "--stacks":
        sys.exit(main_stacks(sys.argv[2:]))
    if len(sys.argv) < 2:
        print(__doc__, file=sys.stderr)
        sys.exit(2)
    sys.exit(main(sys.argv[1:]))
