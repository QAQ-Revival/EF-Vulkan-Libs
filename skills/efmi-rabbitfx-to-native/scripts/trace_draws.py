"""Symbolic legacy material flow. Values point to events, never sampled pixels."""

from collections import defaultdict

TEXTURES = {"diffuse", "lightmap", "normal", "rain", "discard"}
EFFECTS = {"glow", "cutout", "hue", "saturation", "value", "mix", "intensity"}
BRANCHES = {"if", "elif", "else", "endif"}
DEFAULT = frozenset({"default"})
ENABLES = {"textures_enabled", "effects_enabled"}
APPLIED = {"hue_turns": "hue", "saturation_offset": "saturation", "value_offset": "value"}
ACTIVE = TEXTURES | EFFECTS | ENABLES | {"textures", "effects"}
FULL = ACTIVE | {"pending." + name for name in TEXTURES | EFFECTS}


def scope_event(event, state):
    # A proven pair never re-enters its own storage. Use its source ID as the
    # frame key, keeping nested scopes distinct across symbolic branch joins.
    action = event["scope_op"]
    if action == "covered":
        return
    if action == "clear":
        for key in FULL:
            state.pop(key, None)
        return
    for name in ACTIVE if action.endswith("-active") else FULL:
        saved = "#" + event["scope"] + "#" + name
        if action.startswith("save"):
            if name in state:
                state[saved] = state[name]
        elif saved in state:
            state[name] = state.pop(saved)
        else:
            state.pop(name, None)


def join(paths):
    # Keep alternatives per field. A missing assignment on one arm is important.
    if len(paths) == 1:
        return paths[0]
    keys = set().union(*(p.keys() for p in paths))
    return {k: frozenset().union(*(p.get(k, DEFAULT) for p in paths)) for k in keys}


def snapshot(state, fields, prefix=""):
    return {key: sorted(state[prefix + key]) for key in sorted(fields) if prefix + key in state}


def call_graph(blocks):
    """Possible local calls, including assigned command list aliases."""
    aliases = defaultdict(set)
    for events in blocks.values():
        for e in events:
            if e["op"] == "alias" and e["name"].startswith("commandlist"):
                aliases[e["name"]].add(e["target"])
    calls = defaultdict(set)
    for block, events in blocks.items():
        for e in events:
            if e["op"] != "call":
                continue
            target = e["target"]
            if target in aliases:
                e["possible_targets"] = sorted(aliases[target])
            for child in (target, *aliases.get(target, ())):
                if child in blocks:
                    calls[block].add(child)
    return calls


