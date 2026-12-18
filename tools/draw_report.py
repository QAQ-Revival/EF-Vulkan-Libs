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

from draw_views import IMAGE, ROUTES, buffers, images, passes, resources, trace

PASS = re.compile(r"^passes (\d+) (\d+)/(\d+) ([0-9a-fA-F]+)\[(\d+)\+(\d+)\] (.*)$")


def fields(text):
    return dict(token.split("=", 1) for token in text.split() if "=" in token)


def parse(lines, arguments=False, dispatches=False):
    """Discard incomplete captures, including a partially written final frame.

    With dispatches, compute rows (kind=dispatch) stay between the draws they
    were recorded among. The capture's draw count still checks completeness.
    """
    pending, draws, samples, presents = None, [], [], {}
    ordered = []
    observed = {}
    for raw in lines:
        if not raw.endswith("\n"):
            continue
        line = raw.strip()
        if line.startswith("EF-Vulkan-Libs ready "):
            pending, draws, samples, presents = None, [], [], {}
            observed.clear()
        elif arguments and line.startswith("hunt arguments "):
            item = fields(line)
            if "frame" in item and item.get("observed") == "passEnd" and "sampled" in item:
                records = observed.setdefault(item["frame"], [])
                item["seq"] = str(len(records) + 1)
                records.append(item)
        elif line.startswith("hunt present "):
            present = fields(line)
            if "frame" in present and ("result" in present or "groupResult" in present):
                presents.setdefault(present["frame"], []).append(present)
        elif line.startswith("hunt begin "):
            head = fields(line)
            pending, ordered = [], []
        elif pending is not None and line.startswith("hunt draw "):
            pending.append(fields(line))
            ordered.append(pending[-1])
        elif pending is not None and dispatches and line.startswith(("hunt dispatch ", "hunt transfer ")):
            row = fields(line)
            ordered.append(dict(row, operation=row.get("kind"), kind=line.split()[1]))
        elif pending is not None and line.startswith("hunt end "):
            frame = fields(line).get("frame")
            if (frame and frame == head.get("frame") and head.get("records") == str(len(pending))):
                draws.append((frame, head, ordered if dispatches else pending))
            pending = None
        elif line.startswith("passes ") and not draws:
            match = PASS.match(line)
            if not match:
                continue
            frame, a, b, ib, first, count, details = match.groups()
            if not samples or samples[-1][0] != frame:
                samples.append((frame, {"sample": True}, []))
            row = fields(details)
            # A repeated customVS field describes another packet of the same
            # draw. A dict of the tokens alone keeps only the final packet.
            custom = re.findall(r"(?:^|\s)customVS=(\S+)", details)
            if custom:
                row["customVS"] = ",".join(custom)
                row["custom"] = str(sum(v.endswith(("/invertY", "/keepY")) for v in custom))
                row["retained"] = str(sum(v.endswith("/game") for v in custom))
            if decision := re.search(r"(?:^|\s)(skip|game|error)\+(\d+)(?:\s|$)", details):
                row["requested"], row["planned"] = decision.groups()
            if instances := re.fullmatch(r"(\d+)\+(\d+)", row.get("i", "")):
                row["start"], row["instances"] = instances.groups()
            if extent := re.fullmatch(r"(\d+)x(\d+)", row.get("extent", "")):
                row["width"], row["height"] = extent.groups()
            row.update(ib=ib, first=first, count=count, repeats=a + "/" + b, kind="sample")
            samples[-1][2].append(row)
    # A submission may end the frame before or after the driver returns.
    for number, header, _ in draws:
        if number in presents:
            header["presents"] = presents[number]
    if arguments:
        # A recording can retire before or after the frame closes. Never
        # promote observations to draw decisions or fill missing HDR inputs.
        return [(frame, dict(head, observed="passEnd", argumentRows=len(observed.get(frame, []))),
                 observed.get(frame, [])) for frame, head, _ in draws]
    return draws or samples


def fingerprint(value):
    try:
        result = int(value, 16)
    except ValueError:
        raise argparse.ArgumentTypeError("expected a hexadecimal fingerprint") from None
    if not 0 <= result < 1 << 32:
        raise argparse.ArgumentTypeError("expected a 32-bit fingerprint")
    return f"{result:x}"


