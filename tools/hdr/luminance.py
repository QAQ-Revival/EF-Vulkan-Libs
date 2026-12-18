"""Summarise the anonymous luminance histograms of a manual capture. Output is JSON.

    python -B tools/hdr/luminance.py ef-vulkan.log
    python -B tools/hdr/luminance.py ef-vulkan.log --frame 4211 --text

Each row describes one colour image as a small screen pass read it. Buckets are
half stops of linear value. Bucket 24 starts at 1.0. A pair joins the input of a
pass with a later reading of that pass's own output. Nothing here selects an
output colour space.
"""

import argparse
from collections import Counter
import json
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import draw_report

BUCKETS = 48
UNITY = 24
FLOAT_RGB = {2, 10, 26}
COUNTS = ("texels", "lumaBelow", "lumaAbove", "channelBelow", "channelAbove", "negative", "nonfinite")


def histogram(text):
    """Expand 'first:count,count' into all buckets. '-' is an empty histogram."""
    counts = [0] * BUCKETS
    if text == "-":
        return counts
    first, _, values = text.partition(":")
    values = [int(v) for v in values.split(",")]
    start = int(first)
    if start < 0 or start + len(values) > BUCKETS or min(values) < 0:
        raise ValueError("histogram outside the bucket range")
    counts[start:start + len(values)] = values
    return counts


def stop(counts, below, above, fraction):
    """Upper edge, in stops relative to 1.0, of the bucket holding a quantile."""
    total = below + above + sum(counts)
    if not total:
        return None
    wanted, seen = fraction * total, below
    if seen >= wanted:
        return float("-inf")
    for index, count in enumerate(counts):
        seen += count
        if seen >= wanted:
            return (index + 1 - UNITY) / 2
    return float("inf")


def describe(row):
    """Turn one log row into numbers. Rows that fail to parse are dropped."""
    try:
        item = {key: int(row[key]) for key in ("frame", "recording", "pass", "seq")}
        name, extent, fmt, mip, layer, _ = row["image"].split("/")
        item.update(slot=row["slot"], image=row["image"], key=[name, int(mip), int(layer)],
                    extent=extent, format=int(fmt))
        if "parent" in row:
            item["parent"] = row["parent"]
        if "skipped" in row:
            return dict(item, skipped=row["skipped"])
        item.update({key: int(row[key]) for key in COUNTS})
        item["top"] = float(row["top"])
        for key in ("alphaZero", "alphaOne"):
            if key in row:
                item[key] = int(row[key])
        luma, channel = histogram(row["luma"]), histogram(row["channel"])
    except (KeyError, ValueError):
        return None
    valid = item["texels"] - item["nonfinite"]
    above = sum(channel[UNITY:]) + item["channelAbove"]
    item.update(luma=luma, channel=channel, aboveUnity=above, share=above / valid if valid else 0.0)
    item["stops"] = {name: stop(luma, item["lumaBelow"], item["lumaAbove"], fraction)
                     for name, fraction in (("p50", 0.5), ("p99", 0.99), ("p999", 0.999))}
    # A float format can hold extended values. Only the counts show that it did.
    item["extended"] = item["format"] in FLOAT_RGB and item["top"] > 1.0 and above > 0
    return item


def parse(lines):
    """Rows of the latest launch by frame. A recording can retire after its frame closes."""
    frames = {}
    for raw in lines:
        if not raw.endswith("\n"):
            continue
        line = raw.strip()
        if line.startswith("EF-Vulkan-Libs ready "):
            frames.clear()
        elif line.startswith("hunt luminance "):
            if item := describe(draw_report.fields(line)):
                frames.setdefault(item["frame"], []).append(item)
    return frames


def pairs(rows, draws):
    """Join each measured input with the next reading of its consumer's own colour output."""
    targets = {}
    for draw in draws:
        outputs = []
        for slot in range(8):
            parts = draw.get(f"target{slot}", "").split("/")
            if len(parts) == 6 and parts[3].isdigit() and parts[4].isdigit():
                outputs.append([parts[0], int(parts[3]), int(parts[4])])
        if draw.get("seq", "").isdigit():
            targets[int(draw["seq"])] = outputs
    measured = sorted((r for r in rows if "skipped" not in r), key=lambda r: r["seq"])
    found = []
    for source in measured:
        for output in targets.get(source["seq"], []):
            later = next((r for r in measured if r["seq"] > source["seq"] and r["key"] == output), None)
            if later is None:
                continue
            if not source["extended"]:
                verdict = "display-range-input"
            elif later["extended"]:
                verdict = "keeps-extended-range"
            else:
                verdict = "confines-to-unity" if later["top"] <= 1.0 else "reduces-extended-range"
            found.append({"consumer": source["seq"], "slot": source["slot"], "input": source["image"],
                          "output": later["image"], "readBy": later["seq"],
                          "inputTop": source["top"], "outputTop": later["top"],
                          "inputShare": source["share"], "outputShare": later["share"], "verdict": verdict})
    return found


def report(lines, frame=None):
    lines = list(lines)
    measured = parse(lines)
    draws = {int(number): rows for number, _, rows in draw_report.parse(lines) if number.isdigit()}
    result = {}
    for number in sorted(measured):
        if frame is not None and number != frame:
            continue
        rows = measured[number]
        result[str(number)] = {
            "rows": sorted(rows, key=lambda r: (r["seq"], r["slot"])),
            "skipped": dict(Counter(r["skipped"] for r in rows if "skipped" in r)),
            "pairs": pairs(rows, draws.get(number, [])),
        }
    return result


def text(result):
    out = []
    for number, frame in result.items():
        out.append(f"frame {number}")
        for row in frame["rows"]:
            head = f"  seq {row['seq']:>4} {row['slot']:<9} {row['image']}"
            if "skipped" in row:
                out.append(f"{head} skipped={row['skipped']}")
                continue
            stops = " ".join(f"{k}={v:+.1f}" if v is not None else f"{k}=-" for k, v in row["stops"].items())
            out.append(f"{head} top={row['top']:g} above1={row['share']:.4%} {stops}"
                       f"{' extended' if row['extended'] else ''}")
        for pair in frame["pairs"]:
            out.append(f"  pass at seq {pair['consumer']}: {pair['input']} top={pair['inputTop']:g} -> "
                       f"{pair['output']} top={pair['outputTop']:g} {pair['verdict']}")
    return "\n".join(out)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("log", type=Path)
    p.add_argument("--frame", type=int)
    p.add_argument("--text", action="store_true", help="print a short table instead of JSON")
    args = p.parse_args()
    with args.log.open(encoding="utf-8", errors="replace") as file:
        result = report(file, args.frame)
    print(text(result) if args.text else json.dumps(result, indent=1))


if __name__ == "__main__":
    main()