def trace_draws(blocks, calls, issue):
    """Follow local calls from overrides. Trace unvisited callbacks separately.

    Branches share the input state and join at endif. Never execute conditions,
    shaders or an external Core. Each call site has its own incoming material.
    """
    draws = []
    visited = set()
    reported = set()
    maps = TEXTURES | {"glow", "cutout"}
    non_null = {e["id"] for events in blocks.values() for e in events
                if e["op"] == "stage" and e["field"] in maps and e["value"].lower() != "null"}
    direct = [e for events in blocks.values() for e in events if e.get("writes_active") and "preview" in e]
    non_null.update(e["id"] for e in direct if e["writes_active"] in maps and not e["preview"].lower().endswith(" null"))

    def warn(event, reason, detail):
        if (event["id"], reason) not in reported:
            reported.add((event["id"], reason))
            issue(event, reason, detail, "call-graph")

    def call(event, state, stack, via):
        name = event["target"]
        targets = state.get("@" + name, DEFAULT)
        result = []
        for choice in sorted(targets):
            target = name if choice == "default" else choice
            if target not in blocks:
                if "possible_targets" not in event:
                    event["external"] = True
                result.append(state)
            elif target in stack or len(stack) >= 48:
                warn(event, "recursive-call", "调用成环或层级过深，未继续展开。")
                result.append(state)
            else:
                result.append(run(target, state.copy(), stack, via + [event["id"]]))
        return join(result)

    def run(block, state, stack, via):
        visited.add(block)
        stack = stack + [block]
        events = blocks[block]

        def record(event, kind):
            draws.append({
                **{k: event[k] for k in ("file", "line", "section", "phase", "code")},
                "kind": kind, "conditions": event.get("conditions", []), "via": via, "root": stack[0],
                "active": snapshot(state, TEXTURES | EFFECTS | ENABLES),
                "pending": snapshot(state, TEXTURES | EFFECTS, "pending."),
                "last": snapshot(state, ("textures", "effects")),
            })

        phases = ["pre"]
        if not block.startswith("commandlist") and any(e["phase"] == "post" for e in events):
            phases.append("post")
        for phase in phases:
            branches = []
            for event in events:
                op = event["op"]
                if event["phase"] != phase and op not in BRANCHES:
                    continue
                if "scope_op" in event:
                    scope_event(event, state)
                    continue
                for field in event.get("reads_pending", ()):
                    sources = event.setdefault("pending_sources", {})
                    sources[field] = sorted(state.get("pending." + field, DEFAULT).union(sources.get(field, ())))
                    if "pending_temp" in event:
                        state["~" + event["pending_temp"]] = state.get("pending." + field, DEFAULT)
                if event.get("reads_active") and "preview" in event:
                    field = event["reads_active"]
                    origin = state.get(APPLIED.get(field, field), DEFAULT)
                    event["active_sources"] = sorted(origin.union(event.get("active_sources", ())))
                    if "active_temp" in event:
                        state["~" + event["active_temp"]] = origin
                if event.get("writes_active") and "preview" in event:
                    field = event["writes_active"]
                    state[APPLIED.get(field, field)] = state.get(
                        "~" + event.get("active_source", ""), frozenset({event["id"]}))
                    continue
                if op == "if":
                    branches.append((state.copy(), [], False))
                elif op in ("elif", "else") and branches:
                    before, arms, _ = branches.pop()
                    arms.append(state)
                    state = before.copy()
                    branches.append((before, arms, op == "else"))
                elif op == "endif" and branches:
                    before, arms, has_else = branches.pop()
                    arms.append(state)
                    if not has_else:
                        arms.append(before)
                    state = join(arms)
                elif op == "alias" and event["name"].startswith("commandlist"):
                    name, target = event["name"], event["target"]
                    current = state.get("@" + target, DEFAULT)
                    state["@" + name] = frozenset(target if t == "default" else t for t in current)
                elif op == "call":
                    state = call(event, state, stack, via)
                elif op == "stage":
                    state["pending." + event["field"]] = state.get(
                        "~" + event.get("pending_source", ""), frozenset({event["id"]}))
                elif op in ("textures", "effects", "clear-textures", "clear-effects"):
                    group = op.removeprefix("clear-")
                    state[group] = frozenset({event["id"]})
                    if direct:
                        state[group + "_enabled"] = state[group]
                    for field in TEXTURES if group == "textures" else EFFECTS:
                        state.pop(field, None)
                        if op == group and "pending." + field in state:
                            state[field] = state.pop("pending." + field)
                elif op in ("skip", "draw"):
                    state["no-caller"] = frozenset({event["id"]})
                    if op == "draw":
                        record(event, "explicit")
            # A binding-only override can change the original indexed draw.
            # The runtime captures it after pre, before applying post restores.
            if (phase == "pre" and events[0]["op"] == "override"
                    and "default" in state.get("no-caller", DEFAULT)
                    and any(non_null.intersection(state.get(key, ())) for key in maps)):
                record(events[0], "caller-candidate")
        return state

    # A callback passed to the external Core may have no local caller. Start
    # at its outermost visible wrapper, not at the leaf that issues the draw.
    callers = defaultdict(set)
    for block, children in calls.items():
        for child in children:
            callers[child].add(block)
    sites = [b for b, events in blocks.items() if any(e["op"] == "draw" for e in events)]
    reachable = set(sites)
    queue = sites.copy()
    for child in queue:
        for parent in callers.get(child, ()):
            if parent not in reachable:
                reachable.add(parent)
                queue.append(parent)
    for block, events in blocks.items():
        if events and events[0]["section"].lower().startswith("textureoverride"):
            run(block, {}, [], [])
    for block in blocks:
        if block in reachable and block not in callers and block.startswith(("commandlist", "customshader")):
            run(block, {}, [], [])
    for block in sites:
        if block not in visited:
            run(block, {}, [], [])
    return draws
