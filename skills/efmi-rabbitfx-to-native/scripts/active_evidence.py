"""Evidence for direct, field-wise access to an already applied RabbitFX material."""

from collections import defaultdict
import re

from legacy import EXTERNAL, PARAMS, REFERENCE, TEXTURES, symbol
from material_scopes import ACTIVE, SLOTS, transfer, uses_of

MAPS = dict(zip(("ps-t70", "ps-t71", "ps-t72", "ps-t73", "ps-t74", "ps-t60", "ps-t61"),
                ("diffuse", "lightmap", "normal", "discard", "rain", "glow", "cutout")))
NUMBERS = {"x172": "effects_enabled", "y172": "textures_enabled", "x217": "hue_turns",
           "y217": "saturation_offset", "z217": "value_offset", "w217": "intensity"}
PENDING = {"resource" + EXTERNAL + k: v for k, v in TEXTURES.items()}
PENDING.update({"$" + EXTERNAL + k: v for k, v in PARAMS.items()})
PASS = re.compile(r"(^(?:if|elif|else +if) +|(?:\(|&&|\|\|)\s*)ps\s*==\s*"
                  r"\$\\rabbitfx\\rabbitfx(main|shadow)(?=\s*(?:\)|&&|\|\||$))", re.I)
GLOW = {"ps-t60", "x172", "x217", "y217", "z217", "w217"}


def pass_condition(code):
    """Match complete comparisons only. Keep the surrounding boolean expression."""
    if not re.match(r"^(?:if|elif|else +if) +", code, re.I):
        return
    value, count = PASS.subn(lambda m: m[1] + "material." + m[2].lower(), code)
    if count and not REFERENCE.search(value):
        return value


def parts(e):
    lhs, _, rhs = e["code"].partition("=")
    return lhs.strip().lower(), rhs.strip().lower()


def compact(e):
    return re.sub(r"\s+", "", e["code"].lower())


def slot_reset(rows):
    result = {}
    for e in rows:
        k, v = parts(e)
        if (k in SLOTS and v == "null") or (k in NUMBERS and v == "0"):
            result[k] = e
    values = list(result.values())
    if result.keys() != ACTIVE or any(e.get("conditions") != values[0].get("conditions") for e in values):
        return []
    return values


def guarded_fields(rows):
    # A game resource can use exactly the same PS slot. Require both the
    # RabbitFX shader predicate and the corresponding group enable in its arm.
    guards = set()
    for e in rows:
        if e["op"] == "if" and (condition := pass_condition(e["code"])):
            expr = re.sub(r"\s+", "", condition.lower())
            if re.fullmatch(r"if\(material\.main\|\|material\.shadow\)&&draw_type==4(?:&&[^|]+)?", expr):
                guards.add(e["line"])
    for guard in guards:
        inside = [e for e in rows if guard in e.get("conditions", ()) and e.get("fixed")]
        enabled = [(k, e["conditions"]) for e in inside for k, v in [parts(e)]
                   if k in ("x172", "y172") and v == "1"]
        for e in inside:
            key, _ = parts(e)
            group = "x172" if key in GLOW | {"ps-t61"} else "y172"
            if key in ACTIVE and any(group == k and e["conditions"][:len(path)] == path for k, path in enabled):
                yield e


def computed_diffuse(mod, events, callers):
    """A computed texture replaces diffuse immediately before the effect commit."""
    writes = [e for e in events if e.get("fixed")]
    if len(writes) != 1 or not callers:
        return
    e = writes[0]
    match = re.fullmatch(r"ps-t70\s*=\s*ref +(resource\w+)", e["code"], re.I)
    if not match or not e.get("conditions"):
        return
    i = events.index(e)
    resets = events[i + 1:i + 4]
    if ({compact(r) for r in resets if r.get("conditions") == e["conditions"]} !=
            {"$" + EXTERNAL + k + "=0" for k in ("h", "s", "v")}):
        return
    for caller, index in callers:
        following = caller[index + 1:index + 2]
        if not following or following[0]["op"] != "effects" or following[0].get("conditions") != caller[index].get("conditions"):
            return
    resource = symbol(match[1], mod.sources[e["file"].lower()]["namespace"])
    if not any(n.get("type", "").lower() == "texture2d" for n in mod.bindings.get(resource, ())):
        return
    for call in events[:i]:
        if (call["op"] == "call" and call["target"].startswith("customshader") and not call.get("possible_targets")
                and call.get("conditions", [])[:len(e["conditions"])] == e["conditions"]):
            for row in mod.rows.get(call["target"], ()):
                if re.fullmatch(r"cs-u\d+\s*=\s*ref +" + re.escape(match[1]), row.code, re.I):
                    if symbol(match[1], mod.sources[row.file.lower()]["namespace"]) == resource:
                        return e


