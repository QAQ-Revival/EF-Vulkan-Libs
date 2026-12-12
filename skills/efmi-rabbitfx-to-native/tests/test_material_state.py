"""Material state, conservative pairing and isolated preview refresh."""

import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from preview import DEFAULTS, Preview


def helpers(label, full):
    """Two arbitrary helper names and a game binding outside the snapshot."""
    textures = [f"ps-t{n}" for n in (60, 61, 70, 71, 72, 73, 74)]
    numbers = ["x172", "y172", "x217", "y217", "z217", "w217"]
    if full:
        textures += [f"Resource\\RabbitFX\\{k}" for k in (
            "Diffuse", "NormalMap", "LightMap", "RainMap", "DiscardMap", "GlowMap", "FXMap")]
        numbers += [f"$\\RabbitFX\\{k}" for k in ("h", "s", "v", "interpolate", "brightness")]
    save = [f"[CommandList{label}In]", f"Resource{label}Low = ref ps-t1"]
    restore = [f"[CommandList{label}Out]", f"ps-t1 = ref Resource{label}Low"]
    for i, src in enumerate(textures):
        name = f"Resource{label}{i}"
        save.append(f"{name} = ref {src}")
        restore.extend([f"{src} = ref {name}", f"{name} = null"])
    for i, src in enumerate(numbers):
        name = "$" + f"{label}{i}"
        save.append(f"{name} = {src}")
        restore.append(f"{src} = {name}")
    return "\n".join(save + restore) + "\n"


class StateTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name) / "Example"
        self.root.mkdir()
        self.src = self.root / "example.ini"
        self.out = self.root.parent / "out"

    def scan(self, runtime=86):
        preview = Preview(self.root, runtime, DEFAULTS[runtime])
        report = preview.scan()
        return preview, report

    def test_nested_full_and_active_only(self):
        self.src.write_text(helpers("Outer", True) + helpers("Inner", False) + r"""[ResourceA]
[ResourceB]
[CommandListBody]
Resource\RabbitFX\Diffuse = ref ResourceA
run = CommandList\RabbitFX\SetTextures
Resource\RabbitFX\GlowMap = ref ResourceA
run = CommandListOuterIn
run = CommandListInnerIn
Resource\RabbitFX\Diffuse = ref ResourceB
run = CommandList\RabbitFX\SetTextures
Resource\RabbitFX\GlowMap = ref ResourceB
run = CommandListInnerOut
drawindexed = 3,0,0
run = CommandListOuterOut
drawindexed = 3,3,0
""")
        preview, report = self.scan()
        self.assertEqual(report["issues"], [])
        self.assertEqual([s["fields"] for s in report["scopes"]], [25, 13])
        body = preview.files["example.efvk"].decode().splitlines()
        self.assertIn("ResourceInnerLow = ref ps-t1", body)
        self.assertIn("ps-t1 = ref ResourceOuterLow", body)
        self.assertIn("material = restore-active", body)
        self.assertIn("material = save", body)
        self.assertFalse(any("ps-t60" in row or "\\RabbitFX\\" in row for row in body))
        first, last = json.loads(preview.files["draws.json"])
        self.assertEqual(first["active"], last["active"])
        for draw, name in ((first, "ResourceB"), (last, "ResourceA")):
            index = int(draw["pending"]["glow"][0].split(":")[-1]) - 1
            self.assertEqual(body[index], "material.glow = ref " + name)

    def test_reject_escaping_partial_and_unbalanced_snapshots(self):
        script = helpers("Cell", False) + "[CommandListBody]\nrun = CommandListCellIn\nrun = CommandListCellOut\n"
        cases = [script + "ps-t2 = ref ResourceCell0\n",
                 script.replace("ref ps-t60", "copy ps-t60"),
                 script.replace("run = CommandListCellOut", "if $a\nrun = CommandListCellOut\nendif"),
                 script + "CommandListExtra = ref CommandListCellIn\n",
                 script + "run = CommandListCellIn\n"]
        for source in cases:
            with self.subTest(last=source.splitlines()[-1]):
                self.src.write_text(source)
                preview, report = self.scan()
                self.assertEqual(report["scopes"], [])
                self.assertGreater(report["summary"]["blocked"], 0)
                self.assertNotIn("example.efvk", preview.files)

    def test_pending_reads_and_unsupported_discard(self):
        self.src.write_text(r"""[CommandListCheck]
Resource\RabbitFX\Diffuse = ref ps-t2
ResourceCopy = ref Resource\RabbitFX\Diffuse
$\RabbitFX\brightness = time
$\RabbitFX\brightness = $\RabbitFX\brightness*(1+$pulse)
Resource\RabbitFX\DiscardMap = null
Resource\RabbitFX\DiscardMap = ref ResourceCopy
ResourceOther = copy Resource\RabbitFX\NormalMap
drawindexed = 3,0,0
""")
        preview, report = self.scan()
        self.assertEqual([i["line"] for i in report["issues"]], [7, 8])
        self.assertEqual(report["requires"], ["base-textures", "glow", "material-state"])
        body = preview.files["example.efvk"].decode().splitlines()
        self.assertEqual(body[2], "ResourceCopy = ref material.diffuse")
        self.assertEqual(body[4], "material.intensity = material.intensity*(1+$pulse)")
        self.assertEqual(body[5], "material.discard = null")
        self.assertEqual(body[6:8], self.src.read_text().splitlines()[6:8])
        legacy, _ = self.scan(85)
        self.assertNotIn(b"ref material.", legacy.files["example.efvk"])

    def test_refresh_rechecks_both_sides(self):
        source = "[CommandListPaint]\nResource\\RabbitFX\\Diffuse = ref ps-t1\n"
        self.src.write_text(source)
        self.src.with_suffix(".efvk").write_text("handwritten")
        (self.root / "ef-vulkan.mod").write_text("version = 1")
        preview, report = self.scan(85)
        self.assertFalse(report["sources"][0]["matches_native"])
        preview.write(self.out)
        self.src.write_text(source.replace("ps-t1", "ps-t2"))
        with self.assertRaises(ValueError):
            preview.write(self.out)
        fresh, _ = self.scan()
        fresh.write(self.out)
        dest = self.out / "example.efvk"
        self.assertIn("ps-t2", dest.read_text())
        self.assertEqual(self.src.with_suffix(".efvk").read_text(), "handwritten")
        self.assertFalse((self.out / "ef-vulkan.mod").exists())
        dest.write_text("handwritten")
        with self.assertRaises(ValueError):
            fresh.write(self.out)
        self.assertEqual(dest.read_text(), "handwritten")

    def test_removed_entry_and_new_active_manifest(self):
        folder = self.root / "sibling"
        folder.mkdir()
        child = folder / "helper.ini"
        child.write_text("[CommandListHelper]\nrun = CommandList\\RabbitFX\\Clean")
        preview, _ = self.scan()
        preview.write(self.out)
        child.unlink()
        fresh, _ = self.scan()
        fresh.write(self.out)
        fresh.write(self.out)
        self.assertFalse((self.out / "sibling/helper.efvk").exists())
        (self.out / "ef-vulkan.mod").write_text("active")
        with self.assertRaises(ValueError):
            fresh.write(self.out)
        self.assertEqual((self.out / "ef-vulkan.mod").read_text(), "active")