def shader_hash(value):
    digits = value.lower().removeprefix("0x")
    if not re.fullmatch("[0-9a-f]{16}", digits) or not int(digits, 16):
        raise argparse.ArgumentTypeError("expected a 16-digit shader hash")
    return digits


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("log", type=Path)
    p.add_argument("--frame", type=int)
    p.add_argument("--all", action="store_true", help="include all captured frames")
    p.add_argument("--arguments", action="store_true", help="show only indirect arguments sampled at pass end")
    for key in ("ib", "vs", "ps"):
        p.add_argument("--" + key, type=fingerprint)
    for stage in ("vs", "ps"):
        p.add_argument("--" + stage + "-hash", dest=stage + "Hash", type=shader_hash)
    numbers = ("first", "count", "start", "base", "instances", "width", "height", "outputs",
               "recording", "pass", "seq", "indirect")
    for key in numbers:
        p.add_argument("--" + key, type=int)
    p.add_argument("--kind", choices=("indexed", "direct", "sample", "dispatch", "transfer"))
    p.add_argument("--dispatches", action="store_true", help="keep recorded dispatches and image transfers in order")
    p.add_argument("--action", choices=("replace", "append", "conditional", "fallback", "original", "skip", "suppress"))
    p.add_argument("--failure")
    p.add_argument("--route", choices=ROUTES, help="require at least one packet on this shader path")
    p.add_argument("--custom-vs", action="store_true", help="keep ordinary samples with an explicit vertex decision")
    p.add_argument("--image")
    p.add_argument("--mip", type=int)
    p.add_argument("--layer", type=int)
    p.add_argument("--buffer", help="buffer serial, e.g. b15")
    p.add_argument("--trace", action="store_true", help="show candidate image producers in recording order")
    mode = p.add_mutually_exclusive_group()
    mode.add_argument("--resources", action="store_true")
    mode.add_argument("--buffers", action="store_true", help="list bound byte ranges and resolved draw windows")
    mode.add_argument("--passes", action="store_true", help="summarise recorded render passes")
    output = p.add_mutually_exclusive_group()
    output.add_argument("--json", action="store_true")
    output.add_argument("--html", type=Path, help="save a standalone interactive draw and binding viewer")
    args = p.parse_args()
    if args.arguments and (args.image or args.resources or args.passes or args.ib or args.custom_vs
                           or args.action or args.failure or args.route):
        p.error("--arguments provides pass-end parameters and buffer ranges only")
    if args.html and (args.buffers or args.passes or args.resources):
        p.error("--html needs individual draws, omit summary options")
    if args.html and (args.html.suffix.lower() != ".html" or args.html.resolve() == args.log.resolve()):
        p.error("--html requires a separate .html output file")
    if not args.image and (args.trace or args.mip is not None or args.layer is not None):
        p.error("--trace, --mip and --layer require --image")
    with args.log.open(encoding="utf-8-sig", errors="replace") as stream:
        frames = parse(stream, arguments=args.arguments,
                       dispatches=args.dispatches or args.trace or args.kind in ("dispatch", "transfer"))
    if not frames:
        p.error("no complete draw records")
    if args.frame is not None:
        frames = [f for f in frames if f[0] == str(args.frame)]
        if not frames:
            p.error("frame not recorded")
    elif not args.all:
        frames = frames[-1:]
    keys = ("ib", "vs", "ps", "vsHash", "psHash", "kind", "action", "failure") + numbers
    conditions = {k: str(getattr(args, k)) for k in keys
                  if getattr(args, k) is not None}
    result = []
    for frame, header, rows in frames:
        if header.get("sample") and (args.resources or args.image or args.buffer or args.buffers or args.passes
                                     or args.action or args.failure or args.route in ("game", "variant")):
            p.error("requested detail requires a hunting capture")
        if args.trace:
            rows = trace(rows, args.image, args.mip, args.layer)
        elif args.image:
            rows = [row for row in rows if any(
                name == args.image and (args.mip is None or len(info) > 2 and info[2] == str(args.mip))
                and (args.layer is None or len(info) > 3 and info[3] == str(args.layer))
                for _, name, info in images(row))]
        rows = [r for r in rows if all(r.get(k) == v for k, v in conditions.items())]
        if args.custom_vs:
            rows = [r for r in rows if "customVS" in r]
        if args.route:
            rows = [r for r in rows if r.get(args.route, "").isdecimal() and int(r[args.route]) > 0]
        if args.buffer and not args.buffers:
            rows = [r for r in rows if any(b["buffer"] == args.buffer for b in buffers(r))]
        if args.resources:
            rows = resources(rows)
        elif args.buffers:
            rows = [b for row in rows for b in buffers(row) if not args.buffer or b["buffer"] == args.buffer]
        elif args.passes:
            try:
                rows = passes(rows)
            except ValueError as exc:
                p.error(str(exc))
        result.append({"frame": int(frame), "capture": header, "rows": rows})
    if args.html:
        for section in result:
            for row in section["rows"]:
                if views := list(buffers(row)):
                    row["bindings"] = views
        template = Path(__file__).with_name("draw_viewer.html").read_text(encoding="utf-8")
        payload = json.dumps(result, ensure_ascii=False, separators=(",", ":")).replace("<", "\\u003c")
        args.html.write_text(template.replace("__CAPTURE__", payload), encoding="utf-8")
    elif args.json:
        print(json.dumps(result, ensure_ascii=False, indent=2))
    else:
        for section in result:
            print("frame", section["frame"], "results", len(section["rows"]), section["capture"])
            for row in section["rows"]:
                print(" ".join(f"{k}={v}" for k, v in row.items()))


if __name__ == "__main__":
    main()
