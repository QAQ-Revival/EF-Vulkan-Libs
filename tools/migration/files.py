"""Small filesystem primitives for an additive, single-volume transaction."""

from contextlib import contextmanager
from hashlib import file_digest, sha256
import json
import os
from pathlib import Path
import re
from uuid import uuid4

MANIFEST = "ef-vulkan.mod"


class Conflict(ValueError):
    """An input or ownership check failed. Preserve the user's files."""


def require(ok, message):
    if not ok:
        raise Conflict(message)


def digest(data):
    return sha256(data).hexdigest()


def checked(path):
    require(not path.is_symlink() and not path.is_junction(), f"不处理链接或联接点 {path.name}")
    return path


def location(value):
    path = Path(os.path.abspath(value))
    for part in reversed((path, *path.parents)):
        checked(part)
    return path.resolve()


def separate(path, other):
    require(not path.is_relative_to(other) and not other.is_relative_to(path),
            "Mod、预览和事务目录必须相互独立。")


def external(value, root):
    path = location(value)
    separate(path, root)
    require(all(p.lower() != "mods" for p in path.parts), "预览和事务目录须在 Mods 树外。")
    return path


def target(root, name):
    require(isinstance(name, str) and (name == MANIFEST or name.endswith(".efvk")),
            "只允许清单和 .efvk 入口。")
    path = checked(root)
    for token in name.split("/"):
        require(token and token == token.strip() and not token.endswith(".")
                and not token.lower().startswith((".", "disabled"))
                and not re.search(r'[\x00-\x1f<>:"\\|?*;]', token)
                and not re.fullmatch(r"(?i)(con|prn|aux|nul|com\d|lpt\d)(?:\..*)?", token),
                f"入口路径不安全 {name!r}")
        path = checked(path / token)
    require(path.parent.is_dir(), f"入口父目录不存在 {name}")
    return path


def identity(path):
    stat = checked(path).stat()
    return [stat.st_dev, stat.st_ino, stat.st_size, stat.st_mtime_ns, stat.st_nlink]


def stamp(path):
    require(checked(path).is_file(), f"缺少文件 {path.name}")
    before = identity(path)
    with path.open("rb") as stream:
        sha = file_digest(stream, "sha256").hexdigest()
    require(before == identity(path), f"读取期间文件已变化 {path.name}")
    return {"id": before, "sha256": sha}


def match(path, proof):
    require(stamp(path) == proof, f"入口被修改、替换或重新链接 {path.name}")


def create(path, data):
    with checked(path).open("xb") as stream:
        stream.write(data)
        stream.flush()
        os.fsync(stream.fileno())


def move(src, dst, proof):
    # No replace on a Mod path, even if another writer wins after preflight.
    match(src, proof)
    checked(dst)
    if os.name == "nt":
        src.rename(dst)
    else:
        os.link(src, dst)
        src.unlink()
    match(dst, proof)


@contextmanager
def writer(directory):
    checked(directory).mkdir(parents=True, exist_ok=True)
    with checked(directory / "write.lock").open("a+b") as stream:
        if os.name == "nt":
            import msvcrt
            stream.seek(0)
            msvcrt.locking(stream.fileno(), msvcrt.LK_NBLCK, 1)
        else:
            import fcntl
            fcntl.flock(stream.fileno(), fcntl.LOCK_EX | fcntl.LOCK_NB)
        yield  # Closing the handle releases the OS lock, including on process exit.


def encode(value):
    return (json.dumps(value, ensure_ascii=False, sort_keys=True, indent=2) + "\n").encode()


def save(path, record):
    tmp = path.with_name(uuid4().hex + ".tmp")
    create(tmp, encode(record | {"checksum": digest(encode(record))}))
    tmp.replace(checked(path))  # Only the private journal can be replaced.


def read(path):
    raw = checked(path).read_bytes()
    data = json.loads(raw)
    require(isinstance(data, dict) and encode(data) == raw, "事务记录格式已变。")
    signature = data.pop("checksum", None)
    require(signature == digest(encode(data)), "事务记录已变，请保留现场核对。")
    return data
