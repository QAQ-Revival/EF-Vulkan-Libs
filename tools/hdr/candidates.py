"""Find scene-colour inputs to review in a draw hunting log. Output is JSON.

    python -B tools/hdr/candidates.py capture.log --frame 18 --swap swap9
    python -B tools/hdr/candidates.py capture.log --notes review.json --intervals pair.json

A probe is a proposed measurement boundary. No result establishes HDR support.
"""

import argparse
from bisect import bisect_left
from collections import defaultdict
from dataclasses import dataclass
from hashlib import sha256
import json
from pathlib import Path
import re
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import draw_report
from hdr.intervals import evaluate

# DXGI view formats from vulkan/resources/images.cpp. UNORM10, single-channel
# exposure, and compressed textures carry no scene-colour evidence here.
FLOAT_RGB = {2, 10, 26}
UNORM8 = {28, 29, 87, 91}
DEPTH = {40, 45, 55}
AUXILIARY = {"depth", "bloom", "lut", "exposure", "surface", "lighting", "ui", "video"}
ROLES = AUXILIARY | {"scene", "linear-post", "tonemap", "display", "mixed"}


@dataclass(frozen=True)
class View:
    name: str
    extent: str
    fmt: int
    mip: int = 0
    layer: int = 0

    @property
    def key(self):
        return self.name, self.mip, self.layer

    @property
    def label(self):
        base = f"{self.name}/{self.extent}/{self.fmt}"
        return base if self.name.startswith("swap") else f"{base}/{self.mip}/{self.layer}"


def bindings(row):
    # Keep unresolved entries, including '-' which draw_report.images omits.
    slots = {key: None for key in row if draw_report.IMAGE.fullmatch(key)}
    for slot, name, info in draw_report.images(row):
        swap = name.startswith("swap")
        if name.startswith("v") or len(info) != (2 if swap else 5):
            continue
        if not re.fullmatch(r"[1-9][0-9]*x[1-9][0-9]*", info[0]):
            continue
        if not swap and not re.fullmatch(r"[a-fA-F0-9]+", info[-1]):
            continue
        numbers = info[1:] if swap else info[1:-1]
        if all(x.isdecimal() for x in numbers):
            slots[slot] = View(name, info[0], *map(int, numbers))
    return slots


def signature(frame):
    """Bind manual annotations to the exact recorded sequence."""
    payload = json.dumps(frame, sort_keys=True, separators=(",", ":"))
    return sha256(payload.encode("utf-8")).hexdigest()


def presentation(header, sink):
    """Queue acceptance is evidence for a sink, never a display measurement."""
    events = [p for p in header.get("presents", ()) if p.get("image") == sink.name]
    if len(events) != 1:
        return {"status": "multiple" if events else "missing"}
    event = events[0]
    if "groupResult" in event:
        return {"status": "group-only"}
    if event.get("result") not in {"0", "1000001003"}:  # VK_SUCCESS, VK_SUBOPTIMAL_KHR
        return {"status": "failed"}
    if event.get("extent") and event["extent"] != sink.extent:
        return {"status": "inconsistent-extent"}
    if (not event.get("extent") or not re.fullmatch(r"s[0-9]+", event.get("chain", "")) or
            not all(event.get(k, "").isdecimal() for k in ("index", "vkFormat", "colorSpace"))):
        return {"status": "incomplete"}
    return {"status": "accepted", "chain": event["chain"], "index": int(event["index"]),
            "vkFormat": int(event["vkFormat"]), "colorSpace": int(event["colorSpace"]),
            "result": int(event["result"])}


