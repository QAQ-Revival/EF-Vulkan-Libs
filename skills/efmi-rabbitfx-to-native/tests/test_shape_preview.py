"""Isolated opt-in conversion checks; no game data is required."""
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE / "scripts"))
from preview import CAPABILITIES, DEFAULTS, Preview
from shape_review import fingerprint

SYNTHETIC = b"fixture position-delta stub; no executable shader\n"


def make(root):
    root.mkdir(parents=True, exist_ok=True)
    (root / "BodyAdjustShapeKey.hlsl").write_bytes(SYNTHETIC)
    code = r"""namespace = Sample
[Constants]
global $a = 0.5
global $b = -0.25
global $done = 0
global $clean = 0
[Present]
if time > 1
$b = 0
endif
if time >= 1
    cs-u5 = copy ResourceBase
    run = CustomShaderA ; first
    run = CustomShaderB ; second
    ResourceBefore = copy cs-u5
    clear = cs-u5
    ResourceAfter = copy cs-u5
    cs-u5 = null
    if x88 == 0 && @cs-t50 == 0 && @cs-t51 == 0
        $clean = 1
    endif
    $done = $done + 1
endif
[TextureOverrideProbe]
hash = 55667788
match_index_count = 3
handling = skip
vb0 = ref ResourceOut
vb1 = ref ResourceBefore
vb2 = ref ResourceAfter
draw = from_caller
[ResourceOut]
[ResourceBefore]
[ResourceAfter]
"""
    for name, origin in (("Base", 10), ("A", 22), ("B", -6)):
        code += f"[Resource{name}]\ntype=StructuredBuffer\nstride=16\nfilename={name}.buf\n"
        (root / (name + ".buf")).write_bytes(b"".join(
            struct.pack("<fffI", origin + i, 2 * origin, -origin, 0xFF812345 + i) for i in range(65)))
    for key in ("A", "B"):
        code += f"""[CustomShader{key}]
cs = BodyAdjustShapeKey.hlsl
cs-t50 = copy ResourceBase
cs-t51 = copy Resource{key}
x88 = $\\Sample\\{key.lower()}
dispatch = 2, 1, 1
ResourceOut = copy cs-u5
x88 = 0
cs-t50 = null
cs-t51 = null
"""
    return code


def scan(root, text, capabilities=CAPABILITIES):
    (root / "main.ini").write_bytes(text.replace("\n", "\r\n").encode("utf-8-sig"))
    candidate = Preview(root, 104, capabilities)
    # Only the synthetic fixture is allowlisted here. The real Mod audit uses
    # the unmodified production signature from shape_review.py.
    with patch("shape_review.POSITION_SHA", fingerprint(SYNTHETIC)):
        report = candidate.scan()
    return candidate, report


class ShapeTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name) / "Package"
        self.text = make(self.root)

    def test_opt_in_and_order(self):
        old, report = scan(self.root, self.text, DEFAULTS[104])
        self.assertFalse(report["shape_review"]["enabled"])
        self.assertNotIn("shape-keys", report["requires"])
        self.assertNotIn("main.efvk", old.files)
        result, report = scan(self.root, self.text)
        self.assertEqual(report["requires"], ["base-textures", "shape-keys"])
        group, = report["shape_review"]["groups"]
        self.assertEqual(group["shape"], r"shape = ResourceOut, ResourceBase, ResourceA, $\Sample\a, ResourceB, $\Sample\b")
        self.assertTrue(group["writable_copy"])
        actual = result.files["main.efvk"]
        self.assertTrue(actual.startswith(b'\xef\xbb\xbf'))
        self.assertNotIn(b"BodyAdjustShapeKey.hlsl", actual)
        self.assertIn(b"cs-u5 = copy ResourceOut\r\n", actual)
        self.assertIn(b"ResourceBefore = copy cs-u5", actual)
        self.assertIn(b"clear = cs-u5", actual)
        self.assertIn(b"if time >= 1", actual)
        self.assertEqual(len(actual.splitlines()), len(self.text.splitlines()))
        result2, _ = scan(self.root, self.text)
        self.assertEqual(result.files, result2.files)

    def test_overwrite_and_input_drift(self):
        script = self.text.replace("ResourceBefore = copy cs-u5", "cs-u5 = null")
        result, report = scan(self.root, script)
        self.assertFalse(report["shape_review"]["groups"][0]["writable_copy"])
        self.assertNotIn(b"cs-u5 = copy ResourceOut", result.files["main.efvk"])
        (self.root / "B.buf").write_bytes(b"short")
        with self.assertRaises(ValueError):
            result.write(self.root.parent / "output")
        _, report = scan(self.root, self.text)
        self.assertEqual(report["shape_review"]["removed"], 0)

    def test_unproved_group_is_not_partially_applied(self):
        for script in [
                self.text.replace("run = CustomShaderB", "if $a\nrun = CustomShaderB\nendif"),
                self.text.replace("run = CustomShaderB", "run = CommandListFilter\nrun = CustomShaderB"),
                self.text.replace("dispatch = 2", "dispatch = 1", 1),
                self.text.replace(r"x88 = $\Sample\b", "x88 = x88 + time"),
                self.text.replace("cs-t51 = copy ResourceB", "cs-t51 = ref ResourceB"),
                self.text.replace("stride=16", "stride=40", 1),
                self.text.replace("vb0 = ref ResourceOut", "ResourceAlias = ref ResourceOut"),
                self.text + "[CommandListAlso]\nrun = CustomShaderB\n",
                self.text.replace("x88 = 0", "post x88 = 0", 1)]:
            with self.subTest(index=next(i for i,(a,b) in enumerate(zip(self.text+'X', script)) if a != b)):
                candidate, report = scan(self.root, script)
                self.assertEqual(report["status"], "legacy-required")
                self.assertEqual(report["shape_review"]["removed"], 0)
                self.assertNotIn("shape-keys", report["requires"])
                self.assertNotIn("main.efvk", candidate.files)
                self.assertTrue(all(i["file"] and i["section"] and i["line"] for i in report["issues"]))

    def test_installed_preview_is_recognised_but_user_edits_are_preserved(self):
        first, _ = scan(self.root, self.text)
        active = self.root / "main.efvk"
        active.write_bytes(first.files["main.efvk"])
        (self.root / "ef-vulkan.mod").write_bytes(first.files["ef-vulkan.mod.preview"])
        repeat, report = scan(self.root, self.text)
        self.assertEqual(report["entry_review"]["status"], "matches-preview")
        self.assertEqual(report["shape_review"]["removed"], 2)
        self.assertEqual(repeat.files["main.efvk"], active.read_bytes())
        edited = active.read_bytes() + b"; preserve this edit\n"
        active.write_bytes(edited)
        _, report = scan(self.root, self.text)
        self.assertFalse(report["shape_review"]["groups"])
        self.assertEqual(active.read_bytes(), edited)

    def test_changed_shader_and_handwritten_native(self):
        shader = self.root / "BodyAdjustShapeKey.hlsl"
        shader.write_bytes(SYNTHETIC + b"changed")
        _, report = scan(self.root, self.text)
        self.assertEqual(report["shape_review"]["retained"], 2)
        shader.write_bytes(SYNTHETIC)
        (self.root / "main.efvk").write_text("; custom\n")
        _, report = scan(self.root, self.text)
        self.assertFalse(report["shape_review"]["groups"])
        self.assertEqual((self.root / "main.efvk").read_text(), "; custom\n")


if __name__ == "__main__":
    unittest.main()
