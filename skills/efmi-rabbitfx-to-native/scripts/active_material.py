"""Emit evidenced applied-state edits in the units used by the original shader."""

import re

from active_evidence import MAPS, NUMBERS, PENDING, evidence
from legacy import EXTERNAL, PARAMS, REFERENCE, symbol
from material_scopes import SLOTS, transfer


def active_command(mod, e, why):
    """Translate authorised statements in place, without committing pending fields."""
    key, value = (s.strip() for s in e["code"].split("=", 1))
    lhs, rhs = key.lower(), value.lower()
    ns = mod.sources[e["file"].lower()]["namespace"]
    caps = {"active-material"}
    if why == "applied-hsv":
        field = PARAMS[lhs.removeprefix("$" + EXTERNAL)]
        number = NUMBERS.get(rhs[:4])
        if not number:
            return None, set()
        caps.add("glow")
        e["reads_active"] = number
        return f"material.{field} = material.active.{number}{value[4:]}", caps
    tr = transfer(e["code"])
    if tr and tr[1] in PENDING:
        mode, name, temp = tr
        caps.add("material-state")
        field = PENDING[name]
        if mode == "save":
            e["reads_pending"] = [field]
            e["pending_temp"] = symbol(temp, ns)
            ref = "ref " if name.startswith("resource") else ""
            return f"{key} = {ref}material.{field}", caps
        e["pending_source"] = symbol(temp, ns)
        if field in ("glow", "rain", "cutout", "discard"):
            caps.add(field)
        if name.startswith("$"):
            caps.add("glow")
        return f"material.{field} = {value}", caps
    if lhs in MAPS:
        field = MAPS[lhs]
        if rhs != "null":
            ref = re.fullmatch(r"(?:ref|reference) +(resource[\w\\]+)", value, re.I)
            if not ref or not mod.possible_image(symbol(ref[1], ns)):
                return None, set()
            e["active_source"] = symbol(ref[1], ns)
            value = "ref " + ref[1]
            if field in ("glow", "rain", "cutout", "discard"):
                caps.add(field)
        e["writes_active"] = field
        return f"material.active.{field} = {value}", caps
    if lhs in NUMBERS and value and not REFERENCE.search(value):
        tokens = re.findall(r"(?<![\w$\\])(?:[xyzw](?:172|217)|ps-t\d+)\b", rhs)
        if any(tok not in NUMBERS for tok in tokens):
            return None, set()
        if tokens:
            value = re.sub(r"(?<![\w$\\])[xyzw](?:172|217)\b",
                           lambda m: "material.active." + NUMBERS[m[0].lower()], value, flags=re.I)
            e["reads_active"] = NUMBERS[tokens[0]]
        e["writes_active"] = NUMBERS[lhs]
        if re.fullmatch(r"\$\w+", rhs):
            e["active_source"] = symbol(rhs, ns)
        return f"material.active.{NUMBERS[lhs]} = {value}", caps
    if tr and tr[0] == "save":
        field = (MAPS | NUMBERS)[tr[1]]
        ref = "ref " if tr[1] in MAPS else ""
        e["reads_active"] = field
        e["active_temp"] = symbol(key, ns)
        if field == "discard":
            caps.add("discard")
        return f"{key} = {ref}material.active.{field}", caps
    return None, set()


def plan_active(mod, requires):
    allowed = evidence(mod)
    edits = {}
    covered = set()
    for block, rows in mod.blocks.items():
        for e in rows:
            why = allowed.get(e["id"])
            if not why:
                continue
            replacement, needed = active_command(mod, e, why)
            if not replacement:
                continue
            missing = needed - mod.capabilities
            if missing:
                for cap in sorted(missing):
                    mod.issue(e, "missing-" + cap, f"已确认活动材质用途，但未启用 {cap}。", cap)
                continue
            covered.add(block)
            requires.update(needed)
            e["evidence"] = why
            edits[e["id"]] = replacement
            if "discard" in needed and e.get("writes_active"):
                mod.issue(e, "discard-validation", "只确认部分 FaceShadow 采样，需实测遮罩与阴影。", "discard", "verify")
            if "rain" in needed:
                mod.issue(e, "rain-validation", "仅部分采样可确认，需在雨天核对实际通道和画面。", "rain", "verify")
    return edits, covered
