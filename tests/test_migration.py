"""Single-Mod transactions. All changes are confined to temporary synthetic packages."""

from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
from types import SimpleNamespace
import json
import sys
import tempfile
import unittest
from unittest.mock import patch

BASE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(BASE))
from tools.migration import Conflict, Transaction, candidate, transaction
from tools.migration.__main__ import main
from tools.migration.files import MANIFEST, digest, stamp, writer

SCRIPTS = Path(__file__).resolve().parent
BODY = "synthetic body"
TRIM = "synthetic trim"
FILES = ["body.efvk", "detail/trim.efvk", MANIFEST]


def sample(root):
    for name, value in {"body.ini": BODY, "detail/trim.ini": "; DX11", "detail/trim.vkini": TRIM,
                        "menu.ini": "[Constants]\nglobal persist $saved=3\n", "Shared.dds": "asset",
                        "custom.efvk": "; mine", "DISABLED_old/other.ini": "; disabled",
                        "preset.json": "state", "profile.qaqm-persistbak": "user"}.items():
        path = root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(value.encode())


def serialize(value):
    return json.dumps(value, sort_keys=True).encode()


class Preview:
    """Two synthetic files exercise the public rebuild protocol, without a converter."""

    def __init__(self, root, runtime, caps):
        self.root = root
        self.native = {}
        self.directories = {}
        self.core_proofs = {}

    def discover(self, folder):
        for p in sorted(folder.rglob("*")):
            if p.suffix == ".efvk" or p.name == MANIFEST:
                self.native[p.relative_to(folder).as_posix()] = digest(p.read_bytes())
            elif p.suffix in (".ini", ".vkini"):
                yield p.relative_to(folder).as_posix()

    def scan(self):
        inputs = {n: digest((self.root / n).read_bytes()) for n in self.discover(self.root)}
        self.inventory = inputs
        pairs = [("body.ini", "body.ini"), ("detail/trim.vkini", "detail/trim.ini")]
        sources = [{"file": n, "entry": e, "sha256": inputs[n], "preview": e[:-4] + ".efvk"} for n, e in pairs]
        entries = [e for n, e in pairs]
        self.directories = {".": [], "detail": []}
        self.files = {s["preview"]: (self.root / s["file"]).read_bytes() for s in sources}
        self.files["draws.json"] = b"[]"
        self.files[MANIFEST + ".preview"] = (
            "; inactive\nversion = 1\nrequires = base-textures\nentry = body.ini\nentry = detail/trim.ini\n").encode()
        data = dict(runtime=88, capabilities=["base-textures"], requires=["base-textures"], status="needs-validation",
                    sources=sources, existing_native=self.native.copy(), entries=entries, inventory=inputs,
                    summary=dict(blocked=int(self.files["body.efvk"] == b"unsupported"), retained=0, verify=0),
                    entry_review={"status": "no-manifest"}, outputs={k: digest(v) for k, v in self.files.items()})
        report = data | {"checksum": digest(serialize(data))}
        self.files["report.json"] = serialize(report)
        return report


def verify_sources(scan):
    if {n: digest((scan.root / n).read_bytes()) for n in scan.discover(scan.root)} != scan.inventory:
        raise ValueError("fixture inputs changed")


def render(root, directory):
    scan = Preview(root, 88, ["base-textures"])
    report = scan.scan()
    for name, content in scan.files.items():
        path = directory / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(content)
    return report


def existing(output, root):
    return {p.relative_to(output).as_posix(): digest(p.read_bytes()) for p in output.rglob("*") if p.is_file()}


API = SimpleNamespace(Preview=Preview, SUPPORTED={88: ["base-textures"]}, verify_shapes=lambda _: None)
FORMAT = SimpleNamespace(check_existing=existing, verify_sources=verify_sources)


def snapshot(root):
    return {p.relative_to(root).as_posix(): stamp(p) for p in root.rglob("*") if p.is_file()}


class Interrupted(BaseException):
    pass


class MigrationTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.base = Path(temp.name).resolve()
        self.root = self.base / "Mods/A/Example"
        self.state = self.base / "transactions"
        self.preview = self.base / "preview"
        sample(self.root)
        self.original = snapshot(self.root)
        self.enterContext(patch.object(candidate, "load_skill", return_value=(API, FORMAT)))
        self.report = render(self.root, self.preview)
        self.tx = self.open()

    def open(self, root=None):
        return Transaction(root or self.root, state=self.state, scripts=SCRIPTS)

    def test_no_implicit_preview_code(self):
        with self.assertRaises(Conflict):
            Transaction(self.root).plan(self.preview)

    def test_read_only_default_and_separate_packages(self):
        original = snapshot(self.base)
        out = StringIO()
        with redirect_stdout(out):
            main([str(self.root), "--scripts", str(SCRIPTS), "--preview", str(self.preview),
                  "--state", str(self.state)])
        plan = json.loads(out.getvalue())
        self.assertEqual([item["path"] for item in plan["files"]], FILES)
        self.assertEqual(plan["files"][1]["source"], "detail/trim.vkini")
        self.assertEqual(snapshot(self.base), original)
        self.assertFalse(self.state.exists())
        second = self.base / "Mods/B/Example"
        sample(second)
        other = self.open(second)
        render(second, self.base / "second")
        self.assertEqual(self.tx.apply(self.preview)["changed"], FILES)
        installed = snapshot(self.root)
        self.assertEqual(installed.keys() - self.original.keys(), set(FILES))
        for name in FILES[:-1]:
            self.assertEqual((self.root / name).read_bytes(), (self.preview / name).read_bytes())
        self.assertIn(b"entry = detail/trim.ini\n", (self.root / MANIFEST).read_bytes())
        self.assertEqual(self.open().apply(self.preview)["changed"], [])
        self.assertEqual(snapshot(self.root), installed)
        other.apply(self.base / "second")
        before = snapshot(second)
        self.assertEqual(self.open().undo()["changed"], FILES[::-1])
        self.assertEqual(self.tx.undo()["changed"], [])
        self.assertEqual(snapshot(second), before)
        self.assertEqual(snapshot(self.root), self.original)
        self.assertEqual(other.status()["phase"], "installed")

    def test_existing_files_and_same_byte_replacement(self):
        borrowed = self.root / FILES[0]
        borrowed.write_bytes((self.preview / FILES[0]).read_bytes())
        original = snapshot(self.root)
        self.assertEqual(self.tx.apply(self.preview)["changed"], FILES[1:])
        for name in FILES:
            file = self.root / name
            old = file.rename(file.with_suffix(".saved"))
            for raw in [b"my changes", old.read_bytes()]:
                file.write_bytes(raw)
                before = snapshot(self.root)
                for action in [self.tx.undo, lambda: self.tx.apply(self.preview)]:
                    with self.assertRaises(Conflict):
                        action()
                self.assertEqual(snapshot(self.root), before)
            file.unlink()
            old.rename(file)
        self.assertEqual(self.tx.undo()["changed"], FILES[:0:-1])
        self.assertEqual(snapshot(self.root), original)
        borrowed.write_bytes(b"my own script")
        with self.assertRaises(Conflict):
            self.tx.apply(self.preview)
        self.assertEqual(borrowed.read_bytes(), b"my own script")

    def test_manifest_without_all_entries_and_existing_install(self):
        active = (self.preview / (MANIFEST + ".preview")).read_bytes().partition(b"\n")[2]
        (self.root / MANIFEST).write_bytes(active)
        with self.assertRaises(Conflict):
            self.tx.apply(self.preview)
        for name in FILES[:-1]:
            (self.root / name).write_bytes((self.preview / name).read_bytes())
        before = snapshot(self.root)
        self.assertEqual(self.tx.apply(self.preview)["phase"], "pre-existing")
        self.assertFalse(self.tx.undo()["changed"])
        self.assertEqual(snapshot(self.root), before)

    def test_changed_source_and_offline_undo(self):
        preferred = self.root / "body.vkini"
        preferred.write_bytes(BODY.encode())
        with self.assertRaises(Conflict):
            self.tx.apply(self.preview)
        preferred.unlink()
        self.tx.apply(self.preview)
        for name in ["body.ini", "detail/trim.ini", "Shared.dds", "preset.json", "profile.qaqm-persistbak"]:
            with (self.root / name).open("ab") as stream:
                stream.write(b"\n; saved later")
        with self.assertRaises(Conflict):
            self.tx.apply(self.preview)
        (self.preview / "report.json").unlink()
        before = snapshot(self.root)
        Transaction(self.root, state=self.state, scripts=self.base / "missing").undo()
        expected = {k: v for k, v in before.items() if k not in FILES}
        self.assertEqual(snapshot(self.root), expected)
        new = self.base / "fresh"
        render(self.root, new)
        self.tx.apply(new)
        self.tx.undo()
        self.assertEqual(snapshot(self.root), expected)

    def test_resealed_and_blocked_previews(self):
        receipt = self.preview / "report.json"
        for name in [FILES[0], MANIFEST + ".preview", "draws.json"]:
            path = self.preview / name
            payload = path.read_bytes()
            path.write_bytes(payload + b"extra")
            data = {k: v for k, v in self.report.items() if k != "checksum"}
            data["outputs"] = data["outputs"] | {name: digest(path.read_bytes())}
            receipt.write_bytes(serialize(data | {"checksum": digest(serialize(data))}))
            with self.assertRaises(Conflict):
                self.tx.apply(self.preview)
            path.write_bytes(payload)
            receipt.write_bytes(serialize(self.report))
        self.assertEqual(snapshot(self.root), self.original)
        (self.root / "body.ini").write_bytes(b"unsupported")
        self.assertTrue(render(self.root, self.preview)["summary"]["blocked"])
        with self.assertRaises(Conflict):
            self.tx.apply(self.preview)

    def test_failure_and_interrupted_publication_in_both_directions(self):
        original_move = transaction.move
        for install in [True, False]:
            if not install:
                self.tx.apply(self.preview)
            before = snapshot(self.root)
            for error in [OSError, Interrupted]:
                for name in FILES:
                    def fail_after(src, dst, proof):
                        original_move(src, dst, proof)
                        if (dst if install else src) == self.root / name:
                            raise error()

                    with self.subTest(install=install, name=name, error=error):
                        with patch.object(transaction, "move", fail_after), self.assertRaises(error):
                            self.tx.apply(self.preview) if install else self.tx.undo()
                        if error is Interrupted:
                            with self.assertRaises(Conflict):
                                self.open().apply(self.preview)
                            self.open().recover()
                        self.assertEqual(snapshot(self.root), before)
                        self.assertEqual(self.open().status()["phase"], "removed" if install else "installed")

    def test_inputs_change_while_publishing(self):
        original_move = transaction.move
        new = self.root / "body.vkini"

        def introduce_script(src, dst, proof):
            original_move(src, dst, proof)
            if dst == self.root / FILES[1]:
                new.write_bytes(b"new preferred script")

        with patch.object(transaction, "move", introduce_script), self.assertRaises(Conflict):
            self.tx.apply(self.preview)
        self.assertEqual(new.read_bytes(), b"new preferred script")
        self.assertEqual(snapshot(self.root), self.original | {"body.vkini": stamp(new)})
        new.unlink()

        def competing_creation(src, dst, proof):
            if dst == self.root / FILES[1]:
                dst.write_bytes(b"other author")
            original_move(src, dst, proof)

        with patch.object(transaction, "move", competing_creation), self.assertRaises(FileExistsError):
            self.tx.apply(self.preview)
        self.assertEqual((self.root / FILES[1]).read_bytes(), b"other author")
        self.assertFalse((self.root / MANIFEST).exists())
        self.assertFalse((self.root / FILES[0]).exists())

    def test_boundaries_lock_and_receipt(self):
        with self.assertRaises(Conflict):
            self.open(self.root.parents[1])
        for state in [self.root / "journal", self.root.parent / "journal", self.preview / "journal"]:
            with self.assertRaises(Conflict):
                Transaction(self.root, state=state, scripts=SCRIPTS).apply(self.preview)
            self.assertFalse(state.exists())
        with writer(self.tx.vault), self.assertRaises(OSError):
            self.tx.apply(self.preview)
        self.tx.apply(self.preview)
        original = snapshot(self.root)
        journal = self.tx.journal
        journal.write_bytes(journal.read_bytes().replace(b"body.efvk", b"body.ini"))
        with self.assertRaises(Conflict):
            self.tx.undo()
        self.assertEqual(snapshot(self.root), original)


if __name__ == "__main__":
    unittest.main()
