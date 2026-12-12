"""Convert equivalent commands and keep unresolved lines byte-for-byte."""

from collections import defaultdict
from pathlib import Path
import re

from legacy import EXTERNAL, PARAMS, REFERENCE, SOURCE, TEXTURES, symbol
from material_scopes import prove_scopes
from active_evidence import pass_condition
from active_material import plan_active


class Migration:
    def __init__(self, mod):
        self.mod = mod
        self.capabilities = mod.capabilities
        self.requires = {"base-textures"}
        self.scopes = []
        self.files = {}

    def convert(self, event, block, ns, phase, key, value):
        lower = value.lower()
        section = event["section"].lower()
        feature = None
        state_read = False
        if event.get("fixed"):
            return  # Already reported, including the command text.
        if not section.startswith(("commandlist", "customshader", "textureoverride")) or block in self.mod.non_draw:
            return self.mod.issue(event, "non-draw", "此段可能在绘制回调以外执行。", "draw-context")
        if section.startswith("commandlist") and event["phase"] == "post":
            return self.mod.issue(event, "post", "普通 CommandList 的 post 阶段不由原生编译器调度。", "post")
        if event["op"] in ("if", "elif") and (condition := pass_condition(event["code"][len(phase):])):
            feature = "active-material"
            new = condition
            event["evidence"] = "pass-comparison"
        elif key == "run" and lower.startswith("commandlist" + EXTERNAL):
            op = event["op"]
            if op == "unresolved":
                return self.mod.issue(event, "call", "未识别的 RabbitFX 命令。", "command")
            if self.mod.runtime == 84:
                if op.startswith("clear-"):
                    return self.mod.issue(event, "cleanup", ".84 无法独立清理已应用的贴图或效果。", op)
                if op == "effects":
                    feature = "glow"
            new = "material = " + op
        elif REFERENCE.search(value) and "material-state" in self.capabilities:
            if re.fullmatch(r"resource\w+", key):
                match = re.fullmatch(r"(?:ref|reference) +resource\\rabbitfx\\(\w+)", lower)
                field = TEXTURES.get(match[1]) if match else None
                if not field:
                    return self.mod.issue(event, "pending-texture", "只支持明确引用已知待提交贴图。", "state-read")
                if field == "discard":
                    feature = "discard"
                event["reads_pending"] = [field]
                lhs = event["code"][len(phase):].partition("=")[0].strip()
                new = f"{lhs} = ref material.{field}"
            elif key.startswith("$" + EXTERNAL) and event.get("field") in PARAMS.values():
                field = event["field"]
                reads = []

                def parameter(match):
                    source = PARAMS.get(match[1].lower())
                    if not source:
                        return match[0]
                    reads.append(source)
                    return "material." + source

                expr = re.sub(r"(?<![\w\\])\$\\rabbitfx\\([\w\\]+)(?![\w\\.\[])", parameter, value, flags=re.I)
                if not reads or REFERENCE.search(expr) or field == "mix":
                    return self.mod.issue(event, "pending-expression", "含未知参数、索引或未确认取值范围的插值。", "state-read")
                event["reads_pending"] = sorted(set(reads))
                feature = "glow"
                new = f"material.{field} = {expr}"
            else:
                return self.mod.issue(event, "read-or-alias", "此引用不属于可证明等价的材质读取或完整快照。", "state-read")
            state_read = True
        elif REFERENCE.search(value):
            if key.startswith(("$" + EXTERNAL, "resource" + EXTERNAL)) and key in lower:
                return self.mod.issue(event, "self-reference", "表达式需要读取该字段写入前的值。", "material-state")
            return self.mod.issue(event, "read-or-alias", "读取、转存或别名依赖 RabbitFX 状态。", "material-state")
        elif key.startswith("resource" + EXTERNAL):
            field = event.get("field")
            if not field:
                return self.mod.issue(event, "texture", "未知的 RabbitFX 贴图字段。", "texture")
            if field == "discard":
                if lower != "null" and self.mod.runtime < 88:
                    return self.mod.issue(event, "discard", "此版本不支持非空 DiscardMap，不能用 FXMap 代替。", "discard")
                feature = "material-state" if lower == "null" else "discard"
            if lower != "null":
                src = re.fullmatch(r"(?:ref|reference) +(.+)", value, re.I)
                if not src or not SOURCE.fullmatch(src[1]) or "->" in value:
                    return self.mod.issue(event, "copy-or-source", "只支持明确引用的贴图、池元素、ps-t 或 null。", "texture-reference")
                address = symbol(src[1], ns)
                event["source"] = address
                if address in self.mod.saved:
                    return self.mod.issue(event, "restore", "恢复此前保存的 RabbitFX 资源，需成对迁移。", "state-restore")
                if not address.startswith("ps-t") and address not in self.mod.bindings:
                    return self.mod.issue(event, "unresolved-resource", "Mod 内找不到资源声明或赋值。", "resource")
                if field == "discard" and not address.startswith("ps-t") and not self.mod.possible_image(address):
                    return self.mod.issue(event, "discard-source", "DiscardMap 的来源不是贴图。", "discard")
                value = src[1] if field == "rain" else "ref " + src[1]
            if field in ("glow", "cutout", "rain") and (lower != "null" or self.mod.runtime == 84):
                feature = field
            new = f"material.{field} = {value}"
        elif key.startswith("$" + EXTERNAL):
            field = event.get("field")
            if not field or not value:
                return self.mod.issue(event, "parameter", "未知的 RabbitFX 参数或空表达式。", "parameter")
            if any(symbol(v, ns) in self.mod.saved for v in re.findall(r"\$[\w\\]+", value)):
                return self.mod.issue(event, "restore", "表达式依赖先前读出的 RabbitFX 参数。", "state-restore")
            if field == "mix" and not re.fullmatch(r"(?:0(?:\.\d*)?|\.\d+|1(?:\.0*)?)", value):
                return self.mod.issue(event, "mix-range", "原生 mix 限制在 0 到 1，需要核实插值的取值范围。", "unclamped-mix")
            feature = "glow"
            new = f"material.{field} = {value}"
        else:
            return self.mod.issue(event, "reference", "无法安全改写此命名空间引用。", "reference")
        if feature:
            if feature not in self.capabilities:
                return self.mod.issue(event, "missing-" + feature, f"目标未启用 {feature}，原行保留。", feature)
            self.requires.add(feature)
            if feature == "rain":
                self.mod.issue(event, "rain-validation", "仅部分采样可确认，需在雨天核对实际通道和画面。", "rain", "verify")
            if feature == "discard":
                self.mod.issue(event, "discard-validation", "只确认部分 FaceShadow 采样，需实测遮罩与阴影。", "discard", "verify")
        if state_read:
            self.requires.add("material-state")
        return phase + new

    def render(self, calls):
        mod = self.mod
        # Defer edits until all forward declarations, save/restore pairs and
        # non-draw callers (including hotkeys) are visible.
        queue = sorted(mod.non_draw)
        for block in queue:
            for child in calls.get(block, ()):
                if child not in mod.non_draw:
                    mod.non_draw.add(child)
                    queue.append(child)
        if mod.saved:
            # Restoring through a second local resource is still a state read.
            copies = defaultdict(set)
            for events in mod.blocks.values():
                for event in events:
                    if event["op"] == "alias":
                        copies[event["target"]].add(event["name"])
            queue = list(mod.saved)
            for source in queue:
                for target in copies.get(source, ()):
                    if target not in mod.saved:
                        mod.saved.add(target)
                        queue.append(target)
        replacements = {}
        fieldwise = set()
        if "active-material" in self.capabilities:
            replacements, fieldwise = plan_active(mod, self.requires)
        if "material-state" in self.capabilities:
            snapshots, self.scopes = prove_scopes(mod, calls, fieldwise)
            replacements.update(snapshots)
            if self.scopes:
                self.requires.add("material-state")

        by_file = defaultdict(dict)
        fixed_blocks = set()
        for block, events in mod.blocks.items():
            for event in events:
                if event["id"] in replacements:
                    by_file[event["file"]][event["id"]] = (event, None)
                elif event.get("fixed"):
                    fixed_blocks.add(block)
                    reason = ("固定槽或参数未能证明完整、私有且同分支配对，保留原行。"
                              if "material-state" in self.capabilities else "直接读写固定槽、参数或过滤值，需核对快照。")
                    mod.issue(event, "fixed-binding", reason, "fixed-bindings")
        for item in mod.references:
            event = item[0]
            by_file[event["file"]][event["id"]] = (event, item)
        for name, items in by_file.items():
            path = Path(name)
            meta = mod.sources[name.lower()]
            lines, codec, explicit_ns = mod.scripts[name]
            meta.update(references=sum(item is not None for _, item in items.values()), edits=0, mapped=0)
            if path.suffix.lower() not in (".ini", ".vkini") or ";" in name:
                for event, _ in items.values():
                    event["legacy"] = True
                    mod.issue(event, "entry", "清单无法替代此脚本路径。", "entry-selection")
                continue
            if path.suffix.lower() == ".vkini" and not explicit_ns:
                mod.issue(next(iter(items.values()))[0], "implicit-namespace",
                          "同名原生入口会把隐式命名空间从 .vkini 改成 .ini。", "namespace")
            for ident, (event, item) in items.items():
                if ident in replacements:
                    replacement = replacements[ident]
                elif ("material-state" in self.capabilities and item[1] in fixed_blocks and
                      (REFERENCE.search(item[-1]) or event["op"] == "stage")):
                    replacement = mod.issue(event, "incomplete-scope",
                                            "存在未闭合或不能证明等价的快照，保留相关材质引用。", "material-state")
                else:
                    replacement = self.convert(*item)
                if replacement is None:
                    event["legacy"] = True
                    continue
                event["preview"] = replacement
                index = event["line"] - 1
                lines[index] = lines[index].replace(event["code"], replacement, 1)
                meta["edits"] += 1
                meta["mapped"] += int(item is not None)
            native = path.with_suffix(".efvk").as_posix()
            meta["preview"] = native
            if meta["edits"]:
                meta["entry"] = path.with_suffix(".ini").as_posix()
            self.files[native] = "".join(lines).encode(codec)
