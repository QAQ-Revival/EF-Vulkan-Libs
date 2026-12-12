"""Recognise private, balanced RabbitFX snapshots. Never infer roles from names."""

from collections import defaultdict
from dataclasses import dataclass
from pathlib import Path
import re

from legacy import EXTERNAL, FIXED, PARAMS, REFERENCE, TEXTURES, symbol
from scope_flow import ScopeError, prove_wrappers

SLOTS = {f"ps-t{i}" for i in (60, 61, 70, 71, 72, 73, 74)}
ACTIVE = SLOTS | {"x172", "y172", "x217", "y217", "z217", "w217"}
FULL = ACTIVE | {"resource" + EXTERNAL + k for k in TEXTURES} | {"$" + EXTERNAL + k for k in PARAMS}
TOKEN = re.compile(r"(?<![\w$\\])(?:commandlist|resource|\$)[\w\\]+", re.I)
RESET = {"resource" + EXTERNAL + name: "null" for name in TEXTURES}
RESET.update({"$" + EXTERNAL + name: "1" if name in ("brightness", "interpolate") else "0" for name in PARAMS})


@dataclass
class Snapshot:
    block: str
    action: str
    fields: dict
    rows: list
    reset: list


def split_reset(rows, matched):
    """Only a complete reset after a snapshot may discard pending state."""
    for index, row in enumerate(matched):
        if not re.fullmatch(r"run\s*=\s*commandlist\\rabbitfx\\clean(?:textures)?", row.code, re.I):
            continue
        tail = matched[index:]
        if not index or rows[rows.index(matched[index - 1]) + 1:][:len(tail)] != tail:
            break
        if not all((part := transfer(r.code)) and part[0] == "save" for r in matched[:index]):
            break
        commands = [re.sub(r"\s*=\s*", "=", r.code.lower()) for r in tail]
        clean = {"run=commandlist" + EXTERNAL + k for k in ("clean", "cleantextures")}
        if len(commands) <= 2 and set(commands) <= clean:
            return matched[:index], []  # Translate these independent clears normally.
        expected = clean | {k + "=" + v for k, v in RESET.items()}
        if len(commands) == len(expected) and set(commands) == expected:
            return matched[:index], tail
        break
    return matched, []


def transfer(code):
    """Read an exact save or restore, never a copy, slot expression or alias."""
    lhs, _, rhs = code.lower().partition("=")
    left, right = lhs.strip(), rhs.strip()
    ref = re.fullmatch(r"(?:ref|reference) +(\S+)", right)
    if ref:
        right = ref[1]
    if right in FULL:
        action, field, temp = "save", right, left
    elif left in FULL:
        action, field, temp = "restore", left, right
    else:
        return
    texture = field in SLOTS or field.startswith("resource")
    if texture != bool(ref) or not re.fullmatch(r"resource\w+" if texture else r"\$\w+", temp):
        return
    return action, field, temp


