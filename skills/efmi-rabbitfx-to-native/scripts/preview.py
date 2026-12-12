"""Scan a single legacy EFMI Mod and optionally write an inactive preview."""

import argparse
from collections import Counter, defaultdict
from dataclasses import dataclass
import hashlib
import json
import os
from pathlib import Path
import re
import sys

from trace_draws import call_graph, trace_draws

CAPABILITIES = ("base-textures", "glow", "cutout", "rain")
DEFAULTS = {84: CAPABILITIES[:2], 85: CAPABILITIES[:3]}
CALLS = {"settextures": "textures", "run": "effects",
         "clean": "clear-effects", "cleantextures": "clear-textures"}
TEXTURES = {"diffuse": "diffuse", "lightmap": "lightmap", "normalmap": "normal",
            "glowmap": "glow", "fxmap": "cutout", "rainmap": "rain", "discardmap": "discard"}
PARAMS = {"h": "hue", "s": "saturation", "v": "value", "interpolate": "mix", "brightness": "intensity"}
FIXED = re.compile(r"(?<![\w$\\])(?:ps-t(?:60|61|7[0-4])|[xyzw](?:172|217)|1718\.[123])\b", re.I)
SOURCE = re.compile(r"resource[^\s[\]]+|pool[^\s[\]]+\[.+\]|ps-t\d+", re.I)
BRIDGE = re.compile(r"\\QAQM\\Persist\\(Bridge_[a-f0-9]+)\\", re.I)
EXTERNAL = "\\rabbitfx\\"
REFERENCE = re.compile(r"(?<![\w\\])(?:commandlist|customshader|resource|pool|filter|\$)\\rabbitfx\\", re.I)
HEADER = "<file>"


def symbol(name, namespace):
    name = name.lower().split("[", 1)[0]
    for kind in ("commandlist", "customshader", "resource", "pool", "$"):
        if name.startswith(kind) and not name.startswith(kind + "\\"):
            return kind + "\\" + namespace.lower() + "\\" + name[len(kind):]
    return name


def code_part(line):
    # Match loader.cpp: protect a semicolon inside the first quoted string.
    end = line.find(";")
    if end < 0:
        return line.strip()
    quote = line.find('"')
    if 0 <= quote < end < (closing := line.find('"', quote + 1)):
        end = line.find(";", closing + 1)
    return (line if end < 0 else line[:end]).strip()


@dataclass
class Row:
    file: str
    line: int
    section: str
    code: str

    def where(self):
        return {"file": self.file, "line": self.line, "section": self.section}

    @property
    def id(self):
        return f"{self.file}:{self.line}"


def disabled(path):
    return path.name.lower().startswith((".", "disabled")) or path.is_symlink() or path.is_junction()


