"""Prove a helper pair across local wrappers without assuming branch outcomes."""

from collections import defaultdict
import re

from legacy import LegacyMod, disabled, symbol

OPEN, CLOSE = 1, 2
VAR = re.compile(r"\$[\w\\]+")


class ScopeError(Exception):
    def __init__(self, row, detail):
        self.row = row
        self.detail = detail


def variable(mod, event, token):
    return symbol(token, mod.sources[event["file"].lower()]["namespace"])


def wrapper_roots(mod, calls, fragments, save):
    """Propagate one-sided effects up to the first matching pair of call sites."""
    parents = defaultdict(set)
    for parent, children in calls.items():
        for child in children:
            parents[child].add(parent)
    queue = list(fragments)
    reaches = set(queue)
    for child in queue:
        for parent in parents[child]:
            if parent not in reaches:
                reaches.add(parent)
                queue.append(parent)

    signed = {k: OPEN if v == save else CLOSE for k, v in fragments.items()}
    roots = {}
    visiting = set()

    def classify(block):
        if block in signed or block in roots:
            return
        if block in visiting:
            raise ScopeError(mod.rows[block][0], "快照包装调用成环。")
        visiting.add(block)
        for target in sorted(calls.get(block, ())):
            if target in reaches:
                classify(target)
        visiting.remove(block)
        links = [e for e in mod.blocks[block] if e["op"] == "call" and e["target"] in signed]
        if not links:
            return
        first, last = links[0], links[-1]
        if (len(links) == 2 and signed[first["target"]] & OPEN and signed[last["target"]] == CLOSE
                and first.get("conditions") == last.get("conditions") and first["file"] == last["file"]):
            roots[block] = first, last
        else:
            signed[block] = 0
            for e in links:
                signed[block] |= signed[e["target"]]

    # Stop at closed callbacks: their own external entry mechanism is irrelevant.
    queue = list(signed)
    for child in queue:
        for parent in sorted(parents[child]):
            classify(parent)
            if parent in signed and parent not in queue:
                queue.append(parent)
    for block in signed:
        if not block.startswith("commandlist") or not parents[block]:
            raise ScopeError(mod.rows[block][0], "单侧快照包装没有可验证的成对调用方。")
    if not roots:
        raise ScopeError(mod.rows[queue[0]][0], "无法证明包装调用回到空栈。")
    return signed, roots


def private_flags(mod, signed, actions, uses_of):
    """Only infer zero-initialised flags assigned literal bits inside wrappers."""
    names = set()
    for block in signed:
        rows = mod.blocks[block]
        guards = {n for e in rows if e.get("target") in actions for n in e.get("conditions", ())}
        for e in rows:
            match = re.fullmatch(r"if +!?(\$\w+)", e["code"], re.I)
            if match and e["line"] in guards:
                names.add(variable(mod, e, match[1]))
    flags = set()
    for name, uses in uses_of(mod, names).items():
        initial = 0
        for block, row in uses:
            code = row.code.lower()
            if row.section.lower() == "constants" and re.fullmatch(r"global +\$\w+\s*=\s*0", code):
                initial += 1
            elif block in signed and re.fullmatch(r"\$\w+\s*=\s*[01]", code):
                continue
            elif not code.startswith(("if ", "elif ", "else if ")):
                break
        else:
            if initial == 1:
                flags.add(name)
    return flags


def scalar_core(mod, event):
    """An external leaf is known only if its loaded body proves it is scalar-only."""
    target = event["target"]
    if not target.startswith("commandlist\\efmiv1\\"):
        return False
    mods = next((p for p in mod.root.parents if p.name.lower() == "mods"), None)
    if not mods:
        return False
    path = mods.parent / "Core" / "EFMI"
    if not path.is_dir() or disabled(path) or disabled(path.parent):
        return False
    if not mod.core:
        mod.core = LegacyMod(path)
        for file in sorted(mod.core.discover(path)):
            mod.core.read(file)
    rows = mod.core.rows.get(target, ())
    if (len(rows) < 2 or sum(r.code.startswith("[") for r in rows) != 1
            or any(i["file"] == rows[0].file for i in mod.core.issues)
            or any(e.get("name") == target for events in mod.core.blocks.values() for e in events)):
        return False
    for row in rows[1:]:
        if not re.fullmatch(r"(?:else|endif|(?:if +|elif +|\$\w+\s*=\s*)[\w$ +*/.()!<>=-]+)", row.code, re.I):
            return False
    mod.core_proofs[target] = {**rows[0].where(), "sha256": mod.core.sources[rows[0].file.lower()]["sha256"]}
    return True


