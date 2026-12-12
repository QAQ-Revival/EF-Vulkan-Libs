"""Rebuild the selected Mod once with the trusted previewer's own implementation."""

from pathlib import Path
import json
import sys

from .files import MANIFEST, Conflict, checked, digest, require, stamp, target


def load_skill(scripts):
    # The skill uses flat sibling imports. Never select Python code from a report.
    require((scripts / "preview.py").is_file(), "请指定可信的预览器 scripts 目录。")
    for path in scripts.glob("*.py"):
        module = sys.modules.get(path.stem)
        if module is not None:
            require(getattr(module, "__file__", None) and Path(module.__file__).resolve() == path,
                    f"预览器模块重名，请在独立解释器中运行 {path.name}")
    bytecode = sys.dont_write_bytecode
    sys.dont_write_bytecode = True
    sys.path.insert(0, str(scripts))
    try:
        import preview
        import preview_output
    finally:
        sys.path.pop(0)
        sys.dont_write_bytecode = bytecode
    return preview, preview_output


def regenerate(root, output, scripts):
    skill, writer = load_skill(scripts)
    expected = writer.check_existing(output, root)
    require("report.json" in expected, "请选择预览器生成的完整独立目录。")
    raw = checked(output / "report.json").read_bytes()
    report = json.loads(raw)
    require(digest(raw) == expected["report.json"], "读取期间预览已变化。")
    runtime, caps = report["runtime"], report["capabilities"]
    require(runtime in skill.SUPPORTED and "base-textures" in caps and set(caps) <= set(skill.SUPPORTED[runtime]),
            "不支持该运行库版本或能力组合。")
    require(report["status"] == "needs-validation" and report["entries"]
            and not report["summary"]["blocked"] and not report["summary"]["retained"],
            "预览为空、有阻塞或仍含旧路径，不能安装。")

    # A fresh matches-preview report already includes the installed entries.
    # Only when replaying an earlier report, reconstruct its original inventory
    # in memory, then check every new destination against the rebuilt bytes.
    added = {}

    class Rebuild(skill.Preview):
        def discover(self, folder):
            yield from super().discover(folder)
            if folder == root:
                for name in self.native.keys() - report["existing_native"].keys():
                    if name == MANIFEST or (name.endswith(".efvk") and self.native[name] == expected.get(name)):
                        added[name] = self.native.pop(name)
                        if name == MANIFEST:
                            self.manifest = None

    mod = Rebuild(root, runtime, caps)
    current = mod.scan()
    require(mod.files["report.json"] == raw
            and (current["outputs"] | {"report.json": digest(raw)}) == expected,
            "源文件、依赖、报告或产物与当前预览器完整重建结果不同，请重新预览。")
    mod.native.update(added)
    return mod, current, writer, skill


def prepare(root, output, scripts):
    try:
        mod, report, writer, skill = regenerate(root, output, scripts)
    except Conflict:
        raise
    except (KeyError, TypeError, AttributeError, ValueError) as exc:
        raise Conflict(f"无法核对预览，{exc}") from exc

    entries = {}
    for source in report["sources"]:
        if "entry" not in source:
            continue
        name = source["file"]
        path = Path(name)
        require(path.suffix.lower() in (".ini", ".vkini") and source["entry"] == path.with_suffix(".ini").as_posix()
                and source["preview"] == path.with_suffix(".efvk").as_posix(), f"入口映射不符 {name}")
        entries[source["preview"]] = name
    require(len(entries) == len(report["entries"]) == len({name.casefold() for name in entries}),
            "清单有重名或遗漏的入口。")
    preview = MANIFEST + ".preview"
    manifest = ["version = 1", "requires = " + ", ".join(report["requires"])]
    manifest.extend("entry = " + name for name in report["entries"])
    active = ("\n".join(manifest) + "\n").encode()
    comment, _, body = mod.files[preview].partition(b"\n")
    require(comment.startswith(b";") and body == active, "清单预览与重新生成的声明不一致。")
    payload = {name: mod.files[name] for name in entries}
    payload[MANIFEST] = active
    known = {name.casefold(): sha for name, sha in mod.native.items()}
    files = []
    for name, content in payload.items():
        path = target(root, name)
        before = stamp(path) if path.exists() else None
        sha = digest(content)
        require(known.get(name.casefold()) == (before and before["sha256"]), f"扫描后已有文件变化 {name}")
        # A fully matching pre-existing package may carry its own manifest
        # comments. Never rewrite or take ownership of that declaration.
        declared = name == MANIFEST and report["entry_review"]["status"] == "matches-preview"
        require(not before or before["sha256"] == sha or declared, f"已有文件内容不同，保留原件 {name}")
        files.append({"path": name, "source": entries.get(name, preview), "sha256": sha,
                      "owned": before is None, "proof": before})
    require(files[-1]["owned"] or not any(f["owned"] for f in files),
            "已有生效清单但入口不完整，拒绝补写。")
    proof = digest(mod.files["report.json"])
    plan = {"mod": root.name, "runtime": report["runtime"], "requires": report["requires"],
            "sources": {s["file"]: s["sha256"] for s in report["sources"]},
            "report": proof, "verify": report["summary"]["verify"], "files": files}

    def before_manifest():
        # Account for our own provisional scripts, then let the previewer
        # verify its original directory inventory, selected sources and inputs.
        changed = set()
        for item in files[:-1]:
            if item["owned"]:
                path = Path(item["path"])
                folder = path.parent.as_posix()
                mod.directories[folder].append((path.name, False))
                changed.add(folder)
                mod.native[item["path"]] = item["sha256"]
        for folder in changed:
            mod.directories[folder].sort(key=lambda pair: pair[0].lower())
        try:
            writer.verify_sources(mod)
            if mod.core_proofs:
                writer.verify_sources(mod.core)
            skill.verify_shapes(mod)
        except ValueError as exc:
            raise Conflict(str(exc)) from exc
        require(digest(checked(output / "report.json").read_bytes()) == proof,
                "安装期间预览已被重新生成。")

    return plan, payload, before_manifest
