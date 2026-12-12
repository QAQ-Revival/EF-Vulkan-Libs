"""Conservative opt-in fusion of full-position weighted deltas, at preview time."""

from collections import defaultdict
from dataclasses import dataclass
from hashlib import file_digest, sha256
from pathlib import Path
import math
import re

from legacy import disabled, symbol

# Reviewed PositionDelta program. Ignore exactly the whitespace and // comments
# ignored by the existing small-kernel recogniser. A filename is never proof.
POSITION_SHA = "455e4d36de3728ee84b4d715ee2d9c2b8909127a05a74b60e5645d2d0ac424b7"
TOKEN = re.compile(r"(?<![\w\\$])(?:customshader|commandlist|resource)[\w\\]+", re.I)
COPY = re.compile(r"cs-u5\s*=\s*copy +(resource\w+)", re.I)
CALL = re.compile(r"run\s*=\s*(customshader\w+)", re.I)
BUFFER = re.compile(r"copy +(resource\w+)", re.I)


class Reject(Exception):
    def __init__(self, row, reason):
        self.row, self.reason = row, reason


def ensure(ok, row, reason):
    if not ok:
        raise Reject(row, reason)


def parse(row):
    left, _, right = row.code.partition("=")
    return left.strip().lower(), right.strip()


def fingerprint(source):
    body = b"".join(line.partition(b"//")[0].translate(None, b" \t\r\n") for line in source.split(b"\n"))
    return sha256(body).hexdigest()


def buffer_identity(path):
    with path.open("rb") as stream:
        return {"size": path.stat().st_size, "sha256": file_digest(stream, "sha256").hexdigest()}


def asset(mod, row, name):
    path = Path(name.replace("\\", "/"))
    ensure(path.parts and not path.anchor and ":" not in name and ".." not in path.parts,
           row, "资源路径越界或无法核对")
    source = mod.root / Path(row.file).parent
    for part in path.parts:
        source /= part
        ensure(not disabled(source), row, "资源经过禁用位置或链接")
    ensure(source.is_file(), row, "缺少所需的着色器或位置缓冲区")
    return source


@dataclass
class Term:
    block: str
    target: str
    weight: str
    output: str
    shader: str