class Graph:
    """Index recorded writes once. A view number alone cannot identify a mip."""

    def __init__(self, rows, require_rgb=False):
        self.require_rgb = require_rgb
        self.rows = rows
        self.slots = [bindings(row) for row in rows]
        self.writers = defaultdict(list)
        self.gaps = []
        self.swaps = {}
        for index, slots in enumerate(self.slots):
            if self.rows[index].get("action") == "skip":
                continue
            for slot, view in slots.items():
                if not slot.startswith("target") or slot == "target8":
                    continue
                if view is None:
                    self.gaps.append(index)
                    continue
                self.writers[view.key].append(index)
                if view.name.startswith("swap"):
                    self.swaps[view.name] = view

    def walk(self, sink, review, present):
        result = {"swap": sink.name, "present": present, "status": "blocked", "steps": [], "ignored": []}
        if present["status"] in {"failed", "inconsistent-extent"}:
            return dict(result, reason="present-" + present["status"])
        notes = review.get("passes", {})
        checked = review.get("unfiltered") is True and present["status"] == "accepted"
        current, before, pair = sink, len(self.rows), None

        def finish(reason):
            return dict(result, reason=reason)

        # Each edge must move strictly backwards. Follow a single colour path
        # only when the other inputs are accounted for.
        while True:
            writers = self.writers[current.key]
            pos = bisect_left(writers, before) - 1
            if pos < 0:
                return finish("no-preceding-writer")
            index = writers[pos]
            gap = bisect_left(self.gaps, before) - 1
            if gap >= 0 and self.gaps[gap] > index:
                return finish("unresolved-intervening-target")
            row, slots = self.rows[index], self.slots[index]
            if row.get("action") in ("replace", "append", "conditional"):
                return finish("modified-draw-bindings")
            seq = index + 1
            note = notes.get(row["seq"], {})
            role, write = note.get("role"), note.get("write", "unknown")
            if role is not None and role not in ROLES:
                return finish("unknown-role")
            if write not in {"replace", "overlay", "unknown"}:
                return finish("unknown-coverage")
            outputs = [v for s, v in slots.items() if s.startswith("target") and s != "target8"]
            if None in outputs or outputs.count(current) != 1:
                return finish("unresolved-or-reinterpreted-target")
            slot = next(s for s, v in slots.items() if s.startswith("target") and s != "target8" and v == current)
            rgb = row.get("rgb" + slot[6:])
            if rgb is not None:
                if rgb not in {"direct", "blend"}:
                    return finish("unsupported-colour-write")
                if write == "replace" and rgb != "direct":
                    return finish("blended-replacement")
            elif self.require_rgb:
                return finish("missing-colour-state")
            if not current.fmt or current.fmt in DEPTH:
                return finish("unknown-or-depth-format")
            if pair:
                pair.setdefault("producer", seq)
            step = {"seq": seq, "output": current.label, "role": role or "unknown"}
            if rgb is not None:
                step["rgb"] = rgb
            result["steps"].append(step)
            ps = row.get("ps", "")
            if row.get("suppressed") != "0" or not re.fullmatch(r"[0-9a-fA-F]{1,8}", ps) or not int(ps, 16):
                checked = False

            # Only a reviewed display overlay may reveal a previous writer.
            if role == "ui" and write == "overlay" and pos and not pair:
                result["ignored"].append([seq, "overlay", role])
                before = index
                continue
            if role in AUXILIARY:
                return finish("excluded-" + role)
            if role == "mixed":
                return finish("unresolved-mix")
            if write == "overlay" or (pos and write != "replace"):
                result["writer_history"] = [j + 1 for j in writers[max(0, pos-3):pos+1]]
                return finish("unconfirmed-load-or-blend")
            if role is None or write != "replace":
                checked = False
            if pair and current.fmt not in FLOAT_RGB:
                return finish("normalised-or-unknown-upstream")

            reads = {s: v for s, v in slots.items() if not s.startswith("target")}
            if any(not v or not v.fmt for v in reads.values()):
                return finish("unresolved-view")
            if any(v.key == current.key for v in reads.values()):
                return finish("same-view-feedback")
            aux = note.get("aux", {})
            if any(s not in reads or tag not in AUXILIARY for s, tag in aux.items()):
                return finish("invalid-auxiliary-tag")
            for slot, view in list(reads.items()):
                tag = aux.get(slot) or ("depth" if view.fmt in DEPTH else None)
                if tag:
                    if tag in {"ui", "video"} and (pair or role != "display"):
                        return finish("unresolved-mix")
                    result["ignored"].append([seq, slot, tag])
                    del reads[slot]

            if role == "scene" and reads:
                return finish("unreviewed-scene-inputs")
            if len(reads) > 1:
                result["unresolved_slots"] = {s: v.label for s, v in reads.items()}
                return finish("multiple-inputs-need-review")
            if not reads:
                if not pair:
                    return finish("no-observed-float-boundary")
                if role not in {"scene", None}:
                    return finish("missing-colour-input")
                ready = checked and role == "scene" and pair["reviewed_tonemap"]
                result.update(pair=pair, status="probe" if ready else "review")
                if present["status"] != "accepted":
                    return finish("unconfirmed-presentation")
                return finish("marked-scene-path" if ready else "verify-pass-semantics")

            slot, source = next(iter(reads.items()))
            if not slot.startswith("pst") or not source.name.startswith("i"):
                return finish("not-an-offscreen-fragment-input")
            if slot != note.get("scene_input"):
                if "scene_input" in note:
                    return finish("wrong-reviewed-input")
                checked = False
            if role == "tonemap":
                if pair and pair["reviewed_tonemap"]:
                    return finish("multiple-tone-stages")
                if source.fmt not in FLOAT_RGB:
                    return finish("no-float-input-to-tonemap")
            if role == "display" and pair and pair["reviewed_tonemap"]:
                return finish("display-data-before-tonemap")
            possible = current.fmt in UNORM8 or current.name.startswith("swap")
            if role == "tonemap" or (role is None and not pair and possible and source.fmt in FLOAT_RGB):
                pair = {"consumer": seq, "binding": slot, "before": source.label,
                        "after": current.label, "reviewed_tonemap": role == "tonemap"}
            current, before = source, index


