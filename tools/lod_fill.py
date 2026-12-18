"""Derive skeleton fill tables from existing per-LOD blend buffers. Output is JSON.

    python -B tools/lod_fill.py Pack/LOD/LOD.efvk --lod 2 --pair Blend0.buf Blend0_L2.buf --out Pack/fill

An outfit made for LOD0 often ships a second blend buffer per lower LOD that only
replaces bone indices. When that replacement is a function of the bone index,
it equals a fill table: bone s reuses bone d at that LOD. Writes c<k>_l<n>.buf
(R16_UINT, 0xFFFF keeps the bone) for each component with a substitution and
prints the matching fill= lines. Nothing is written when pairs disagree.
"""

import argparse
from collections import Counter, defaultdict
import json
from pathlib import Path
import re
import struct
import sys

KEEP = 0xFFFF
SECTION = re.compile(r"^\s*\[(?P<name>[^\]]+)\]\s*$")
COMPONENT = re.compile(r"^\s*component\s*=\s*(\d+)\s*,\s*(\d+)\s*,", re.IGNORECASE)


def components(text, skeleton=None):
    """(offset, bones) per component of the first, or the named, NativeSkeleton section."""
    found, current = {}, None
    for line in text.splitlines():
        if match := SECTION.match(line):
            name = match["name"].strip()
            current = name if name.lower().startswith("nativeskeleton") else None
            continue
        if current and (match := COMPONENT.match(line)):
            found.setdefault(current, []).append((int(match[1]), int(match[2])))
    if skeleton:
        return found.get(skeleton, [])
    return next(iter(found.values()), [])


def substitutions(full, lower, stride=16):
    """Weighted index pairs of two blend buffers: {lod0 bone: Counter(lower bone)}, changed weights."""
    if len(full) != len(lower) or not full or len(full) % stride or stride not in (8, 16):
        raise ValueError("blend buffers differ in size or have an unsupported stride")
    lanes, fmt = (4, "<4H") if stride == 16 else (4, "<4B")
    width = stride // 2
    rows = len(full) // stride
    # Indices are the half that changes. Weights are kept.
    changed = [sum(full[i * stride + h * width:(i + 1) * stride - (1 - h) * width]
                   != lower[i * stride + h * width:(i + 1) * stride - (1 - h) * width] for i in range(rows))
               for h in (0, 1)]
    index = 0 if changed[0] >= changed[1] else width
    weight = width - index
    mapping, reweighted = defaultdict(Counter), 0
    for i in range(rows):
        base = i * stride
        a, b = struct.unpack_from(fmt, full, base + index), struct.unpack_from(fmt, lower, base + index)
        wa, wb = struct.unpack_from(fmt, full, base + weight), struct.unpack_from(fmt, lower, base + weight)
        reweighted += wa != wb
        for k in range(lanes):
            if wa[k]:
                mapping[a[k]][b[k]] += 1
    return mapping, reweighted


def merge(maps):
    """One target per bone. Ties and disagreements are reported, the majority kept."""
    total = defaultdict(Counter)
    for mapping in maps:
        for source, targets in mapping.items():
            total[source].update(targets)
    chosen, mixed = {}, {}
    for source, targets in total.items():
        target, votes = targets.most_common(1)[0]
        if len(targets) > 1:
            mixed[source] = {"kept": target, "otherVertices": sum(targets.values()) - votes}
        if target != source:
            chosen[source] = target
    return chosen, mixed


def tables(chosen, parts):
    """Fill entries per component index. Targets outside every component are refused."""
    owner = lambda bone: next((k for k, (o, n) in enumerate(parts) if o <= bone < o + n), None)
    result, refused = {}, []
    for source, target in sorted(chosen.items()):
        k, t = owner(source), owner(target)
        if k is None or t is None:
            refused.append([source, target])
            continue
        offset, count = parts[k]
        entries = result.setdefault(k, [KEEP] * count)
        entries[source - offset] = target
    # A bone may only reuse a bone that keeps its own matrix.
    for k, entries in result.items():
        offset, _ = parts[k]
        for i, target in enumerate(entries):
            if target != KEEP and parts[k][0] <= target < parts[k][0] + parts[k][1] and entries[target - offset] != KEEP:
                refused.append([offset + i, target])
                entries[i] = KEEP
    return result, refused


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("layout", type=Path, help=".efvk file with the NativeSkeleton component lines")
    p.add_argument("--skeleton", help="section name when the file has several")
    p.add_argument("--lod", type=int, required=True)
    p.add_argument("--pair", nargs=2, action="append", type=Path, required=True, metavar=("LOD0", "LODN"))
    p.add_argument("--stride", type=int, default=16)
    p.add_argument("--out", type=Path, help="folder for c<k>_l<n>.buf; omit for a dry run")
    args = p.parse_args()
    parts = components(args.layout.read_text(encoding="utf-8-sig", errors="replace"), args.skeleton)
    if not parts:
        p.error("no NativeSkeleton component lines found")
    maps, reweighted = [], 0
    for full, lower in args.pair:
        mapping, changed = substitutions(full.read_bytes(), lower.read_bytes(), args.stride)
        maps.append(mapping)
        reweighted += changed
    chosen, mixed = merge(maps)
    result, refused = tables(chosen, parts)
    report = {"lod": args.lod, "substituted": len(chosen), "reweightedRows": reweighted,
              "mixed": mixed, "refused": refused, "components": sorted(result), "lines": []}
    for k in sorted(result):
        name = f"c{k}_l{args.lod}.buf"
        report["lines"].append(f"fill={k},{args.lod},ResourceC{k}L{args.lod}Fill  ; {name}")
        if args.out:
            args.out.mkdir(parents=True, exist_ok=True)
            (args.out / name).write_bytes(struct.pack(f"<{len(result[k])}H", *result[k]))
    print(json.dumps(report, indent=1))
    return 1 if reweighted or refused else 0


if __name__ == "__main__":
    sys.exit(main())