def paired_fields(mod, captures, restores):
    """Resolve each private temporary back to the same field, not just a slot number."""
    if not captures:
        return
    uses = uses_of(mod, {tmp for group in captures.values() for tmp in group.values()})
    for block, group in captures.items():
        ends = set()
        for field, tmp in group.items():
            matches = restores.get((field, tmp), [])
            if len(matches) != 1:
                break
            end, event = matches[0]
            ends.add(end)
            for owner, row in uses[tmp]:
                if row.section.lower().startswith("resource") and len(mod.rows[owner]) == 1:
                    continue
                if row.section.lower() == "constants" and re.fullmatch(r"global +\$\w+\s*=\s*0(?:\.0*)?", row.code, re.I):
                    continue
                if row.id == event["id"]:
                    continue
                if owner == end and row.line > event["line"] and re.fullmatch(r"resource\w+\s*=\s*null", row.code, re.I):
                    continue
                tr = transfer(row.code)
                if not tr or tr[:2] != ("save", field) or captures.get(owner, {}).get(field) != tmp:
                    break
            else:
                continue
            break
        else:
            if len(ends) == 1 and block not in ends:
                yield block, ends.pop()


def paired_flag(rows, other, slot, operation):
    """The same bit set after the override must guard its matching restore."""
    flags = {parts(rows[i + 1])[0] for i, e in enumerate(rows[:-1])
             if e["op"] == operation and (operation == "effects" or parts(e)[0] == slot)
             and re.fullmatch(r"\$\w+=1", compact(rows[i + 1]))
             and e.get("conditions") == rows[i + 1].get("conditions")}
    for event in other:
        if event["op"] != "if" or compact(event)[2:] not in flags:
            continue
        if any(parts(e)[0] == slot and event["line"] in e.get("conditions", []) for e in other):
            return True
    return False


def guarded_snapshot(rows, other, saved, restored):
    if len(saved) != len(ACTIVE) or len(restored) != len(ACTIVE):
        return False
    start, finish = saved[0].get("conditions"), restored[0].get("conditions")
    if not start or not finish or len(start) != 1 or len(finish) != 1:
        return False
    if not all(e.get("conditions") == start for e in saved) or not all(e.get("conditions") == finish for e in restored):
        return False
    guard = next((compact(e) for e in rows if e["line"] == start[0]), "")
    if not re.fullmatch(r"if!\$\w+", guard):
        return False
    flag = guard[3:]
    return (any(e["line"] == finish[0] and compact(e) == "if" + flag for e in other)
            and any(compact(e) == flag + "=1" and e.get("conditions") == start for e in rows)
            and any(compact(e) == flag + "=0" and e.get("conditions") == finish for e in other)
            and {"clear-effects", "clear-textures"} <=
            {e["op"] for e in rows if e.get("conditions") == start and e["line"] > saved[-1]["line"]})


def linked_reset(block, end, callers, scoped):
    # A complete reset alone could belong to a custom shader. Require common
    # callers with a verified pass-specific writer between this pair.
    found = False
    if len(callers[block]) != len(callers[end]):
        return False
    for parent, index in callers[block]:
        suffix = parent[index + 1:]
        stop = next((i for i, e in enumerate(suffix) if e.get("target") == end), None)
        if stop is None or suffix[stop].get("conditions") != parent[index].get("conditions"):
            return False
        found |= any(e.get("target") in scoped for e in suffix[:stop])
    return found


