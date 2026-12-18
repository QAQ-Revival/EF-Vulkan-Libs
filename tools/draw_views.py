"""Views over captured input bindings and the runtime's recording decisions."""

import re

# Compute rows: cst sampled, csu storage image, csb read, csw writable buffer.
IMAGE = re.compile(r"^(target\d+|[vp]st\d+\.\d+|cs[tu]\d+\.\d+|src|dst)$")
WRITTEN = ("target", "csu", "dst")
IDENTITY = re.compile(r"^(?:i|v|swap)\d+$")
BUFFER = re.compile(r"^(index|args|counter|vb\d+|[vp]sb\d+\.\d+|cs[bw]\d+\.\d+)$")
ROUTES = ("custom", "retained", "game", "variant")


def images(row):
    for key, value in row.items():
        if IMAGE.fullmatch(key):
            name, *info = value.split("/")
            if IDENTITY.fullmatch(name):
                yield key, name, info


def omitted(row):
    return row.get("suppressed") == "1" or row.get("action") in ("skip", "suppress")


def trace(rows, target, mip=None, layer=None):
    """Return candidate preceding writers, respecting the reported base mip and layer."""
    wanted = set()
    selected = []
    for row in reversed(rows):
        if omitted(row):
            continue
        slots = [(key, (name, *info[2:4])) for key, name, info in images(row)]
        written = {view for key, view in slots if key.startswith(WRITTEN)}
        if not selected:
            for view in written:
                if view[0] != target:
                    continue
                if mip is not None and (len(view) < 3 or view[1] != str(mip)):
                    continue
                if layer is not None and (len(view) < 3 or view[2] != str(layer)):
                    continue
                wanted.add(view)
        if not wanted.intersection(written):
            continue
        selected.append(row)
        wanted.difference_update(written)
        wanted.update(view for key, view in slots if not key.startswith(WRITTEN))
    return list(reversed(selected))


def resources(rows):
    result = {}
    for row in rows:
        for key, name, info in images(row):
            item = result.setdefault(name, {"image": name, "views": set(), "reads": 0, "writes": 0, "omitted": 0})
            if info:
                item["views"].add("/".join(info))
            if omitted(row):
                item["omitted"] += 1
            else:
                item["writes" if key.startswith(WRITTEN) else "reads"] += 1
    return [dict(item, views=",".join(sorted(item["views"]))) for item in result.values()]


def buffers(row):
    """Show bound byte ranges and the exact index or direct vertex window when known."""
    for slot, value in row.items():
        if not BUFFER.fullmatch(slot):
            continue
        parts = value.split("/")
        if len(parts) not in (3, 4) or not re.fullmatch(r"b\d+", parts[0]):
            continue
        try:
            offset, size = map(int, parts[1:3])
            stride = int(parts[3]) if len(parts) == 4 else 0
        except ValueError:
            continue
        if min(offset, size, stride) < 0:
            continue
        item = {"seq": row.get("seq"), "slot": slot, "buffer": parts[0], "offset": offset, "size": size}
        if slot.startswith(("vsb", "psb")):
            fmt = row.get(slot[:2] + "fmt" + slot[3:], "")
            if fmt.isdecimal():
                item["vkFormat"] = int(fmt)
        if stride:
            item["stride"] = stride
        if slot == "index" and row.get("indexBytes") in ("2", "4"):
            stride = int(row["indexBytes"])
            item["stride"] = stride
        if stride and (slot == "index" or row.get("kind") == "direct"):
            if row.get("first", "").isdigit() and row.get("count", "").isdigit():
                first, count = int(row["first"]), int(row["count"])
                if (first + count) * stride <= size:
                    item.update(drawOffset=offset + first * stride, drawBytes=count * stride)
                else:
                    item["range"] = "outside-binding"
        yield item


def passes(rows):
    """Group by recording generation and pass, even if command buffers interleave."""
    result = {}
    for row in rows:
        key = (row.get("recording"), row.get("pass"))
        if None in key:
            raise ValueError("pass grouping requires recording and pass identifiers")
        item = result.setdefault(key, {"recording": key[0], "pass": key[1], "draws": 0, "actions": {},
                                       "packets": dict.fromkeys(ROUTES, 0), "targets": set(), "failures": {}})
        item["draws"] += 1
        action = row.get("action", "unknown")
        item["actions"][action] = item["actions"].get(action, 0) + 1
        for route in ROUTES:
            if row.get(route, "").isdecimal():
                item["packets"][route] += int(row[route])
        if reason := row.get("failure"):
            item["failures"][reason] = item["failures"].get(reason, 0) + 1
        item["targets"].update(name for slot, name, _ in images(row) if slot.startswith("target"))
    return [dict(item, targets=sorted(item["targets"])) for item in result.values()]