def analyse(frame, notes=None, swap=None):
    number, header, rows = frame
    report = {"frame": int(number), "paths": []}
    if header.get("sample"):
        return dict(report, blocked="ordinary-sample-has-no-image-graph")
    if header.get("filtered", "0") != "0":
        return dict(report, blocked="filtered-recording")
    if header.get("dropped") != "0" or header.get("matches") != str(len(rows)):
        return dict(report, blocked="dropped-or-incomplete")
    if any(row.get("seq") != str(i) for i, row in enumerate(rows, 1)):
        return dict(report, blocked="sequence-gap")
    if any(row.get("suppressed", "0") != "0" for row in rows):
        return dict(report, blocked="contains-suppressed-draws")
    if any(header.get(key, "0") != "0" for key in ("unresolvedIndirect", "uninspected")):
        return dict(report, blocked="incomplete-indirect-draws")
    report["signature"] = signature(frame)
    review = (notes or {}).get(number)
    if review is not None and (not isinstance(review, dict) or review.get("signature") != report["signature"]):
        return dict(report, blocked="different-recording")
    graph = Graph(rows, require_rgb="filtered" in header)
    report["paths"] = [graph.walk(v, review or {}, presentation(header, v))
                       for name, v in graph.swaps.items()
                       if swap is None or name == swap]
    if not report["paths"]:
        report["blocked"] = "no-observed-swap-write"
    return report


def read_object(path):
    value = json.loads(path.read_text(encoding="utf-8-sig"))
    if not isinstance(value, dict):
        raise ValueError("Expected a JSON object")
    return value


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("log", type=Path)
    choice = parser.add_mutually_exclusive_group()
    choice.add_argument("--frame", type=int)
    choice.add_argument("--all", action="store_true", help="Inspect all complete frames from the latest launch")
    parser.add_argument("--swap", help="One recorded swap view, e.g. swap9")
    parser.add_argument("--notes", type=Path, help="Optional independent pass annotations by frame")
    parser.add_argument("--intervals", type=Path, help="Optional anonymous luminance bounds for a single pair")
    args = parser.parse_args()
    try:
        with args.log.open(encoding="utf-8-sig", errors="replace") as stream:
            frames = draw_report.parse(stream)
        if args.frame is not None:
            frames = [f for f in frames if f[0] == str(args.frame)]
        elif not args.all:
            frames = frames[-1:]
        if not frames:
            parser.error("No complete matching frame")
        notes = read_object(args.notes) if args.notes else {}
        reports = [analyse(frame, notes, args.swap) for frame in frames]
        if args.intervals:
            if len(reports) != 1:
                parser.error("Select one frame for --intervals")
            reports[0]["measurement"] = evaluate(reports[0], read_object(args.intervals))
    except (OSError, ValueError, TypeError, AttributeError) as exc:
        parser.error(str(exc))
    print(json.dumps(reports, indent=2))


if __name__ == "__main__":
    main()