def split(mod, event, states, flags):
    match = re.fullmatch(r"(?:if|elif|else if) +(!?)(\$\w+)", event["code"], re.I)
    if not match:
        return states, states
    name = variable(mod, event, match[2])
    if name not in flags:
        return states, states
    taken = {s for s in states if (name in s[1]) != bool(match[1])}
    return taken, states - taken


def prove_wrappers(mod, calls, pair, fragments, reachable, uses_of):
    save, restore = (s.block for s in pair)
    signed, roots = wrapper_roots(mod, calls, fragments, save)
    actions = set(signed) | {save, restore}
    flags = private_flags(mod, signed, actions, uses_of)
    aliases = {e["name"] for rows in mod.blocks.values() for e in rows
               if e["op"] == "alias" and e["name"].startswith("commandlist")}
    for block in signed.keys() | roots.keys():
        if sum(row.code.startswith("[") for row in mod.rows[block]) != 1:
            raise ScopeError(mod.rows[block][0], "包装命令有多处定义，无法确认配对边界。")
    for target, uses in uses_of(mod, signed).items():
        for caller, row in uses:
            if row.code.startswith("["):
                continue
            if (caller not in signed and caller not in roots or caller in mod.non_draw
                    or not re.fullmatch(r"(?:post +|pre +)?run\s*=\s*commandlist[\w\\]+", row.code, re.I)):
                raise ScopeError(row, "包装命令存在别名、间接引用或非绘制调用。")
    uncertain = {i["file"] for i in mod.issues if i["reason"] in ("preprocessor", "condition")}
    checked = set()
    visiting = set()
    writes = set()

    def check_call(e):
        target = e["target"]
        if target in aliases or e.get("possible_targets"):
            raise ScopeError(e, "快照区间内存在动态命令别名。")
        if target in actions:
            return
        if target in reachable:
            raise ScopeError(e, "调用可能在恢复前复用同一快照。")
        if target not in mod.rows:
            if scalar_core(mod, e):
                writes.update(x["name"] for x in mod.core.blocks[target] if x["op"] == "assign")
                return
            raise ScopeError(e, "无法核实快照区间内调用的实际命令。")
        if target in visiting:
            raise ScopeError(e, "快照区间内存在循环调用。")
        if target not in checked:
            visiting.add(target)
            check_body(target, mod.blocks.get(target, ()))
            visiting.remove(target)
            checked.add(target)

    def check_body(block, events):
        if mod.rows[block][0].file in uncertain:
            raise ScopeError(mod.rows[block][0], "包装段内的分支或预处理指令不完整。")
        for e in events:
            if e["op"] == "call":
                check_call(e)
            elif e["op"] == "assign":
                writes.add(e["name"])
            elif e["op"] in ("unresolved", "directive") or re.match(
                    r"(?:pre +|post +)?checktextureoverride", e["code"], re.I):
                raise ScopeError(e, "包装段内包含不能静态核实的回调。")
        for row in mod.rows[block]:
            if match := re.match(r"(?:post +|pre +)?store\s*=\s*(\$[\w\\]+)", row.code, re.I):
                writes.add(symbol(match[1], mod.sources[row.file.lower()]["namespace"]))

    for block in signed:
        rows = mod.blocks[block]
        if any(e["phase"] != "pre" for e in rows):
            raise ScopeError(rows[0], "普通包装命令不能跨绘制前后阶段。")
        check_body(block, rows)

    # Preserve the correlation between the open frame and each private flag.
    # Unknown predicates explore both arms. Neither branch can borrow a save
    # from another branch. No flag may leak into the next invocation.
    pending = set()
    observed = set()

    def execute(block, states):
        if block in pending:
            raise ScopeError(mod.rows[block][0], "包装调用成环。")
        pending.add(block)
        branches = []
        for e in mod.blocks[block]:
            op = e["op"]
            if op == "if":
                states, other = split(mod, e, states, flags)
                branches.append((other, set()))
            elif op in ("else", "elif"):
                other, done = branches.pop()
                done |= states
                states, other = (other, set()) if op == "else" else split(mod, e, other, flags)
                branches.append((other, done))
            elif op == "endif":
                other, done = branches.pop()
                states = states | other | done
            elif op == "assign" and e["name"] in flags:
                bit = {e["name"]}
                value = e["code"].strip().endswith("1")
                states = {(opened, active | bit if value else active - bit) for opened, active in states}
            elif op == "call" and states:
                target = e["target"]
                if target in (save, restore):
                    opening = target == save
                    if any(opened == opening for opened, _ in states):
                        raise ScopeError(e, "存在重复保存或无保存就恢复的路径。")
                    observed.add(block)
                    states = {(opening, active) for _, active in states}
                elif target in signed:
                    states = execute(target, states)
        pending.remove(block)
        return states

    proof = []
    initial = {(False, frozenset())}
    for block, (start, end) in roots.items():
        rows = mod.blocks[block]
        left, right = rows.index(start), rows.index(end)
        if (block in mod.non_draw or start["phase"] != "pre" or start["file"] in uncertain
                or not start["section"].lower().startswith(("textureoverride", "commandlist", "customshader"))):
            raise ScopeError(start, "包装配对不在可验证的绘制回调内。")
        middle = rows[left + 1:right]
        if any(e.get("target") in actions for e in middle):
            raise ScopeError(start, "包装配对之间还有其他快照操作。")
        check_body(block, middle)
        if end["phase"] == "post":
            check_post(mod, block, start, end, writes)
        states = execute(start["target"], initial)
        states = execute(end["target"], states)
        if states != initial:
            raise ScopeError(end, "调用结束后仍有未恢复的快照或未复位的标志。")
        proof.append({"begin": start["id"], "end": end["id"], "post": end["phase"] == "post"})
    if set(fragments) != observed:
        raise ScopeError(mod.rows[save][0], "存在没有验证到的单侧包装调用。")
    return sorted(proof, key=lambda p: p["begin"])


