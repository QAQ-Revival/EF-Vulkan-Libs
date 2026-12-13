"""Partition one native script into an ordered, byte-preserving package preview."""
from argparse import ArgumentParser
from pathlib import Path
import re


def chunks(source, limit=1000):
    """Prefer section boundaries. A long layout breaks at a control boundary."""
    lines = source.splitlines(keepends=True)
    if limit < 1 or not lines:
        raise ValueError("Expected a non-empty script and a positive line limit")
    starts = [0]
    section = b""
    groups = set()
    group = b"header"
    for i, line in enumerate(lines):
        code = line.strip().partition(b";")[0].strip().lower()
        if code.startswith(b"[") and code.endswith(b"]"):
            section = code[1:-1]
            kind = next((prefix for prefix in (b"nativemenu", b"nativeaction", b"resource",
                         b"commandlist", b"customshader") if section.startswith(prefix)), b"header")
            if i and kind != group and group != b"header":
                groups.add(i)
            elif i and kind != group and any(row.lstrip().startswith(b"[") for row in lines[:i]):
                groups.add(i)
            group = kind
            if i:
                starts.append(i)
        elif section.startswith(b"nativemenu") and re.match(rb"(button|slider|panel|drag)\s*=", code):
            starts.append(i)
    starts.append(len(lines))
    start = 0
    for a, b in zip(starts, starts[1:]):
        if a > start and (a in groups or b - start > limit):
            yield lines[start:a]
            start = a
        while b - start > limit:
            yield lines[start:start + limit]
            start += limit
    if start < len(lines):
        yield lines[start:]


def label(lines):
    first = lines[0].strip().lower()
    control = re.match(rb"(button|slider|panel|drag)\s*=\s*(\d+)", first)
    if control:
        return "page-" + control[2].decode("ascii")[:8]
    name = re.findall(rb"[a-z0-9]+", first)
    return (name[0][:36].decode("ascii") if name else "continuation")


def partition(source, limit=1000):
    blocks = list(chunks(source, limit))
    entry = b"".join(blocks[0])
    parts = {f"{i:03d}-{label(block)}.efpart": b"".join(block)
             for i, block in enumerate(blocks[1:], 1)}
    if entry + b"".join(parts.values()) != source:
        raise ValueError("Partition changed script bytes")
    return entry, parts


def preview(path, output, limit=1000):
    path = Path(path).resolve(strict=True)
    output = Path(output)
    if path.suffix.lower() != ".efvk" or not path.is_file() or ";" in path.name:
        raise ValueError("Select a single .efvk entry")
    source = path.read_bytes()
    source.decode("utf-8-sig")
    entry, parts = partition(source, limit)
    output.mkdir(parents=True, exist_ok=False)
    (output / path.name).write_bytes(entry)
    manifest = ["version = 1", "requires = base-textures" + (", entry-parts" if parts else ""),
                "entry = " + path.with_suffix(".ini").name]
    if parts:
        directory = output / (path.stem + ".parts")
        directory.mkdir()
        for name, data in parts.items():
            (directory / name).write_bytes(data)
            manifest.append(f"part = {directory.name}/{name}")
    # An inactive fragment. Retain the original requires and other entries
    # when integrating the lines into the complete package manifest.
    (output / "ef-vulkan.mod.preview").write_text("\n".join(manifest) + "\n", encoding="utf-8")
    return len(parts)


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("script", type=Path)
    parser.add_argument("output", type=Path, help="New directory for the inactive preview")
    parser.add_argument("--lines", type=int, default=1000)
    args = parser.parse_args()
    print(f"Prepared {preview(args.script, args.output, args.lines)} parts")
