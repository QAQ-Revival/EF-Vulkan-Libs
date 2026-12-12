"""Publish only verifiable, inactive previews outside the source tree."""

import hashlib
import json
from pathlib import Path
import tempfile

from legacy import disabled, inventory


def digest(data):
    return hashlib.sha256(data).hexdigest()


def serialize(data):
    return (json.dumps(data, ensure_ascii=False, indent=2) + "\n").encode()


def seal(report, files, root):
    # Keep receipts independent of the user's absolute path and of run history.
    report["generator"] = "efmi-rabbitfx-to-native/2"
    report["mod"] = root.name
    report["outputs"] = {name: digest(data) for name, data in sorted(files.items())}
    report["checksum"] = digest(serialize(report))
    files["report.json"] = serialize(report)


def verify_sources(mod):
    for directory, expected in mod.directories.items():
        path = mod.root / directory
        if disabled(path) or inventory(sorted(path.iterdir(), key=lambda p: p.name.lower())) != expected:
            raise ValueError(f"扫描后入口发生变化，请重新预览。目录 {directory}")
    sources = {meta["file"]: meta["sha256"] for meta in mod.sources.values()}
    for name, expected in (sources | mod.native).items():
        path = mod.root / name
        if disabled(path) or digest(path.read_bytes()) != expected:
            raise ValueError(f"扫描后源文件发生变化，请重新预览。文件 {name}")


def check_existing(output, root):
    if not output.exists():
        return {}
    if not output.is_dir() or (output / "ef-vulkan.mod").exists():
        raise ValueError("输出须为独立预览目录，不能覆盖活动清单。")
    if not any(output.iterdir()):
        return {}
    receipt = output / "report.json"
    refusal = "输出目录含非本工具生成的文件、旧版报告或手工修改，请另选新目录。"
    if disabled(receipt) or not receipt.is_file():
        raise ValueError(refusal)
    raw = receipt.read_bytes()
    try:
        data = json.loads(raw)
    except ValueError:
        raise ValueError(refusal) from None
    if (not isinstance(data, dict) or data.get("generator") != "efmi-rabbitfx-to-native/2"
            or data.get("mod") != root.name or serialize(data) != raw):
        raise ValueError(refusal)
    checksum = data.pop("checksum", None)
    if checksum != digest(serialize(data)):
        raise ValueError(refusal)
    expected = data["outputs"] | {"report.json": digest(raw)}
    seen = set()
    for parent, dirs, files in output.walk():
        for name in dirs + files:
            path = parent / name
            relative = path.relative_to(output).as_posix()
            if disabled(path) or name.lower() == "ef-vulkan.mod":
                raise ValueError(refusal)
            if path.is_dir():
                continue
            if relative not in expected or not path.is_file() or digest(path.read_bytes()) != expected[relative]:
                raise ValueError(refusal)
            seen.add(relative)
    if seen != expected.keys():
        raise ValueError(refusal)
    return expected


def write_preview(mod, output):
    if output.is_symlink() or output.is_junction():
        raise ValueError("输出路径不能是链接。")
    output = output.resolve()
    if (output.is_relative_to(mod.root) or mod.root.is_relative_to(output)
            or any(part.lower() == "mods" for part in output.parts)):
        raise ValueError("输出须位于源目录和 Mods 目录之外。")
    previous = check_existing(output, mod.root)
    hashes = {name: digest(data) for name, data in mod.files.items()}
    verify_sources(mod)
    if mod.core_proofs:
        verify_sources(mod.core)
    if hashes == previous:
        return
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent, prefix=".efmi-preview-") as work:
        staged = Path(work)
        for name, data in mod.files.items():
            if hashes[name] != previous.get(name):
                dest = staged / name
                dest.parent.mkdir(parents=True, exist_ok=True)
                dest.write_bytes(data)
        output.mkdir(exist_ok=True)
        # Only replace generated files whose previous bytes were verified.
        # Publish the new receipt last so incomplete writes cannot look current.
        for name in previous.keys() - hashes.keys():
            (output / name).unlink()
        for name in mod.files:
            if hashes[name] != previous.get(name):
                dest = output / name
                dest.parent.mkdir(parents=True, exist_ok=True)
                (staged / name).replace(dest)
