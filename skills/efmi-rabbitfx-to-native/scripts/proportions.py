"""Opt-in conversion of verified 16-row height and posed head dispatches."""

from dataclasses import replace
from hashlib import sha256
from pathlib import Path
import math
import re
import struct

from legacy import symbol
from shape_review import Reject, TOKEN, asset, buffer_identity, ensure, fingerprint, parse

# Digests cover complete command lists, including save/restore, slot selection,
# vertex range, frame-dependent arguments and nesting. Ignore comments, case,
# indentation and the local bridge ID. Never select a layout by Mod name.
COMMON = "UpdateParams SaveParams RestoreParams BindConfig CopyNativeHead"
LAYOUTS = {
    "split": ("NativeBegin NativeEnd ScaleConfig NativeHeadPosed",
              "461539fa5c763755a4021e8f2284153608ed8b3186af4dcf7474fa9add1985dc"),
    "inline": ("NativeBegin NativeEnd NativeHeadPosed",
               "d7ce553a8b1a3e86f1bcd9f5d2f2cbfaf0bb8bba669115d105242a0daf0c5895"),
    "nested": ("ConfigBegin ConfigEnd HeadBegin HeadEnd",
               "508d9a9bc240b85bb2846068c725806138c8848e05b2499bf460d3f2a24c1807"),
}
# Full caller bodies covering the spatial ID, frame-age and pose selector,
# the Begin -> draw -> End sequence and, for nested calls, the role check.
OWNERS = {
    "split": "dcc13d56b39fcb60222aaaef0f75d0aa471ae7f3a963efc96e52ece60b16af05",
    "inline": "ebe9e055fb83f414609c00a37030acc1beaed4bc302a635d22cdd58fb304ac29",
    "nested": "1d3c74192ace4bcd9129c883fe049df5d9a87a7ef9edcd83ce458af9728c77ad",
}
# Complete expanded kernels. Same-name programs may select owners, use other
# parameter rows, or apply neck displacement even when the head weight is zero.
KERNELS = {
    "configscale": "683dfc8ceb62140fb2cc0211000a98a733ae976b8c3e80d86c07528ff82df0be",
    "headmorphposed": "352de08201567960695685e9cd233d89d17e7fe41d93e4b391104c8eed7bd395",
    "headmorphposed40": "1927779412c888bff646e41d56e4f6c53674fa0aa05f8c6b6df5ca49c60b8e69",
}
HEIGHT = "configscale"
TEMP = ("Window", "Config", "Input", "Head")


def commands(rows):
    return [" ".join(r.code.lower().split()) for r in rows[1:]]


def signature(sections):
    layout = ("nested" if "commandlistconfigbegin" in sections else
              "split" if "commandlistscaleconfig" in sections else "inline")
    names = ["commandlist" + k.lower() for k in (COMMON + " " + LAYOUTS[layout][0]).split()]
    code = "\n".join(line for k in names for line in [k, *commands(sections.get(k, []))])
    code = re.sub(r"\\qaqm\\persist\\bridge_[0-9a-f]+\\", "@bridge/", code)
    return layout, sha256(code.encode()).hexdigest()


def expand(mod, row, name, inputs, depth=0):
    """Match shader/source.cpp, including the full relative interpolation helper."""
    ensure(depth <= 12 and name.lower().endswith((".hlsl", ".hlsli")), row, "无法核实着色器包含关系")
    path = asset(mod, row, name)
    raw = path.read_bytes()
    relative = mod.relative(path)
    inputs[relative] = {"size": len(raw), "sha256": sha256(raw).hexdigest()}
    for number, line in enumerate(raw.split(b"\n"), 1):
        line = line.removeprefix(b"\xef\xbb\xbf")
        if line.lstrip().startswith(b"#include"):
            directive = replace(row, file=relative, line=number, code=line.decode("utf-8", "replace"))
            inc = re.fullmatch(rb'\s*#include\s*"([^"]+)"\s*', line.partition(b"//")[0])
            ensure(inc and inc[1].isascii(), directive, "未核实的着色器包含指令")
            yield from expand(mod, directive, inc[1].decode(), inputs, depth + 1)
        else:
            yield line