def evidence(mod):
    """Return allowed line IDs with the independent evidence used for each."""
    allowed = {}
    callers = defaultdict(list)
    captures = defaultdict(dict)
    restores = defaultdict(list)
    fixed = {}
    invalid = set()
    by_temp = {}
    aliases = set()
    for block, events in mod.blocks.items():
        for i, e in enumerate(events):
            if e["op"] == "call":
                callers[e["target"]].append((events, i))
            if e["op"] == "alias" and e["name"].startswith("commandlist"):
                aliases.update((e["name"], e["target"]))
        if (not events or not events[0]["section"].lower().startswith(("commandlist", "textureoverride"))
                or block in mod.non_draw
                or not any(e.get("fixed") for e in events)
                or any(e["phase"] != "pre" or e["op"] in ("directive", "unresolved") for e in events)):
            continue
        fixed[block] = [e for e in events if e.get("fixed")]
        for e in events:
            part = transfer(e["code"])
            if not part:
                continue
            mode, field, temp = part
            tmp = symbol(temp, mod.sources[e["file"].lower()]["namespace"])
            if mode == "save":
                if field in captures[block]:
                    invalid.add(block)
                captures[block][field] = tmp
            else:
                restores[field, tmp].append((block, e))
            by_temp[e["id"]] = part
    pairs = {b: end for b, end in paired_fields(mod, captures, restores)
             if b not in invalid | aliases and end not in aliases}

    def grant(events, why):
        for e in events:
            allowed[e["id"]] = why

    def pair(block, why):
        end = pairs[block]
        for owner in (block, end):
            for e in mod.blocks[owner]:
                if e["id"] in by_temp:
                    mode, field, temp = by_temp[e["id"]]
                    tmp = symbol(temp, mod.sources[e["file"].lower()]["namespace"])
                    if captures[block].get(field) == tmp:
                        grant([e], why)

    scoped = set()
    glow = {}
    for block, events in mod.blocks.items():
        if block not in fixed or block in aliases:
            continue
        guarded = list(guarded_fields(events))
        if guarded:
            grant(guarded, "pass-and-enable")
            scoped.add(block)
        if e := computed_diffuse(mod, events, callers[block]):
            grant([e], "computed-diffuse")

    for block, end in pairs.items():
        rows, other = mod.blocks[block], mod.blocks[end]
        fields = set(captures[block])
        regs = fields & ACTIVE
        pending = {PENDING[k] for k in fields - ACTIVE}
        ops = {e["op"] for e in rows}
        if regs == ACTIVE and not pending:
            # Conditional scopes keep each load/store and original predicate.
            # Never replace a conditional pair with an unconditional stack op.
            if guarded_snapshot(rows, other, fixed[block], fixed[end]):
                pair(block, "guarded-group-snapshot")
            elif slot_reset(rows) and linked_reset(block, end, callers, scoped):
                pair(block, "reset-and-snapshot")
                grant(slot_reset(rows), "complete-reset")
                for target in fixed:
                    if (target not in aliases and callers[target] and all(any(e.get("target") == block for e in parent[:i])
                                               and any(e.get("target") == end for e in parent[i + 1:])
                                               for parent, i in callers[target])):
                        grant(slot_reset(mod.blocks[target]), "complete-reset")
        elif regs == GLOW and not pending:
            hsv = {"$" + EXTERNAL + k + "=" + v for k, v in
                   (("h", "x217*360"), ("s", "y217*100"), ("v", "z217*100"))}
            found = [e for e in rows if compact(e) in hsv]
            if ({compact(e) for e in found} == hsv and "effects" in ops
                    and any(e.get("field") == "glow" for e in rows)
                    and paired_flag(rows, other, "ps-t60", "effects")):
                glow[block] = end
                pair(block, "applied-glow-snapshot")
                grant(found, "applied-hsv")
        elif regs == {"ps-t70", "ps-t71", "ps-t72", "y172"} and pending == {"diffuse", "lightmap", "normal"}:
            pair(block, "matching-base-snapshot")
        elif (regs == ACTIVE - {"ps-t73", "ps-t74"} and pending == {"cutout", "glow", *PARAMS.values()}
              and "effects" in ops and any(e["id"] in allowed for e in fixed[block])):
            pair(block, "pass-and-effect-snapshot")

    for block, rows in fixed.items():
        if block in pairs and captures[block].keys() == {"ps-t70"} and len(rows) == 2:
            read, write = rows
            if (read["line"] + 1 == write["line"] and parts(write)[0] == "ps-t70"
                    and (source := re.fullmatch(r"(?:ref|reference) +(resource[\w\\]+)", parts(write)[1]))
                    and mod.possible_image(symbol(source[1], mod.sources[write["file"].lower()]["namespace"]))
                    and read.get("conditions") == write.get("conditions")
                    and paired_flag(mod.blocks[block], mod.blocks[pairs[block]], "ps-t70", "binding")
                    and any(e["op"] == "call" and glow.get(e["target"]) == pairs[block] for e in mod.blocks[block])):
                pair(block, "paired-diffuse")
                grant([write], "paired-diffuse")
    return allowed