def inspect_term(mod, block, call, first, base, uses, declarations):
    rows = mod.rows[block]
    header = rows[0]
    ns = mod.sources[first.file.lower()]["namespace"]
    ensure(header.file == first.file and len(rows) == 10, header, "着色器不在同一入口或附带额外命令")
    ensure(uses[block] == [call], call, "着色器被多处引用，存在别名或其他调用")
    keys, values = zip(*(parse(r) for r in rows[1:]))
    ensure(keys[:5] == ("cs", "cs-t50", "cs-t51", "x88", "dispatch")
           and keys[6:] == ("x88", "cs-t50", "cs-t51")
           and tuple(v.lower() for v in values[6:]) == ("0", "null", "null"),
           header, "输入槽、顺序、重置或释放操作不符合已核实的加权着色器")
    shader = asset(mod, rows[1], values[0])
    path = shader.relative_to(mod.root).as_posix()
    signature = fingerprint(shader.read_bytes())
    ensure(signature == POSITION_SHA, rows[1], "HLSL 内容与已确认的 PositionDelta 算法不同")
    mod.shape_files[path] = {"digest": signature}
    source, target = BUFFER.fullmatch(values[1]), BUFFER.fullmatch(values[2])
    ensure(source and target and source[1].lower() == base.lower(), rows[2], "来源必须为同一基准和独立完整目标的 copy")
    output = rows[6].code.partition("=")[0].strip()
    ensure(re.fullmatch(r"resource\w+", output, re.I) and re.fullmatch(r"copy +cs-u5", values[5], re.I),
           rows[6], "输出必须直接从 cs-u5 复制到命名资源")
    ensure(output.lower() not in (base.lower(), target[1].lower()), rows[6], "输出与基准或目标重名")
    weight = values[3]
    scalar = re.fullmatch(r"[-+]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][-+]?\d+)?", weight)
    ensure(re.fullmatch(r"\$(?:\\\w+)+\\\w+", weight)
           or (scalar and math.isfinite(float(weight)) and abs(float(weight)) <= 3.4028234e38),
           rows[4], "权重不是独立的完整命名空间变量或有限常量")
    dispatch = re.fullmatch(r"([0-9]+)\s*,\s*1\s*,\s*1", values[4])
    ensure(dispatch, rows[5], "动态或多维 Dispatch 未验证")
    sizes = []
    for resource in (base, target[1], output):
        key = symbol(resource, ns)
        definitions = declarations.get(key, ())
        ensure(len(definitions) == 1 and definitions[0][0].file == first.file,
               header, f"{resource} 缺少唯一的本地资源声明")
        decl = definitions[0]
        properties = dict(map(parse, decl[1:]))
        if resource == output:
            for use in uses[key]:
                ensure(re.fullmatch(r"(?:resource\w+\s*=\s*copy +cs-u5|"
                                    r"cs-u5\s*=\s*copy +resource\w+|"
                                    r"vb\d+\s*=\s*(?:ref +)?resource\w+)", use.code, re.I),
                       use, "输出外泄、另有写入或观察资源身份，无法证明缓存等价")
            if not properties:
                continue
        else:
            for use in uses[key]:
                ensure(re.fullmatch(r"(?:cs-t\d+|cs-u5)\s*=\s*copy +resource\w+", use.code, re.I),
                       use, f"{resource} 另有引用或写入，无法确认输入不可变")
        ensure(len(decl) - 1 == len(properties) and set(properties) <= {"type", "stride", "filename"}
               and properties.get("type", "buffer").lower() in ("buffer", "structuredbuffer")
               and properties.get("stride") == "16", decl[0], "要求步长 16 的完整位置缓冲区")
        if resource == output:
            continue
        filename = properties.get("filename", "")
        ensure(filename.lower().endswith((".buf", ".vb")), decl[0], "基准或目标没有可验证的本地位置文件")
        buf = asset(mod, decl[0], filename)
        relative = buf.relative_to(mod.root).as_posix()
        if relative not in mod.shape_files:
            mod.shape_files[relative] = buffer_identity(buf)
        sizes.append(mod.shape_files[relative]["size"])
    ensure(sizes[0] and sizes[0] == sizes[1] and not sizes[0] % 16,
           rows[3], "基准和目标字节数不相等、为空或顶点不完整")
    ensure(int(dispatch[1]) == (sizes[0] // 16 + 63) // 64,
           rows[5], "Dispatch 不能确认覆盖且仅覆盖整个位置流")
    return Term(block, target[1], weight, output, path)


def plan_group(mod, start, calls, following, terms, reserved):
    """Retain the first helper's physical lines as an ordinary command list.
    No insertion shifts any diagnostic location. All writes outside the pure
    runs remain byte-identical, including any later snapshots and final copy.
    """
    base = COPY.fullmatch(start.code)[1]
    out = terms[0].output
    ensure(all(t.output.lower() == out.lower() for t in terms), start, "同组中间结果输出到不同资源")
    # A later shader may edit the UAV. Never alias that writable binding to the
    # cached result. A proven unconditional overwrite needs no hand-off at all.
    overwrite = following and re.fullmatch(r"cs-u5\s*=\s*(?:copy +resource\w+|null)", following.code, re.I)
    writable = not overwrite
    name = f"CommandListNativeShape_{out}_{start.line}"
    ns = mod.sources[start.file.lower()]["namespace"]
    ensure(symbol(name, ns) not in reserved, start, "生成的命令名已被占用")
    reserved.add(symbol(name, ns))
    fields = [out, base]
    for term in terms:
        fields.extend((term.target, term.weight))
    action = "shape = " + ", ".join(fields)
    changes = [(start, "run = " + name)] + [(r, "") for r in calls]
    for i, term in enumerate(terms):
        body = mod.rows[term.block]
        if i:
            changes.extend((r, "") for r in body)
        else:
            changes.extend(zip(body[:7], ("[" + name + "]", action, "", "", "", "",
                                           "cs-u5 = copy " + out if writable else "")))
            # Preserve x88 = 0, cs-t50 = null, cs-t51 = null exactly once.
    lines, _, _ = mod.scripts[start.file]
    for row, _ in changes:
        ensure(row.code in lines[row.line - 1], row, "该行已被另一处预览改写")
    return changes, {**start.where(), "end": calls[-1].line, "command": name, "base": base, "output": out,
            "writable_copy": writable, "shape": action, "shape_line": mod.rows[terms[0].block][1].line,
            "replaced": [r.id for r in calls], "shader": terms[0].shader,
            "removed_copybacks": [mod.rows[t.block][6].id for t in terms],
            "edits": [{"id": r.id, "preview": new} for r, new in changes]}

def review_shapes(mod, migration):
    if "shape-keys" not in mod.capabilities:
        return {"enabled": False}
    shaders = {}
    declarations = defaultdict(list)
    uses = defaultdict(list)
    for block, rows in mod.rows.items():
        first = rows[0]
        ns = mod.sources[first.file.lower()]["namespace"]
        if first.section.lower().startswith("resource"):
            declarations[symbol(first.section, ns)].append(rows)
        for row in rows:
            if row.code.startswith("["):
                continue
            key, value = parse(row)
            if block.startswith("customshader") and key == "cs" and value.lower().replace("\\", "/").split("/")[-1] == "bodyadjustshapekey.hlsl":
                shaders[block] = row
            for token in TOKEN.findall(row.code):
                uses[symbol(token, ns)].append(row)
    planned = defaultdict(list)
    native = {name.lower(): h for name, h in mod.native.items()}
    unsafe = {i["file"] for i in mod.issues if i["reason"] in ("condition", "preprocessor")}
    incomplete = any(i["reason"].startswith("include-") or i["reason"] == "encoding" for i in mod.issues)
    reserved = set(mod.rows) | set(mod.bindings) | set(uses)
    converted = []
    attempted = set()
    consumed = set()
    paths = {}

    for block, rows in mod.rows.items():
        first = rows[0]
        if not first.section.lower().startswith(("present", "commandlist", "textureoverride")):
            continue
        ns = mod.sources[first.file.lower()]["namespace"]

        def lookup(row):
            match = CALL.fullmatch(row.code)
            key = symbol(match[1], ns) if match else ""
            return key if key in shaders else None

        for i, start in enumerate(rows[:-1]):
            seed = COPY.fullmatch(start.code)
            if not seed or not lookup(rows[i + 1]):
                continue
            stop = i + 1
            while stop < len(rows) and lookup(rows[stop]):
                stop += 1
            calls = rows[i + 1:stop]
            attempted.update(r.id for r in calls)
            try:
                script = Path(start.file)
                ensure(sum(r.code.startswith("[") for r in rows) == 1 and all(r.file == start.file for r in rows),
                       start, "同名段重复定义，无法确认完整调用范围")
                ensure(not incomplete and start.file not in unsafe and ";" not in start.file and script.suffix.lower() in (".ini", ".vkini"),
                       start, "入口、条件或预处理语义未验证")
                ensure(script.suffix.lower() != ".vkini" or mod.scripts[start.file][2], start, "隐式命名空间会改变")
                for later in rows[stop:]:
                    if parse(later)[0] == "cs-u5":
                        break
                    ensure(not lookup(later), later, "形变调用被条件或其他命令隔开，不折叠该组")
                terms = [inspect_term(mod, lookup(c), c, start, seed[1], uses, declarations) for c in calls]
                following = rows[stop] if stop < len(rows) else None
                changes, result = plan_group(mod, start, calls, following, terms, reserved)
                planned[start.file].append((start, terms, changes, result))
            except Reject as error:
                mod.issue(error.row, "shape-preserved", error.reason, "shape-keys")

    # Compare the whole file. A previously generated entry can contain
    # several groups and never matches a partly converted intermediate.
    for file, groups in planned.items():
        path = Path(file)
        name = path.with_suffix(".efvk").as_posix()
        lines, codec, _ = mod.scripts[file]
        updated = lines.copy()
        for _, _, changes, _ in groups:
            for row, new in changes:
                updated[row.line - 1] = updated[row.line - 1].replace(row.code, new, 1)
        generated = "".join(updated).encode(codec)
        meta = mod.sources[file.lower()]
        baseline = sha256(migration.files[name]).hexdigest() if name in migration.files else meta["sha256"]
        existing = native.get(name.lower())
        if existing is not None and existing not in (baseline, sha256(generated).hexdigest()):
            for start, *_ in groups:
                mod.issue(start, "shape-preserved", "原生入口与基线和完整预览均不一致，保留手改内容。", "shape-keys")
            continue
        lines[:] = updated
        migration.files[name] = generated
        migration.requires.add("shape-keys")
        meta.update(preview=name, entry=path.with_suffix(".ini").as_posix(),
                    edits=meta.get("edits", 0) + sum(len(g[2]) for g in groups))
        for _, terms, _, result in groups:
            converted.append(result)
            consumed.update(t.block for t in terms)
            paths.update({edit["id"]: edit["preview"] for edit in result["edits"]})

    for key, shader in shaders.items():
        if key in consumed:
            continue
        for row in uses[key] or [shader]:
            if row.id not in attempted:
                mod.issue(row, "shape-unresolved", "无法证明完整的本地连续加权序列，保留旧着色器。", "shape-keys")
    for events in mod.blocks.values():
        for e in events:
            if e["id"] in paths:
                e["preview"] = paths[e["id"]]
    return {"enabled": True, "helpers": len(shaders), "removed": len(consumed),
            "retained": len(shaders) - len(consumed), "groups": converted,
            "inputs": mod.shape_files}


def verify_shapes(mod):
    for name, identity in mod.shape_files.items():
        path = mod.root
        for part in Path(name).parts:
            path /= part
            if disabled(path):
                raise ValueError(f"形变输入位置已变化。文件 {name}")
        if not path.is_file():
            raise ValueError(f"形变输入不可用。文件 {name}")
        current = {"digest": fingerprint(path.read_bytes())} if "digest" in identity else buffer_identity(path)
        if current != identity:
            raise ValueError(f"扫描后形变输入已变化。文件 {name}")