def check_field(mod, rows, inputs):
    ensure(len(rows) == 4 and commands(rows)[:2] == ["type = structuredbuffer", "stride = 16"]
           and parse(rows[3])[0] == "filename", rows[0], "头部位移场声明不匹配")
    path = asset(mod, rows[3], parse(rows[3])[1])
    with path.open("rb") as stream:
        header = stream.read(48)
    ensure(len(header) == 48, rows[3], "位移场头部不完整")
    h = struct.unpack("<12f", header)
    dims = h[3], h[7], h[10]+1
    ensure(all(math.isfinite(x) for x in h) and all(2 <= n <= 65536 and n.is_integer() for n in dims)
           and h[8:11] == tuple(n-1 for n in dims), rows[3], "位移场网格尺寸无效")
    identity = buffer_identity(path)
    ensure(identity["size"] == (4 + math.prod(dims))*16, rows[3], "位移场字节数不符")
    inputs[mod.relative(path)] = identity
    return identity["size"]


def check_uses(mod, migration, file, ns, layout, output, kinds, row):
    # The old output was modified in-place. A new named output is equivalent
    # only if nobody else retains a reference to the previous allocation.
    callers = {HEIGHT: {"split": "scaleconfig", "inline": "nativebegin", "nested": "configbegin"}[layout]}
    callers.update({k: "headbegin" if layout == "nested" else "nativeheadposed" for k in kinds if k != HEIGHT})
    private = {symbol("customshader"+k, ns): "commandlist"+v for k, v in callers.items()}
    if layout == "split":
        for name in ("scaleconfig", "nativeheadposed"):
            private[symbol("commandlist"+name, ns)] = "commandlistnativebegin"
    points = {symbol("commandlist"+name, ns) for name in ("configbegin", "configend", "nativebegin",
                                                          "nativeend", "headbegin", "headend")}
    config = symbol(output, ns)
    field = symbol("resourceheadfield", ns)
    temps = {symbol("resourceefvk"+s, ns) for s in (TEMP[:1] if layout == "inline" else TEMP)}
    ensure(not temps.intersection(mod.bindings), row, "比例暂存资源名已占用")
    prefix = "\\"+ns.lower()+"\\"
    owner = re.compile(re.escape(prefix)+r"(?:nativebegin|nativeend|configbegin|configend|headbegin|headend|head_entry|head_valid)\b", re.I)
    routes, sites = [], []
    existing = {name.lower(): h for name, h in mod.native.items()}
    for lines in mod.rows.values():
        route = any(owner.search(r.code) for r in lines)
        if route:
            ensure(lines[0].section.lower().startswith("commandlist"), lines[0], "姿态调用不在已核实的命令段")
            sites.append(lines[0].where())
            routes.append("\n".join(commands(lines)).replace(prefix, "@"))
            path = Path(lines[0].file).with_suffix(".efvk").as_posix()
            if path.lower() in existing:
                ensure(path in migration.files and sha256(migration.files[path]).hexdigest() == existing[path.lower()],
                       lines[0], "已有原生调用方与重建结果不一致")
        for r in lines:
            if r.code.startswith("["):
                continue
            for token in TOKEN.findall(r.code):
                key = symbol(token, mod.sources[r.file.lower()]["namespace"])
                ensure(key not in temps, r, "比例暂存资源已被引用")
                if key in points:
                    ensure(route and parse(r)[0] == "run", r, "入口存在额外调用或别名")
                elif key in private:
                    ensure(r.file == file and r.section.lower() == private[key]
                           and re.fullmatch(r"run\s*=\s*(customshader|commandlist)\w+", r.code, re.I),
                           r, "存在额外调用或着色器别名")
                elif key == config:
                    ensure(r.file == file and r.section.lower() in ("customshaderconfigscale", "commandlist"+callers[HEIGHT])
                           and re.fullmatch(r"(?:cs-u0\s*=\s*ref|vs-cb[123]\s*=\s*copy)\s+"+output, r.code, re.I),
                           r, "原配置存在其他读写或别名")
                elif key == field and layout != "inline":
                    ensure(parse(r)[0] == "cs-t2" and parse(r)[1].lower().startswith("ref "), r, "位移场另有用途或被写入")
                elif key.startswith("commandlist"+prefix) and parse(r)[0].split()[-1:] == [token.lower()]:
                    raise Reject(r, "辅助命令存在动态别名")
    ensure(sha256("\n\n".join(sorted(routes)).encode()).hexdigest() == OWNERS[layout], row,
           "空间身份、姿态行、帧龄或首尾调用段未通过完整比对")
    return sites


