"""Publish one verified package, with a private journal outside Mods."""

from pathlib import Path
import os
import re
from uuid import uuid4

from .candidate import prepare
from .files import (MANIFEST, checked, create, digest, external, identity, location, match,
                    move, read, require, save, separate, stamp, target, writer)

PENDING = ("installing", "removing")


class Transaction:
    def __init__(self, mod, *, state=None, scripts=None):
        self.root = location(mod)
        require(self.root.is_dir() and self.root.name and self.root.name.lower() != "mods"
                and not (self.root / "Mods").is_dir(),
                "请选择单个已启用的 Mod 目录。")
        for folder in (self.root, *self.root.parents):
            if folder.name.lower() == "mods":
                break
            require(not folder.name.lower().startswith((".", "disabled")), "不处理隐藏或禁用的 Mod。")
        tools = Path(__file__).resolve().parents[1]
        if scripts is None and tools.name == "tools":
            scripts = tools.parent / "skills/efmi-rabbitfx-to-native/scripts"
        self.scripts = scripts
        self.state = external(state, self.root) if state is not None else None
        self.key = digest(os.fsencode(os.path.normcase(str(self.root))))
        self.directory_id = identity(self.root)[:2]

    @property
    def vault(self):
        require(self.state is not None, "请指定 Mods 树外同卷的事务目录。")
        return checked(checked(self.state) / self.key)

    @property
    def journal(self):
        return self.vault / "transaction.json"

    def _load(self):
        if not checked(self.journal).exists():
            return None
        tx = read(self.journal)
        require(tx["key"] == self.key and tx["directory"] == identity(self.root)[:2]
                and re.fullmatch("[0-9a-f]{32}", tx["id"]), "Mod 目录或事务身份不符。")
        names = [f["path"] for f in tx["files"]]
        require(len(names) >= 2 and names[-1] == MANIFEST and tx["files"][-1]["owned"]
                and len(names) == len(set(n.casefold() for n in names)), "无效的事务目标集合。")
        for name in names:
            target(self.root, name)
        return tx

    def _inputs(self, preview):
        require(self.scripts is not None, "请用 --scripts 指向可信的预览器脚本目录。")
        directory = external(preview, self.root)
        scripts = external(self.scripts, self.root)
        separate(directory, scripts)
        if self.state is not None:
            separate(directory, self.state)
            separate(scripts, self.state)
        return directory, scripts

    def plan(self, preview):
        """Rebuild in memory. No state directory, staging or writes."""
        plan, _, _ = prepare(self.root, *self._inputs(preview))
        if self.state is not None:
            tx = self._load()
            self._ready(tx)
        return plan

    def _verify(self, files):
        for item in files:
            match(target(self.root, item["path"]), item["proof"])

    def _ready(self, tx):
        if tx:
            require(tx["phase"] in ("installed", "removed"), "事务曾中断，请先恢复。")
            if tx["phase"] == "installed":
                self._verify(tx["files"])

    def status(self):
        tx = self._load()
        if tx and tx["phase"] == "installed":
            self._verify(tx["files"])
        return tx or {"phase": "absent"}

    def _stage(self, tx):
        return checked(self.vault / tx["id"])

    def _transfer(self, tx, install, *, recovering=False, recheck=None):
        # The manifest is always last to appear and first to leave.
        order = range(len(tx["files"]))
        for i in (order if install else reversed(order)):
            item = tx["files"][i]
            if not item["owned"]:
                continue
            path = target(self.root, item["path"])
            work = checked(self._stage(tx) / str(i))
            src, dst = (work, path) if install else (path, work)
            if recovering and dst.exists():
                match(dst, item["proof"])
                continue
            if install:
                require(not target(self.root, MANIFEST).exists(), "发布期间出现其他清单。")
                if item["path"] == MANIFEST:
                    if recheck:
                        recheck()
                    self._verify(tx["files"][:-1])
            move(src, dst, item["proof"])

    def _finish(self, tx, installed):
        if installed:
            self._verify(tx["files"])
        phase = "installed" if installed else "removed"
        save(self.journal, tx | {"phase": phase})
        if not installed:
            # Only discard our generated copies after the journal is final.
            for i, item in enumerate(tx["files"]):
                if item["owned"]:
                    path = self._stage(tx) / str(i)
                    match(path, item["proof"])
                    path.unlink()
            self._stage(tx).rmdir()
        return phase

    def _recover(self, tx):
        if not tx or tx["phase"] not in PENDING:
            return {"phase": tx["phase"] if tx else "absent"}
        installed = tx["phase"] == "removing"
        self._transfer(tx, installed, recovering=True)
        return {"phase": self._finish(tx, installed)}

    def recover(self):
        """Roll an interrupted install or undo back to its starting state."""
        if not checked(self.journal).exists():
            return {"phase": "absent"}
        with writer(self.vault):
            return self._recover(self._load())

    def _commit(self, tx, install, recheck=None):
        save(self.journal, tx | {"phase": "installing" if install else "removing"})
        try:
            self._transfer(tx, install, recheck=recheck)
            phase = self._finish(tx, install)
        except Exception:
            self._recover(self._load())
            raise
        changed = [item["path"] for item in tx["files"] if item["owned"]]
        return {"phase": phase, "changed": changed if install else changed[::-1]}

    def apply(self, preview):
        """Only add missing entries. An existing file is never replaced."""
        inputs = self._inputs(preview)
        with writer(self.vault):
            prior = self._load()
            self._ready(prior)
            plan, payload, recheck = prepare(self.root, *inputs)
            if prior and prior["phase"] == "installed":
                require(not any(f["owned"] for f in plan["files"]), "请先撤销上一份预览。")
                return {"phase": "installed", "changed": []}
            if not plan["files"][-1]["owned"]:
                return {"phase": "pre-existing", "changed": []}
            require(self.directory_id == identity(self.root)[:2] and self.directory_id[0] == self.vault.stat().st_dev,
                    "Mod 目录已变或事务目录不在同一卷。")
            tx = plan | {"id": uuid4().hex, "key": self.key, "directory": self.directory_id}
            self._stage(tx).mkdir()
            for i, item in enumerate(tx["files"]):
                if item["owned"]:
                    staged = self._stage(tx) / str(i)
                    create(staged, payload[item["path"]])
                    item["proof"] = stamp(staged)
                    require(item["proof"]["sha256"] == item["sha256"], "暂存校验失败。")
            return self._commit(tx, True, recheck)

    def undo(self):
        """Withdraw only owned files. No preview, source or skill is needed."""
        if not checked(self.journal).exists():
            return {"phase": "removed", "changed": []}
        with writer(self.vault):
            tx = self._load()
            self._ready(tx)
            if not tx or tx["phase"] == "removed":
                return {"phase": "removed", "changed": []}
            return self._commit(tx, False)