def identify(mod, block, rows):
    if not block.startswith("commandlist"):
        return
    matched = [row for row in rows if FIXED.search(row.code) or REFERENCE.search(row.code)]
    if not any(FIXED.search(row.code) for row in matched):
        return
    if (block in mod.non_draw or sum(r.code.startswith("[") for r in rows) != 1
            or any(e.get("conditions") or e["phase"] != "pre" for e in mod.blocks[block]
                   if e.get("fixed") or REFERENCE.search(e["code"]))):
        return
    for event in mod.blocks[block]:
        if event["op"] in ("call", "unresolved", "directive"):
            mod.issue(event, "scope-call", "快照辅助段内另有调用或未解析的指令。", "material-state")
            return
    ns = mod.sources[rows[0].file.lower()]["namespace"]
    if "active-material" in mod.capabilities and len(matched) > 2:
        first = rows.index(matched[0])
        if (rows[first:first + 2] == matched[:2]
                and {re.sub(r"\s+", "", r.code.lower()) for r in matched[:2]} ==
                {"run=commandlist" + EXTERNAL + k for k in ("clean", "cleantextures")}
                and (part := transfer(matched[2].code)) and part[0] == "restore"):
            matched = matched[2:]  # Preserve both explicit clears before restoring.
    matched, reset = split_reset(rows, matched)
    fields = {}
    edits = []
    action = None
    for row in matched:
        assignment = transfer(row.code)
        if not assignment:
            if fields:
                mod.issue(row, "scope-transfer", "快照包含非直接赋值或非引用传递。", "material-state")
            return
        mode, field, temp = assignment
        if field in fields or mode != (action or mode):
            mod.issue(row, "scope-transfer", "快照重复读写字段或混合保存和恢复。", "material-state")
            return
        action = mode
        fields[field] = symbol(temp, ns)
        edits.append(row)
    if fields.keys() not in (ACTIVE, FULL):
        missing = (ACTIVE if fields.keys() <= ACTIVE else FULL) - fields.keys()
        mod.issue(matched[0], "scope-fields", "快照缺少 " + ", ".join(sorted(missing)), "material-state")
        return
    if len(set(fields.values())) != len(fields):
        mod.issue(matched[0], "scope-storage", "多个字段共用同一个临时值。", "material-state")
        return
    # The snapshot must be contiguous except for immediate releases of restored
    # private resources. Ordinary game bindings before and after remain intact.
    last = None
    for row in rows:
        if row.line < matched[0].line or row.line > matched[-1].line + 1:
            continue
        part = transfer(row.code)
        if part:
            last = part[2] if part[2].startswith("resource") else None
        elif action == "restore" and last and re.fullmatch(re.escape(last) + r"\s*=\s*null", row.code.lower()):
            edits.append(row)
            last = None
        elif row.line <= matched[-1].line:
            mod.issue(row, "scope-interleaved", "快照中间还执行了其他操作。", "material-state")
            return
    if Path(rows[0].file).suffix.lower() not in (".ini", ".vkini") or ";" in rows[0].file:
        return
    return Snapshot(block, action, fields, sorted(edits, key=lambda r: r.line), reset)


def uses_of(mod, names):
    """Include commands outside the trace, including expressions and aliases."""
    uses = defaultdict(list)
    for block, rows in mod.rows.items():
        ns = mod.sources[rows[0].file.lower()]["namespace"]
        for row in rows:
            for token in TOKEN.findall(row.code):
                name = symbol(token, ns)
                if name in names:
                    uses[name].append((block, row))
    return uses


