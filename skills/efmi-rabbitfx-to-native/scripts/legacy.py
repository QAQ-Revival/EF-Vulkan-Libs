"""Load the enabled legacy EFMI scripts, preserving lines and symbol provenance."""

from collections import defaultdict
from dataclasses import dataclass
import hashlib
import os
from pathlib import Path
import re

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


def inventory(children):
    return [(p.name, disabled(p)) for p in children
            if p.is_dir() or p.name.lower() == "ef-vulkan.mod" or p.suffix.lower() in (".ini", ".vkini", ".efvk", ".efpart")]


def disabled(path):
    return path.name.lower().startswith((".", "disabled")) or path.is_symlink() or path.is_junction()


class LegacyMod:
    def __init__(self, root):
        self.root = root
        self.issues = []
        self.skipped = []
        self.includes = []
        self.sources = {}
        self.scripts = {}
        self.rows = defaultdict(list)
        self.directories = {}
        self.native = {}
        self.manifest = None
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

    def possible_image(self, name):
        rows = self.bindings.get(name)
        return bool(rows) and all("type" not in row or "texture" in row["type"].lower() for row in rows)

    def discover(self, folder):
        children = sorted(folder.iterdir(), key=lambda p: p.name.lower())
        self.directories[self.relative(folder)] = inventory(children)
        # The selected root may already have a native version. Keep it solely
        # for comparison. A nested package owns its own scripts.
        if folder != self.root and (folder / "ef-vulkan.mod").is_file():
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
            elif path.name.lower() == "ef-vulkan.mod" or path.suffix.lower() in (".efvk", ".efpart"):
                raw = path.read_bytes()
                self.native[self.relative(path)] = hashlib.sha256(raw).hexdigest()
                if path.name.lower() == "ef-vulkan.mod":
                    self.manifest = raw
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
                or path == self.root or path.suffix.lower() in (".efvk", ".efpart") or depth >= 48):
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
                self.rows[block].append(row)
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
            self.rows[block].append(row)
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
