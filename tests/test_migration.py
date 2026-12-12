"""Single-Mod transactions. All changes are confined to temporary synthetic packages."""

from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
import json
import sys
import tempfile
import unittest
from unittest.mock import patch

BASE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(BASE))
from tools.migration import Conflict, Transaction, transaction
from tools.migration.__main__ import main
from tools.migration.files import MANIFEST, digest, stamp, writer

SKILL = next(p / "skills/efmi-rabbitfx-to-native" for p in [BASE, *BASE.parents]
             if (p / "skills/efmi-rabbitfx-to-native/scripts/preview.py").is_file())
SCRIPTS = SKILL / "scripts"
sys.path.insert(0, str(SCRIPTS))
from preview import Preview, SUPPORTED
from preview_output import serialize
with patch.object(sys, "path", [str(SKILL / "tests"), *sys.path]):
    from test_shape_preview import SYNTHETIC, fingerprint, make
    from test_scope_flow import WRAPPED, helpers

BODY = r"""namespace = Sample\Clothes
[Constants]
global persist $outfit = 1
[ResourceBody]
filename = Shared.dds
[CommandListClothes]
if $outfit
Resource\RabbitFX\Diffuse = ref ResourceBody
run = CommandList\RabbitFX\SetTextures
drawindexed = 3, 0, 0
endif
"""
TRIM = r"""namespace = Sample\Face
[CommandListTrim]
Resource\RabbitFX\Diffuse = ref Resource\Sample\Clothes\Body
run = CommandList\RabbitFX\SetTextures
"""
FILES = ["body.efvk", "detail/trim.efvk", MANIFEST]


def sample(root):
    for name, value in {"body.ini": BODY, "detail/trim.ini": "; DX11", "detail/trim.vkini": TRIM,
                        "menu.ini": "[Constants]\nglobal persist $saved=3\n", "Shared.dds": "asset",
                        "custom.efvk": "; mine", "DISABLED_old/other.ini": "; disabled",
                        "preset.json": "state", "profile.qaqm-persistbak": "user"}.items():
        path = root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(value.encode())


def render(root, directory, runtime=88):
    scan = Preview(root, runtime, SUPPORTED[runtime])
    report = scan.scan()
    scan.write(directory)
    return report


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
        self.report = render(self.root, self.preview)
        self.tx = self.open()

    def open(self, root=None):
        return Transaction(root or self.root, state=self.state, scripts=SCRIPTS)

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

    def test_matching_user_manifest_stays_unowned(self):
        root = self.base / "Mods/B/Standalone"
        root.mkdir(parents=True)
        (root / "body.ini").write_bytes(BODY.encode())
        preview = self.base / "standalone"
        render(root, preview)
        (root / "body.efvk").write_bytes((preview / "body.efvk").read_bytes())
        (root / MANIFEST).write_bytes(b"; user's note\n" + (preview / (MANIFEST + ".preview")).read_bytes())
        before = snapshot(root)
        self.assertEqual(render(root, preview)["entry_review"]["status"], "matches-preview")
        self.assertEqual(self.open(root).apply(preview)["phase"], "pre-existing")
        self.assertEqual(self.open(root).undo()["changed"], [])
        self.assertEqual(snapshot(root), before)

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
        (self.root / "body.ini").write_bytes((BODY + "run = CommandList\\RabbitFX\\Unknown\n").encode())
        self.assertTrue(render(self.root, self.preview)["summary"]["blocked"])
        with self.assertRaises(Conflict):
            self.tx.apply(self.preview)

    def test_shape_inputs_and_replay(self):
        root = self.base / "Mods/B/Shape"
        (root / "pose.ini").write_text(make(root), encoding="utf-8")
        (root / "body.ini").write_text(BODY, encoding="utf-8")
        preview = self.base / "shape"
        tx = self.open(root)
        with patch("shape_review.POSITION_SHA", fingerprint(SYNTHETIC)):
            report = render(root, preview, 104)
            self.assertEqual(report["shape_review"]["removed"], 2)
            tx.apply(preview)
            self.assertIn(b"shape = ResourceOut", (root / "pose.efvk").read_bytes())
            self.assertEqual(self.open(root).apply(preview)["changed"], [])
            before = snapshot(root)
            fresh = render(root, preview, 104)
            self.assertEqual(fresh["entry_review"]["status"], "matches-preview")
            self.assertEqual(fresh["entry_review"]["listed_byte_matches"], 2)
            self.assertEqual(self.open(root).apply(preview)["changed"], [])
            self.assertEqual(snapshot(root), before)
            buf = root / "A.buf"
            buf.write_bytes(b"test" + buf.read_bytes()[4:])
            with self.assertRaises(Conflict):
                self.open(root).apply(preview)
            tx.undo()
            self.assertTrue(buf.read_bytes().startswith(b"test"))
            self.assertFalse((root / "pose.efvk").exists())

    def test_proven_core_input_changes_before_manifest(self):
        core = self.base / "Core/EFMI/Helper.ini"
        core.parent.mkdir(parents=True)
        core.write_text("namespace = EFMIv1\n[CommandListUtility]\n$n = $n + 1\n")
        wrapper = WRAPPED.replace("$bound = 1", "run = CommandList\\EFMIv1\\Utility\n$bound = 1")
        (self.root / "wrapper.ini").write_text(helpers("Cell", False) + wrapper)
        self.assertTrue(render(self.root, self.preview, 86)["core_proofs"])
        before = snapshot(self.root)
        original_move = transaction.move

        def drift(src, dst, proof):
            original_move(src, dst, proof)
            if dst == self.root / "wrapper.efvk":
                core.write_text("; changed helper")

        with patch.object(transaction, "move", drift), self.assertRaises(Conflict):
            self.tx.apply(self.preview)
        self.assertEqual(snapshot(self.root), before)
        self.assertEqual(core.read_text(), "; changed helper")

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