class Preview:
    def __init__(self, root, runtime, capabilities):
        self.root = root
        self.runtime = runtime
        self.capabilities = capabilities
        self.requires = {"base-textures"}
        self.issues = []
        self.skipped = []
        self.includes = []
        self.sources = {}
        self.scripts = {}
        self.files = {}
        self.blocks = defaultdict(list)
        self.bindings = defaultdict(list)
        self.saved = set()
        self.bridges = set()
        self.keys = 0
        self.references = []
        self.non_draw = set()

    def issue(self, row, reason, detail, capability, level="blocked"):
        if isinstance(row, Row):
            source = {**row.where(), "code": row.code}
        else:
            source = {k: row[k] for k in ("file", "line", "section", "code")}
        self.issues.append({**source, "reason": reason, "detail": detail,
                            "capability": capability, "level": level})

    def relative(self, path):
        return path.relative_to(self.root).as_posix()

    def discover(self, folder):
        children = sorted(folder.iterdir(), key=lambda p: p.name.lower())
        # Only the runtime knows whether an existing native package compiles.
        if (folder / "ef-vulkan.mod").is_file():
            name = self.relative(folder / "ef-vulkan.mod")
            self.issue(Row(name, 1, HEADER, ""), "native-package",
                       "已有原生清单。该子树需运行库确认实际入口。", "entry-selection")
            self.skipped.append({"path": self.relative(folder), "reason": "native-package"})
            return
        for path in children:
            if disabled(path):
                self.skipped.append({"path": self.relative(path), "reason": "disabled-or-hidden"})
            elif path.is_dir():
                yield from self.discover(path)
            elif path.suffix.lower() in (".ini", ".vkini"):
                if path.suffix.lower() == ".ini" and path.with_suffix(".vkini").is_file():
                    self.skipped.append({"path": self.relative(path), "reason": "vkini"})
                else:
                    yield path

    def include(self, row, value, depth):
        edge = row.where()
        self.includes.append(edge)
        value = value.replace("\\", "/")
        path = Path(os.path.normpath(self.root / Path(row.file).parent / value))
        if (not value or ":" in value or value.startswith("/") or not path.is_relative_to(self.root)
                or path == self.root or path.suffix.lower() == ".efvk" or depth >= 48):
            self.issue(row, "include-boundary", "包含路径越界、无效、直接指向原生脚本或超过嵌套上限。", "include")
            return
        for p in path.parents:
            if p == self.root:
                break
            if disabled(p) or (p / "ef-vulkan.mod").is_file():
                self.issue(row, "include-disabled", "包含路径经过禁用目录、链接或独立原生包，未读取。", "include")
                return
        if path.suffix.lower() == ".ini" and path.with_suffix(".vkini").is_file():
            path = path.with_suffix(".vkini")
        edge["target"] = self.relative(path)
        if disabled(path):
            self.issue(row, "include-disabled", "显式包含指向禁用、隐藏或链接脚本，未读取。", "include")
        elif not path.is_file():
            self.issue(row, "include-missing", "找不到显式包含的脚本。", "include")
        else:
            self.read(path, depth + 1)

    def read(self, path, depth=0):
        name = self.relative(path)
        if name.lower() in self.sources:
            return
        raw = path.read_bytes()
        meta = {"file": name, "sha256": hashlib.sha256(raw).hexdigest()}
        self.sources[name.lower()] = meta
        try:
            lines = raw.decode("utf-8-sig").splitlines(keepends=True)
        except UnicodeDecodeError as e:
            self.issue(Row(name, raw.count(b"\n", 0, e.start) + 1, HEADER, ""),
                       "encoding", "脚本不是有效的 UTF-8，未解析。", "utf-8")
            return
        rows = []
        section = HEADER
        namespace = ""
        for n, line in enumerate(lines, 1):
            code = code_part(line)
            if not code:
                continue
            if code.startswith("[") and code.endswith("]"):
                section = code[1:-1].strip()
            row = Row(name, n, section, code)
            rows.append(row)
            key, _, value = code.partition("=")
            if section == HEADER and key.strip().lower() == "namespace":
                namespace = value.strip()
            if section.lower().startswith("include"):
                if key.strip().lower() == "include":
                    self.include(row, value.strip(), depth)
                elif key.strip().lower() == "include_recursive":
                    self.issue(row, "include-recursive", "递归包含需对照运行库实际入口。", "include")
        mods = next((p for p in path.parents if p.name.lower() == "mods"), self.root)
        ns = namespace or str(path.relative_to(mods.parent)).replace("/", "\\")
        meta["namespace"] = ns
        if ns.lower() == "rabbitfx":
            self.issue(rows[0], "provider", "这是共享 RabbitFX 实现，不能当成调用方替换。", "provider")
            return
        codec = "utf-8-sig" if raw.startswith(b"\xef\xbb\xbf") else "utf-8"
        self.scripts[name] = (lines, codec, bool(namespace))
        guards = []
        block = f"{name} [{HEADER}]"
        for row in rows:
            section = row.section.lower()
            if row.code.startswith("[") and row.code.endswith("]"):
                if guards:
                    self.issue(guards[0], "condition", "段落结束时仍有未关闭条件。", "control-flow")
                guards.clear()
                block = (symbol(section, ns) if section.startswith(("commandlist", "customshader"))
                         else f"{row.id} [{section}]")
                if section.startswith("textureoverride"):
                    self.blocks[block].append({**row.where(), "id": row.id, "code": row.code,
                                               "op": "override", "phase": "pre"})
                if section.startswith(("resource", "pool")):
                    self.bindings[symbol(section, ns)].append({**row.where(), "op": "declaration"})
                if section.startswith("shaderregex"):
                    self.issue(row, "shader-regex", "需核对自定义 ShaderRegex 和绑定。", "shader-regex")
                if section.startswith("key"):
                    self.keys += 1
                if section.startswith(("key", "present", "constants")):
                    self.non_draw.add(block)
                if REFERENCE.search(section):
                    self.issue(row, "external-section", "段落定义直接依赖 RabbitFX 命名空间。", "provider")
                continue
            self.command(row, ns, block, guards)
        if guards:
            self.issue(guards[0], "condition", "脚本结束时仍有未关闭条件。", "control-flow")

    def command(self, row, ns, block, guards):
        code = row.code
        prefix = re.match(r"(?:pre|post) +", code, re.I)
        phase = prefix[0] if prefix else ""
        body = code[len(phase):]
        key, _, value = body.partition("=")
        key, value = key.strip().lower(), value.strip()
        section = row.section.lower()
        self.bridges.update(s.lower() for s in BRIDGE.findall(code))
        if section.startswith(("resource", "pool")) and (key in ("filename", "type", "format") or key.startswith("pool_")):
            self.bindings[symbol(section, ns)].append({**row.where(), key: value})
        event = {**row.where(), "id": row.id, "code": code, "phase": phase.strip().lower() or "pre"}
        if guards:
            event["conditions"] = [g.line for g in guards]
        kind = body.lower().split(maxsplit=1)[0]
        if kind in ("if", "elif", "else", "endif"):
            if kind == "if":
                guards.append(row)
            elif not guards:
                self.issue(row, "condition", "分支没有匹配的 if。", "control-flow")
            elif kind == "endif":
                guards.pop()
            else:
                if guards[-1].code.lower() == "else":
                    self.issue(row, "condition", "else 后出现额外分支。", "control-flow")
                guards[-1] = row
            event["op"] = "elif" if body.lower().startswith("else if ") else kind
        elif key == "run":
            event.update(op="call", target=symbol(value, ns))
        elif key in ("draw", "drawindexed", "drawindexedinstanced", "drawinstanced"):
            event["op"] = "draw"
        elif key == "handling" and value.lower() == "skip":
            event["op"] = "skip"
        elif key.startswith(("resource", "pool", "commandlist")) and not section.startswith(("pool", "resource")):
            target = re.sub(r"^(?:ref|reference|copy|copy_desc)\s+", "", value, flags=re.I)
            event.update(op="alias", name=symbol(key, ns), target=symbol(target, ns))
            self.bindings[event["name"]].append({"assignment": row.id})
        elif key.startswith(("$", "local ", "global ", "persist ")):
            event.update(op="assign", name=symbol(key.split()[-1], ns))
        elif key.startswith("ps-t") or key == "checktextureoverride":
            event["op"] = "binding"
        if body.startswith("#"):
            self.issue(row, "preprocessor", "静态预览未展开预处理指令。", "preprocessor")
            event["op"] = "directive"
        if FIXED.search(body):
            self.issue(row, "fixed-binding", "直接读写常用固定槽、参数或过滤值，需确认保存和恢复次序。", "fixed-bindings")
            event["fixed"] = True
            event.setdefault("op", "fixed")
        if REFERENCE.search(body) and not section.startswith("include"):
            self.references.append((event, block, ns, phase, key, value))
            event.setdefault("op", "unresolved")
            if key.startswith("resource" + EXTERNAL):
                field = TEXTURES.get(key.removeprefix("resource" + EXTERNAL))
            elif key.startswith("$" + EXTERNAL):
                field = PARAMS.get(key.removeprefix("$" + EXTERNAL))
            else:
                field = None
            if field:
                event.update(op="stage", field=field, value=value)
            elif key == "run" and value.lower().startswith("commandlist" + EXTERNAL):
                event["op"] = CALLS.get(value.lower().removeprefix("commandlist" + EXTERNAL), "unresolved")
            elif REFERENCE.search(value) and event.get("name"):
                self.saved.add(event["name"])
        if "op" in event:
            self.blocks[block].append(event)

    def convert(self, event, block, ns, phase, key, value):
        lower = value.lower()
        section = event["section"].lower()
        feature = None
        if event.get("fixed"):
            return  # Already reported, including the command text.
        if not section.startswith(("commandlist", "customshader", "textureoverride")) or block in self.non_draw:
            return self.issue(event, "non-draw", "此段可能在绘制回调以外执行。", "draw-context")
        if section.startswith("commandlist") and event["phase"] == "post":
            return self.issue(event, "post", "普通 CommandList 的 post 阶段不由原生编译器调度。", "post")
        if key == "run" and lower.startswith("commandlist" + EXTERNAL):
            op = event["op"]
            if op == "unresolved":
                return self.issue(event, "call", "未识别的 RabbitFX 命令。", "command")
            if self.runtime == 84:
                if op.startswith("clear-"):
                    return self.issue(event, "cleanup", ".84 无法独立清理已应用的贴图或效果。", op)
                if op == "effects":
                    feature = "glow"
            new = "material = " + op
        elif REFERENCE.search(value):
            if key.startswith(("$" + EXTERNAL, "resource" + EXTERNAL)) and key in lower:
                return self.issue(event, "self-reference", "表达式需要读取该字段写入前的值。", "state-read")
            return self.issue(event, "read-or-alias", "读取、转存或别名依赖 RabbitFX 状态。", "state-read")
        elif key.startswith("resource" + EXTERNAL):
            field = event.get("field")
            if not field:
                return self.issue(event, "texture", "未知的 RabbitFX 贴图字段。", "texture")
            if field == "discard":
                return self.issue(event, "discard", "DiscardMap 与 FXMap 的语义不同，缺少对应能力。", "discard")
            if lower != "null":
                src = re.fullmatch(r"(?:ref|reference) +(.+)", value, re.I)
                if not src or not SOURCE.fullmatch(src[1]) or "->" in value:
                    return self.issue(event, "copy-or-source", "只支持明确引用的贴图、池元素、ps-t 或 null。", "texture-reference")
                address = symbol(src[1], ns)
                event["source"] = address
                if address in self.saved:
                    return self.issue(event, "restore", "恢复此前保存的 RabbitFX 资源，需成对迁移。", "state-restore")
                if not address.startswith("ps-t") and address not in self.bindings:
                    return self.issue(event, "unresolved-resource", "Mod 内找不到资源声明或赋值。", "resource")
                value = src[1] if field == "rain" else "ref " + src[1]
            if field in ("glow", "cutout", "rain") and (lower != "null" or self.runtime == 84):
                feature = field
            new = f"material.{field} = {value}"
        elif key.startswith("$" + EXTERNAL):
            field = event.get("field")
            if not field or not value:
                return self.issue(event, "parameter", "未知的 RabbitFX 参数或空表达式。", "parameter")
            if any(symbol(v, ns) in self.saved for v in re.findall(r"\$[\w\\]+", value)):
                return self.issue(event, "restore", "表达式依赖先前读出的 RabbitFX 参数。", "state-restore")
            if field == "mix" and not re.fullmatch(r"(?:0(?:\.\d*)?|\.\d+|1(?:\.0*)?)", value):
                return self.issue(event, "mix-range", "原生 mix 限制在 0 到 1，需要核实插值的取值范围。", "unclamped-mix")
            feature = "glow"
            new = f"material.{field} = {value}"
        else:
            return self.issue(event, "reference", "无法安全改写此命名空间引用。", "reference")
        if feature:
            if feature not in self.capabilities:
                return self.issue(event, "missing-" + feature, f"目标未启用 {feature}，原行保留。", feature)
            self.requires.add(feature)
            if feature == "rain":
                self.issue(event, "rain-validation", "仅部分采样可确认，需在雨天核对实际通道和画面。", "rain", "verify")
        return phase + new

    def render(self, calls):
        # Defer edits until all forward declarations, save/restore pairs and
        # non-draw callers (including hotkeys) are visible.
        queue = sorted(self.non_draw)
        for block in queue:
            for child in calls.get(block, ()):
                if child not in self.non_draw:
                    self.non_draw.add(child)
                    queue.append(child)
        if self.saved:
            # Restoring through a second local resource is still a state read.
            copies = defaultdict(set)
            for events in self.blocks.values():
                for event in events:
                    if event["op"] == "alias":
                        copies[event["target"]].add(event["name"])
            queue = list(self.saved)
            for source in queue:
                for target in copies.get(source, ()):
                    if target not in self.saved:
                        self.saved.add(target)
                        queue.append(target)
        grouped = defaultdict(list)
        for item in self.references:
            grouped[item[0]["file"]].append(item)
        for name, items in grouped.items():
            path = Path(name)
            meta = self.sources[name.lower()]
            lines, codec, explicit_ns = self.scripts[name]
            meta.update(references=len(items), edits=0)
            problem = None
            if path.suffix.lower() not in (".ini", ".vkini") or ";" in name:
                problem = "清单无法替代此脚本路径。"
            elif (self.root / path.with_suffix(".efvk")).exists():
                problem = "已有同名原生脚本，跳过输出。"
            if problem:
                for event, *_ in items:
                    event["legacy"] = True
                    self.issue(event, "entry", problem, "entry-selection")
                continue
            if path.suffix.lower() == ".vkini" and not explicit_ns:
                self.issue(items[0][0], "implicit-namespace",
                           "同名原生入口会把隐式命名空间从 .vkini 改成 .ini。", "namespace")
            for item in items:
                event = item[0]
                replacement = self.convert(*item)
                if not replacement:
                    event["legacy"] = True
                    continue
                event["preview"] = replacement
                index = event["line"] - 1
                lines[index] = lines[index].replace(event["code"], replacement, 1)
                meta["edits"] += 1
            native = path.with_suffix(".efvk").as_posix()
            meta["preview"] = native
            if meta["edits"]:
                meta["entry"] = path.with_suffix(".ini").as_posix()
            self.files[native] = "".join(lines).encode(codec)

    def scan(self):
        for path in sorted(self.discover(self.root)):
            self.read(path)
        calls = call_graph(self.blocks)
        self.render(calls)
        draws = trace_draws(self.blocks, calls, self.issue)
        sources = sorted(self.sources.values(), key=lambda m: m["file"].lower())
        entries = [s["entry"] for s in sources if "entry" in s]
        requires = [f for f in CAPABILITIES if f in self.requires]
        manifest = ["; Inactive preview. Keep the complete legacy package.", "version = 1",
                    "requires = " + ", ".join(requires), *("entry = " + name for name in entries)]
        self.files["ef-vulkan.mod.preview"] = ("\n".join(manifest) + "\n").encode()
        self.issues.sort(key=lambda i: (i["file"].lower(), i["line"], i["reason"]))
        blocked = sum(i["level"] == "blocked" for i in self.issues)
        mapped = sum(s.get("edits", 0) for s in sources)
        counts = Counter(e.get("field", e["op"]) for e, *_ in self.references)
        report = {
            "runtime": self.runtime, "capabilities": [f for f in CAPABILITIES if f in self.capabilities],
            "status": "legacy-required" if blocked else "needs-validation" if entries else "no-references",
            "summary": {
                "files": len(sources), "references": len(self.references), "mapped": mapped,
                "retained": len(self.references) - mapped, "blocked": blocked,
                "verify": len(self.issues) - blocked, "draws": len(draws),
                "draw_sites": len({(d["file"], d["line"]) for d in draws if d["kind"] == "explicit"}),
                "caller_candidates": sum(d["kind"] == "caller-candidate" for d in draws),
                "keys": self.keys, "operations": dict(sorted(counts.items())),
            },
            "requires": requires, "entries": entries, "bridges": sorted(self.bridges),
            "issues": self.issues, "includes": self.includes, "skipped": self.skipped, "sources": sources,
        }
        self.files["report.json"] = (json.dumps(report, ensure_ascii=False, indent=2) + "\n").encode()
        self.files["events.json"] = (json.dumps({"sections": self.blocks, "bindings": self.bindings},
                                               ensure_ascii=False, indent=2) + "\n").encode()
        self.files["draws.json"] = (json.dumps(draws, ensure_ascii=False, indent=2) + "\n").encode()
        return report

    def write(self, output):
        output = output.resolve()
        if (output.is_relative_to(self.root) or self.root.is_relative_to(output)
                or any(part.lower() == "mods" for part in output.parts)):
            raise ValueError("输出须位于源目录和 Mods 目录之外。")
        if output.exists():
            if not output.is_dir():
                raise ValueError("输出路径必须是目录。")
            if any(output.iterdir()):
                # An unchanged run is a no-op. Never overwrite stale artifacts or
                # follow an existing link while populating an output directory.
                existing = list(output.rglob("*"))
                if (any(p.is_symlink() or p.is_junction() for p in existing)
                        or {p.relative_to(output).as_posix() for p in existing if p.is_file()} != set(self.files)
                        or any((output / p).read_bytes() != b for p, b in self.files.items())):
                    raise ValueError("输出目录非空且内容不同，请选用新的独立目录。")
                return
        output.mkdir(parents=True, exist_ok=True)
        for name, data in self.files.items():
            dest = output / name
            dest.parent.mkdir(parents=True, exist_ok=True)
            with dest.open("xb") as stream:
                stream.write(data)


