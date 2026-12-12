"""Filter EF-Vulkan-Libs draws and inspect bindings without reading any game files.

    python tools/draw_report.py ef-vulkan.log --frame 102 --ib fa04a7b6
    python tools/draw_report.py ef-vulkan.log --frame 102 --resources
    python tools/draw_report.py ef-vulkan.log --image i55 --trace --json

By default inspect the latest complete hunting frame. Logs without hunting
records use the normal two-frame samples. The latter have no image graph.
"""

import argparse
import json
import re
from pathlib import Path

PASS = re.compile(r"^passes (\d+) (\d+)/(\d+) ([0-9a-fA-F]+)\[(\d+)\+(\d+)\] (.*)$")
IMAGE = re.compile(r"^(target\d+|[vp]st\d+\.\d+)$")
IDENTITY = re.compile(r"^(?:i|v|swap)\d+$")


def fields(text):
    return dict(token.split("=", 1) for token in text.split() if "=" in token)


def parse(lines):
    """Discard incomplete captures, including a partially written final frame."""
    pending, draws, samples, presents = None, [], [], {}
    for raw in lines:
        if not raw.endswith("\n"):
            continue
        line = raw.strip()
        if line.startswith("EF-Vulkan-Libs ready "):
            pending, draws, samples, presents = None, [], [], {}
        elif line.startswith("hunt present "):
            present = fields(line)
            if "frame" in present and ("result" in present or "groupResult" in present):
                presents.setdefault(present["frame"], []).append(present)
        elif line.startswith("hunt begin "):
            head = fields(line)
            pending = []
        elif pending is not None and line.startswith("hunt draw "):
            pending.append(fields(line))
        elif pending is not None and line.startswith("hunt end "):
            frame = fields(line).get("frame")
            if (frame and frame == head.get("frame") and head.get("records") == str(len(pending))):
                draws.append((frame, head, pending))
            pending = None
        elif line.startswith("passes ") and not draws:
            match = PASS.match(line)
            if not match:
                continue
            frame, a, b, ib, first, count, details = match.groups()
            if not samples or samples[-1][0] != frame:
                samples.append((frame, {"sample": True}, []))
            row = fields(details)
            row.update(ib=ib, first=first, count=count, repeats=a + "/" + b, kind="sample")
            samples[-1][2].append(row)
    # A submission may end the frame before or after the driver returns.
    for number, header, _ in draws:
        if number in presents:
            header["presents"] = presents[number]
    return draws or samples


def images(row):
    for key, value in row.items():
        if not IMAGE.fullmatch(key):
            continue
        name, *info = value.split("/")
        if IDENTITY.fullmatch(name):
            yield key, name, info


def trace(rows, target):
    """Trace the last preceding writer per resource in recording order.

    A load/blend, an unobserved queue or a dropped record can hide other
    dependencies. This is candidate evidence, never proof of HDR contents.
    """
    wanted = {target}
    selected = []
    for row in reversed(rows):
        slots = list(images(row))
        written = {name for key, name, _ in slots if key.startswith("target")}
        if not wanted.intersection(written):
            continue
        selected.append(row)
        wanted.difference_update(written)
        wanted.update(name for key, name, _ in slots if not key.startswith("target"))
    return list(reversed(selected))


def resources(rows):
    result = {}
    for row in rows:
        for key, name, info in images(row):
            item = result.setdefault(name, {"image": name, "views": set(), "reads": 0, "writes": 0})
            if info:
                item["views"].add("/".join(info))
            item["writes" if key.startswith("target") else "reads"] += 1
    return [dict(item, views=",".join(sorted(item["views"]))) for item in result.values()]


def fingerprint(value):
    try:
        result = int(value, 16)
    except ValueError:
        raise argparse.ArgumentTypeError("expected a hexadecimal fingerprint") from None
    if not 0 <= result < 1 << 32:
        raise argparse.ArgumentTypeError("expected a 32-bit fingerprint")
    return f"{result:x}"


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("log", type=Path)
    p.add_argument("--frame", type=int)
    p.add_argument("--all", action="store_true", help="include all captured frames")
    for key in ("ib", "vs", "ps"):
        p.add_argument("--" + key, type=fingerprint)
    for key in ("first", "count", "start"):
        p.add_argument("--" + key, type=int)
    p.add_argument("--image")
    p.add_argument("--trace", action="store_true", help="show candidate image producers in recording order")
    p.add_argument("--resources", action="store_true")
    p.add_argument("--json", action="store_true")
    args = p.parse_args()
    if args.trace and not args.image:
        p.error("--trace requires --image")
    with args.log.open(encoding="utf-8-sig", errors="replace") as stream:
        frames = parse(stream)
    if not frames:
        p.error("no complete draw records")
    if args.frame is not None:
        frames = [f for f in frames if f[0] == str(args.frame)]
        if not frames:
            p.error("frame not recorded")
    elif not args.all:
        frames = frames[-1:]
    conditions = {k: str(getattr(args, k)) for k in ("ib", "vs", "ps", "count", "first", "start")
                  if getattr(args, k) is not None}
    result = []
    for frame, header, rows in frames:
        if header.get("sample") and (args.resources or args.image):
            p.error("image inspection requires a hunting capture")
        if args.trace:
            rows = trace(rows, args.image)
        elif args.image:
            rows = [row for row in rows if any(name == args.image for _, name, _ in images(row))]
        rows = [r for r in rows if all(r.get(k) == v for k, v in conditions.items())]
        if args.resources:
            rows = resources(rows)
        result.append({"frame": int(frame), "capture": header, "rows": rows})
    if args.json:
        print(json.dumps(result, ensure_ascii=False, indent=2))
    else:
        for section in result:
            print("frame", section["frame"], "results", len(section["rows"]), section["capture"])
            for row in section["rows"]:
                print(" ".join(f"{k}={v}" for k, v in row.items()))


if __name__ == "__main__":
    main()