def operation(kind, output, size):
    guard = "($cfg_slot == 1 || $cfg_slot == 2 || $cfg_slot == 3) && x0 >= 0.6 && x0 <= 1.5"
    if kind == HEIGHT:
        return guard+" && cs-cb0->Size >= 256", [
            "ResourceEFVKWindow = copy cs-cb0->Region(cs-cb0->Offset, 256)",
            f"height = {output}, ResourceEFVKWindow, x0, 1", "ResourceEFVKWindow = null"]
    stride = 40 if kind.endswith("40") else 16
    # Match only the old CPU range. With an invalid pose, the shader can still
    # take the bind-space path depending on config flags, so retain dispatch.
    guard += (" && w0 == 1 && y0 >= -0.25 && y0 <= 1.5 && y0 != 0"
              " && (z0 > 0 || z0 === 0) && z0 < 16777216 && z0 % 1 == 0"
              " && cs-cb0->Size >= 80 && cs-t0->Stride == 16 && cs-t0->Size >= (z0 + 3) * 16"
              f" && cs-t2->Stride == 16 && cs-t2->Size == {size}"
              f" && cs-u5->Stride == {stride} && cs-u5->Size >= {stride} && cs-u5->Size <= {4096*stride}"
              f" && cs-u5->Size % {stride} == 0 && $groups == (cs-u5->Size // {stride} + 63) // 64")
    return guard, ["ResourceEFVKInput = ref cs-u5", "ResourceEFVKConfig = ref cs-cb0",
                   "head = ResourceEFVKHead, ResourceEFVKInput, ResourceHeadField, ResourceEFVKConfig, ResourceHeadSkeleton, z0, x0, y0",
                   "cs-u5 = ref ResourceEFVKHead", "ResourceEFVKHead = null",
                   "ResourceEFVKInput = null", "ResourceEFVKConfig = null"]


