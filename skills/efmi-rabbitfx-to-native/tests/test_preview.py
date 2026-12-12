"""Exercise the public CLI with a small synthetic Mod and no external assets."""

import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

SCRIPT = Path(__file__).resolve().parents[1] / "scripts" / "preview.py"


class PreviewTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.home = Path(tmp.name)
        self.root = self.home / "Mods" / "Example"
        self.root.mkdir(parents=True)
        self.out = self.home / "out"

    def cli(self, *args, fail=False):
        result = subprocess.run([sys.executable, "-B", SCRIPT, self.root, *args], capture_output=True)
        self.assertEqual(result.returncode, 2 if fail else 0, result.stderr)
        if not fail:
            return json.loads(result.stdout)

    def output(self, *args):
        report = self.cli("--runtime", "85", "--output", self.out, *args)
        self.assertEqual(report, json.loads((self.out / "report.json").read_bytes()))
        self.assertFalse((self.out / "ef-vulkan.mod").exists())
        return report

    def test_selection_aliases_and_preservation(self):
        main = self.root / "main.vkini"
        text = r"""namespace = Example
[Include]
include = Parts\helper.ini
[KeyWardrobe]
key = F4
$\QAQM\Persist\Bridge_deadbeef1234\outfit = 0,1
[TextureOverrideActor]
CommandListWhich = ref CommandList\Shared\Skin
if $\QAQM\Persist\Bridge_deadbeef1234\outfit
  run = CommandListWhich
endif
drawindexed = 3,0,0
post run = CommandList\RabbitFX\CleanTextures
post drawindexed = 3,3,0
"""
        raw = text.replace("\n", "\r\n").encode("utf-8-sig")
        main.write_bytes(raw)
        (self.root / "Parts").mkdir()
        helper = self.root / "Parts" / "helper.vkini"
        helper.write_text(r"""namespace = Shared
[PoolImage]
pool_size = 2
[ResourceRabbitFXMaskDiffuse]
[CommandListSkin]
ResourceSlot = ref ResourceRabbitFXMaskDiffuse
Resource\RabbitFX\Diffuse = ref PoolImage[$index] ; keep
run = CommandList\RabbitFX\SetTextures
""", encoding="utf-8")
        (self.root / "DISABLED_x").mkdir()
        for file in ["main.ini", "Parts/helper.ini", "DISABLED_x/test.ini", ".cache.ini"]:
            (self.root / file).write_text("[CommandListHide]\nrun=CommandList\\RabbitFX\\Bad")
        report = self.output()
        self.assertEqual(report["summary"]["references"], 3)
        self.assertEqual(report["bridges"], ["bridge_deadbeef1234"])
        self.assertEqual(report["issues"], [])
        self.assertEqual(report["includes"][0]["target"], "Parts/helper.vkini")
        self.assertEqual(report["entries"], ["main.ini", "Parts/helper.ini"])
        self.assertEqual(main.read_bytes(), raw)
        expected = raw.replace(b"run = CommandList\\RabbitFX\\CleanTextures", b"material = clear-textures")
        self.assertEqual((self.out / "main.efvk").read_bytes(), expected)
        self.assertIn("material.diffuse = ref PoolImage[$index] ; keep", (self.out / "Parts/helper.efvk").read_text())
        first, last = json.loads((self.out / "draws.json").read_bytes())
        self.assertEqual(first["active"]["diffuse"], ["Parts/helper.vkini:7", "default"])
        self.assertEqual(last["active"], {})
        self.assertEqual(last["phase"], "post")
        self.assertEqual(self.output(), report)

    def test_feature_gates_and_separate_cleanup(self):
        (self.root / "a.ini").write_text(r"""[ResourceA]
[CommandListSkin]
Resource\RabbitFX\RainMap = ref ResourceA
run = CommandList\RabbitFX\SetTextures
Resource\RabbitFX\FXMap = ref ResourceA
Resource\RabbitFX\GlowMap = null
run = CommandList\RabbitFX\Run
Resource\RabbitFX\Diffuse = ref ResourceA
$\RabbitFX\h = time * 60
run = CommandList\RabbitFX\Clean
drawindexed = 3,0,0
run = CommandList\RabbitFX\CleanTextures
drawindexed = 3,0,0
run = CommandList\RabbitFX\SetTextures
run = CommandList\RabbitFX\Run
drawindexed = 3,0,0
""")
        self.assertEqual(self.cli()["summary"]["retained"], 4)
        self.assertFalse(self.out.exists())
        self.assertEqual(self.cli("--runtime", "85")["summary"]["retained"], 1)
        report = self.output("--capabilities", "base-textures,glow,cutout,rain")
        self.assertEqual(report["requires"], ["base-textures", "glow", "cutout", "rain"])
        self.assertEqual([i["reason"] for i in report["issues"]], ["rain-validation"])
        a, b, c = json.loads((self.out / "draws.json").read_bytes())
        self.assertEqual(a["active"], {"rain": ["a.ini:3"]})
        self.assertEqual(b["active"], {})
        self.assertEqual(a["pending"], b["pending"])
        self.assertEqual(c["active"], {"diffuse": ["a.ini:8"], "hue": ["a.ini:9"]})
        self.assertEqual(c["pending"], {})

    def test_null_maps_do_not_require_features(self):
        (self.root / "a.ini").write_text(r"""[CommandListSkin]
Resource\RabbitFX\GlowMap = null
Resource\RabbitFX\FXMap = null
Resource\RabbitFX\RainMap = null
run = CommandList\RabbitFX\Run
run = CommandList\RabbitFX\SetTextures
""")
        report = self.output("--capabilities", "base-textures")
        self.assertEqual(report["requires"], ["base-textures"])
        self.assertEqual(report["summary"]["mapped"], 5)

    def test_draw_inherits_wrapper_and_menu_alias_is_retained(self):
        (self.root / "a.ini").write_text(r"""[ResourceA]
[CommandListWrapper]
Resource\RabbitFX\Diffuse = ref ResourceA
run = CommandList\RabbitFX\SetTextures
run = CommandListLeaf
[CommandListLeaf]
drawindexed = 3,0,0
[KeyMenu]
key = F2
run = CommandListSelect
[CommandListSelect]
CommandListAlias = ref CommandListMenuReset
run = CommandListAlias
[CommandListMenuReset]
run = CommandList\RabbitFX\Clean
""")
        report = self.output()
        self.assertEqual([i["reason"] for i in report["issues"]], ["non-draw"])
        draw, = json.loads((self.out / "draws.json").read_bytes())
        self.assertEqual(draw["via"], ["a.ini:5"])
        self.assertEqual(draw["active"], {"diffuse": ["a.ini:3"]})

    def test_original_draw_before_post_restore(self):
        (self.root / "a.ini").write_text(r"""[ResourceFace]
[TextureOverrideFace]
if DRAW_TYPE == 4
Resource\RabbitFX\Diffuse = ref ResourceFace
run = CommandList\RabbitFX\SetTextures
endif
post run = CommandList\RabbitFX\CleanTextures
[TextureOverrideSkip]
handling = skip
Resource\RabbitFX\Diffuse = ref ResourceFace
run = CommandList\RabbitFX\SetTextures
""")
        report = self.output()
        self.assertEqual(report["summary"]["caller_candidates"], 1)
        draw, = json.loads((self.out / "draws.json").read_bytes())
        self.assertEqual(draw["kind"], "caller-candidate")
        self.assertEqual(draw["section"], "TextureOverrideFace")
        self.assertEqual(draw["active"], {"diffuse": ["a.ini:4", "default"]})

    def test_unsupported_lines_stay_intact(self):
        src = self.root / "scope.ini"
        src.write_text(r"""[CommandListSave]
ResourceSaved = ref Resource\RabbitFX\NormalMap
$h = $\RabbitFX\h
ResourceBackup = ref ps-t70
[CommandListRestore]
Resource\RabbitFX\NormalMap = ref ResourceSaved
$\RabbitFX\h = $h
$\RabbitFX\brightness = $\RabbitFX\brightness * $wave
Resource\RabbitFX\DiscardMap = null
Resource\RabbitFX\GlowMap = copy ResourceA
post run = CommandList\RabbitFX\Run
[ShaderRegexPrivate]
filter_index = 1718.2
""")
        report = self.output()
        self.assertEqual(src.read_bytes(), (self.out / "scope.efvk").read_bytes())
        self.assertEqual(report["status"], "legacy-required")
        self.assertEqual(report["entries"], [])
        self.assertEqual(report["summary"]["retained"], 8)
        self.assertEqual([i["line"] for i in report["issues"]], [2, 3, 4, 6, 7, 8, 9, 10, 11, 12, 13])
        self.assertTrue(all(i["section"] and i["capability"] and i["reason"] for i in report["issues"]))

    def test_boundaries(self):
        (self.home / "Mods" / "other.ini").write_text("[TextureOverrideA]\nrun=CommandList\\RabbitFX\\Run")
        (self.root / "a.ini").write_text("[Include]\ninclude=../other.ini\ninclude=missing.ini")
        self.assertEqual([i["reason"] for i in self.cli()["issues"]], ["include-boundary", "include-missing"])
        self.cli("--output", self.root / "bad", fail=True)
        self.assertFalse((self.root / "bad").exists())
        self.out.mkdir()
        (self.out / "unrelated").write_text("keep")
        self.cli("--output", self.out, fail=True)
        self.assertEqual((self.out / "unrelated").read_text(), "keep")


if __name__ == "__main__":
    unittest.main()