def main():
    parser = argparse.ArgumentParser(description="只读扫描单个 EFMI Mod，按需生成不生效的原生材质预览。")
    parser.add_argument("mod", type=Path, help="单个 Mod 目录")
    parser.add_argument("--output", type=Path, help="独立预览目录，省略时只打印报告")
    parser.add_argument("--runtime", type=int, choices=sorted(DEFAULTS), default=84, help="目标版本，默认 84")
    parser.add_argument("--capabilities", help="逗号分隔的能力，例如 base-textures,glow,cutout,rain")
    args = parser.parse_args()
    caps = set(DEFAULTS[args.runtime])
    if args.capabilities is not None:
        caps = {c.strip().lower() for c in args.capabilities.split(",")}
        if "base-textures" not in caps or not caps.issubset(CAPABILITIES if args.runtime == 85 else DEFAULTS[84]):
            parser.error("须包含 base-textures，cutout 和 rain 需 --runtime 85。")
    if not args.mod.is_dir() or disabled(args.mod.absolute()) or args.mod.resolve().name.lower() == "mods":
        parser.error("请选择单个已启用的 Mod 目录。")
    preview = Preview(args.mod.resolve(), args.runtime, caps)
    try:
        preview.scan()
        if args.output:
            preview.write(args.output)
    except (OSError, ValueError) as exc:
        parser.error(str(exc))
    sys.stdout.buffer.write(preview.files["report.json"])


if __name__ == "__main__":
    main()