def convert(mod, migration, file, sections, layout, inputs):
    scale = sections["customshaderconfigscale"]
    row = scale[0]
    original, codec, explicit = mod.scripts[file]
    meta = mod.sources[file.lower()]
    ns = meta["namespace"]
    path = Path(file)
    ensure(explicit and not meta.get("edits") and path.suffix.lower() in (".ini", ".vkini") and ";" not in file,
           row, "比例入口需要独立脚本和显式命名空间")
    ensure(not any(i["reason"] in ("condition", "encoding", "preprocessor") or i["reason"].startswith("include-")
                   for i in mod.issues), row, "无法确认全部分支、编码或包含关系")
    for name, body in sections.items():
        if name.startswith(("commandlist", "customshader")):
            ensure(mod.rows[symbol(name, ns)] == body, body[0], "辅助段跨入口重复定义")
    output = "ResourceScaledConfig16" if layout == "split" else "ResourceScaledConfig"

    def private_resource(name):
        bindings = mod.bindings.get(symbol(name, ns), ())
        return sum(b.get("op") == "declaration" for b in bindings) == 1 and not any("assignment" in b for b in bindings)

    ensure(commands(sections.get(output.lower(), [])) == ["type = rwbuffer", "format = r32g32b32a32_uint", "array = 16"]
           and private_resource(output), row, "缩放配置声明或引用不符")
    size = 0
    kinds = [HEIGHT] if layout == "inline" else list(KERNELS)
    if layout != "inline":
        field = sections.get("resourceheadfield")
        ensure(field and private_resource("resourceheadfield")
               and len(sections.get("resourceheadskeleton", [])) == 1, row, "头部骨架或位移场声明不符")
        size = check_field(mod, field, inputs)
    sites = check_uses(mod, migration, file, ns, layout, output, kinds, row)
    changes = []
    updated = original.copy()
    for kind in kinds:
        body = sections.get("customshader"+kind)
        ensure(body and len(body) > 1 and parse(body[1])[0] == "cs", row, f"缺少完整着色器 {kind}")
        steps = (["cs-u0 = ref "+output.lower(), "dispatch = 1, 1, 1", "cs-u0 = null"] if kind == HEIGHT else
                 ["cs-t0 = ref resourceheadskeleton", "cs-t2 = ref resourceheadfield",
                  "dispatch = $groups, 1, 1", "cs-t2 = null", "cs-t0 = null"])
        ensure(commands(body)[1:] == ["run = commandlistbindconfig", *steps, "cs-cb0 = null"],
               body[0], "计算槽、配置绑定、分派或释放顺序未核实")
        source = b"\n".join(expand(mod, body[1], parse(body[1])[1], inputs))
        ensure(fingerprint(source) == KERNELS[kind], body[1], "展开后的完整计算程序不在白名单内")
        dispatch = body[4 if kind == HEIGHT else 5]
        guard, commands_out = operation(kind, output, size)
        i = dispatch.line-1
        eol = "\r\n" if original[i].endswith("\r\n") else "\n"
        prefix = eol.join(["if "+guard, *("    "+v for v in commands_out), "else"])
        updated[i] = prefix + eol + original[i] + "endif" + eol
        command = next(v for v in commands_out if v.startswith(("height =", "head =")))
        changes.append({**dispatch.where(), "command": command, "condition": guard, "kernel": KERNELS[kind]})
    extra = ["[ResourceEFVKWindow]", "type = Buffer", "format = R32G32B32A32_UINT", "stride = 16"]
    if size:
        extra += ["[ResourceEFVKConfig]", "[ResourceEFVKInput]", "[ResourceEFVKHead]"]
    updated.append(eol + eol.join(extra) + eol)
    native = path.with_suffix(".efvk").as_posix()
    data = "".join(updated).encode(codec)
    # Compare only once, after every dispatch and private declaration is present.
    known = {k.lower(): v for k, v in mod.native.items()}.get(native.lower())
    ensure(known is None or known == sha256(data).hexdigest(), row, "完整原生入口与现有文件不同，保留手改")
    migration.files[native] = data
    migration.requires.add("proportions")
    meta.update(entry=path.with_suffix(".ini").as_posix(), preview=native, edits=len(changes))
    return {"file": file, "layout": layout, "callers": sites, "dispatches": changes}


def review_proportions(mod, migration):
    helpers, retained, inputs = [], [], {}
    files = {}
    for rows in mod.rows.values():
        for row in rows:
            if row.section.lower().startswith(("commandlist", "customshader", "resource")):
                files.setdefault(row.file, {}).setdefault(row.section.lower(), []).append(row)
    for file, sections in sorted(files.items()):
        programs = [(name, r) for name, rows in sections.items() if name.startswith("customshader")
                    for r in rows[1:] if parse(r)[0] == "cs" and
                    (name.removeprefix("customshader") in KERNELS or re.search("height|head", parse(r)[1], re.I))]
        if not programs:
            continue
        layout, proof = signature(sections)
        verified = proof == LAYOUTS[layout][1] and "customshaderconfigscale" in sections
        applied = set()
        if verified:
            try:
                helper = convert(mod, migration, file, sections, layout, inputs)
                helpers.append(helper)
                applied = {d["section"].lower() for d in helper["dispatches"]}
            except Reject as error:
                mod.issue(error.row, "proportions-preserved", error.reason, "proportions")
        for name, r in programs:
            if name not in applied:
                reason = "未核实完整调用链"
                if applied:
                    reason = ("此调用结构只核实了身高，头部可能含额外颈部修正" if layout == "inline"
                              else "保留绑定空间变形或面部姿态记录")
                retained.append({**r.where(), "shader": parse(r)[1], "reason": reason})
    return {"helpers": helpers, "retained": retained, "inputs": inputs}