def prove_scopes(mod, calls, fieldwise=()):
    groups = defaultdict(list)
    for block, rows in mod.rows.items():
        if block in fieldwise:
            continue
        item = identify(mod, block, rows)
        if item:
            groups[frozenset(item.fields.items())].append(item)
    pairs = {}
    for group in groups.values():
        if len(group) == 2 and {s.action for s in group} == {"save", "restore"}:
            save, restore = group if group[0].action == "save" else reversed(group)
            pairs[save.block] = (save, restore)
        else:
            for item in group:
                mod.issue(item.rows[0], "scope-pair", "没有唯一、逐字段使用相同临时值的配对命令。", "material-state")
    if not pairs:
        return {}, []
    helpers = {s.block: name for name, pair in pairs.items() for s in pair}
    temps = {temp for save, _ in pairs.values() for temp in save.fields.values()}
    uses = uses_of(mod, helpers.keys() | temps)
    failed = set()
    counts = defaultdict(int)
    events = {e["id"]: e for rows in mod.blocks.values() for e in rows}

    def fail(name, row, message):
        if name not in failed:
            mod.issue(row, "scope-pair", message, "material-state")
        failed.add(name)

    uncertain = {i["file"] for i in mod.issues if i["reason"] in ("preprocessor", "condition")}
    for name, (save, restore) in pairs.items():
        edits = {r.id for item in (save, restore) for r in item.rows}
        for temp in save.fields.values():
            for block, row in uses[temp]:
                if row.id in edits:
                    continue
                if row.section.lower().startswith("resource") and len(mod.rows[block]) == 1:
                    continue
                if row.section.lower() == "constants" and re.fullmatch(
                        r"global +\$\w+\s*=\s*[-+]?\d+(?:\.\d*)?", row.code, re.I):
                    continue
                fail(name, row, "快照临时值还有其他用途，无法用材质栈替换。")
        for item in (save, restore):
            if item.rows[0].file in uncertain:
                fail(name, item.rows[0], "快照所在文件有未展开的预处理指令或不完整分支。")
            for block, row in uses[item.block]:
                if row.code.startswith("["):
                    continue
                e = events.get(row.id, {})
                if (e.get("op") != "call" or e.get("target") != item.block
                        or block in mod.non_draw or e["phase"] != "pre" or row.file in uncertain
                        or not row.section.lower().startswith(("commandlist", "textureoverride", "customshader"))):
                    fail(name, row, "快照命令存在非绘制调用、别名或间接引用。")

    # A helper must close in the same branch of the same caller. Legacy
    # snapshots use single storage cells, so recursively reusing one is unsafe.
    ancestors = defaultdict(set)
    for caller, children in calls.items():
        for child in children:
            ancestors[child].add(caller)
    reachable = {}
    for name, pair in pairs.items():
        queue = [item.block for item in pair]
        seen = set(queue)
        for child in queue:
            for parent in ancestors.get(child, ()):
                if parent not in seen:
                    seen.add(parent)
                    queue.append(parent)
        reachable[name] = seen

    fragments = defaultdict(dict)
    for block, rows in mod.blocks.items():
        links = [e for e in rows if e["op"] == "call" and e["target"] in helpers]
        if len(links) == 1:
            target = links[0]["target"]
            fragments[helpers[target]][block] = target
            continue
        stack = []
        for event in rows:
            if event["op"] != "call":
                continue
            target = event["target"]
            name = helpers.get(target)
            if name and target != name:
                if not stack or stack[-1][0] != name:
                    fail(name, event, "恢复命令没有对应保存，或嵌套次序不匹配。")
                    for active, start in stack:
                        fail(active, start, "保存与其他快照交叉，无法确认恢复次序。")
                    continue
                _, start = stack.pop()
                if (start["file"], start.get("conditions")) != (event["file"], event.get("conditions")):
                    fail(name, event, "保存和恢复分属不同文件或条件分支。")
                counts[name] += 1
                continue
            for active, _ in stack:
                if target in reachable[active] or reachable[active].intersection(event.get("possible_targets", ())):
                    fail(active, event, "当前快照在恢复前可能被重复保存。")
            if name:
                stack.append((name, event))
        for name, event in stack:
            fail(name, event, "同一调用段内找不到对应恢复。")

    replacements = {}
    scopes = []
    for name, pair in pairs.items():
        save, restore = pair
        wrappers = []
        if fragments[name] and name not in failed:
            try:
                wrappers = prove_wrappers(mod, calls, pair, fragments[name], reachable[name], uses_of)
                counts[name] += len(wrappers)
            except ScopeError as error:
                fail(name, error.row, error.detail)
        if not counts[name]:
            fail(name, save.rows[0], "未发现可验证的直接配对调用。")
        if name in failed:
            continue
        active = save.fields.keys() == ACTIVE
        scopes.append({"save": save.rows[0].id, "restore": restore.rows[0].id,
                       "active_only": active, "pairs": counts[name], "fields": len(save.fields)})
        if wrappers:
            scopes[-1]["wrappers"] = wrappers
        if save.reset:
            scopes[-1]["clear"] = save.reset[0].id
            for index, row in enumerate(save.reset):
                replacements[row.id] = "material = clear" if not index else ""
                events[row.id]["scope_op"] = "clear" if not index else "covered"
        for item in pair:
            action = item.action + ("-active" if active else "")
            for index, row in enumerate(item.rows):
                replacements[row.id] = "material = " + action if not index else ""
                e = events[row.id]
                e["scope"] = save.rows[0].id
                e["scope_op"] = action if not index else "covered"
    return replacements, scopes