def check_post(mod, block, start, end, writes):
    """Require identical guards over unchanged scalar inputs across pre/post."""
    if not start["section"].lower().startswith("textureoverride"):
        raise ScopeError(end, "只有绘制入口可跨 pre/post 配对。")
    # An earlier post in another arm of the same if/elif chain cannot
    # execute on the arm being proved. Unrelated conditions do not qualify.
    stack, chain = [], {}
    for e in mod.blocks[block]:
        if e["op"] == "if":
            stack.append(e["line"])
        elif e["op"] == "endif":
            stack.pop()
        if e["op"] in ("if", "elif", "else"):
            chain[e["line"]] = stack[-1]
    for e in mod.blocks[block]:
        if e["phase"] == "post" and e is not end:
            if not any(a != b and chain.get(a) == chain.get(b)
                       for a, b in zip(start.get("conditions", []), e.get("conditions", []))):
                raise ScopeError(e, "同一分支可能还有其他绘制后操作。")
    for row in mod.rows[block]:
        if row.line == end["line"]:
            continue
        if row.line > start["line"] and row.code.lower() != "endif":
            raise ScopeError(row, "跨阶段配对之间还有其他命令。")
        if not row.code.lower().startswith(("if ", "elif ", "else if ")):
            continue
        expr = re.sub(r"^(?:if|elif|else if) +", "", row.code.lower())
        if re.search(r"[^0-9. !<>=&|()]", VAR.sub("", expr)):
            raise ScopeError(row, "绘制前后的条件含动态输入。")
        if "\\" in expr:
            raise ScopeError(row, "跨命名空间的条件变量无法证明在两阶段之间保持不变。")
        if any(variable(mod, start, token) in writes for token in VAR.findall(expr)):
            raise ScopeError(row, "绘制前后的条件变量在区间内可能改变。")
