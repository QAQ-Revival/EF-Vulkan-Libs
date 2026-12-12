"""Active-state previews require a material context, even for familiar slots."""

import json
from pathlib import Path
import tempfile
import unittest

from test_material_state import Preview, DEFAULTS
from preview import CAPABILITIES


OVERLAY = r"""[ResourceTint]
[ResourceGlow]
[CommandListApply]
if $use
ResourceOld = ref ps-t70
ps-t70 = ref ResourceTint
$bound = 1
endif
if $use_effects
run = CommandListGlow
endif
[CommandListGlow]
ResourceOldGlow = ref ps-t60
$enabled = x172
$hue = x217
$sat = y217
$val = z217
$amount = w217
$\RabbitFX\h = x217*360
$\RabbitFX\s = y217*100
$\RabbitFX\v = z217*100
Resource\RabbitFX\GlowMap = ref ResourceGlow
$\RabbitFX\brightness = $target
run = CommandList\RabbitFX\Run
$lit = 1
[CommandListRestore]
if $bound
ps-t70 = ref ResourceOld
ResourceOld = null
endif
if $lit
ps-t60 = ref ResourceOldGlow
ResourceOldGlow = null
x172 = $enabled
x217 = $hue
y217 = $sat
z217 = $val
w217 = $amount
endif
"""


class ActiveTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)

    def convert(self, text, caps=CAPABILITIES, version=88):
        (self.root / "main.ini").write_text(text)
        self.mod = Preview(self.root, version, caps)
        report = self.mod.scan()
        native = self.mod.files.get("main.efvk", b"").decode()
        return report, native

    def test_pass_preserves_boolean_and_distinct_pending_maps(self):
        source = r"""[ResourceMask]
[CommandListBody]
if (ps == $\RabbitFX\RabbitFXMain || PS == $\RabbitFX\RabbitFXShadow) && DRAW_TYPE == 4
Resource\RabbitFX\DiscardMap = ref ResourceMask
Resource\RabbitFX\FXMap = ref ResourceMask
run = CommandList\RabbitFX\SetTextures
drawindexed = 3,0,0
endif
"""
        report, native = self.convert(source)
        self.assertIn("if (material.main || material.shadow) && DRAW_TYPE == 4", native)
        self.assertIn("material.discard = ref ResourceMask", native)
        self.assertIn("material.cutout = ref ResourceMask", native)
        self.assertEqual([i["reason"] for i in report["issues"]], ["discard-validation"])
        draw, = json.loads(self.mod.files["draws.json"])
        self.assertIn("discard", draw["active"])
        self.assertIn("cutout", draw["pending"])
        report, native = self.convert(source, DEFAULTS[88])
        self.assertIn("missing-discard", [i["reason"] for i in report["issues"]])
        self.assertIn(r"Resource\RabbitFX\DiscardMap = ref ResourceMask", native)
        self.assertNotIn("material.main", self.convert(source, DEFAULTS[86], 86)[1])
        self.assertIn("discard-source", [i["reason"] for i in self.convert(
            source.replace("[ResourceMask]", "[ResourceMask]\ntype = Buffer"))[0]["issues"]])

    def test_active_write_preserves_pending_and_enable(self):
        text = r"""[ResourceA]
[ResourceB]
[CommandListBody]
Resource\RabbitFX\Diffuse = ref ResourceA
if (ps == $\RabbitFX\RabbitFXMain || ps == $\RabbitFX\RabbitFXShadow) && DRAW_TYPE == 4
ps-t70 = ref ResourceB
y172 = 1
x172 = 1
x217 = (time*.08)%1
w217 = $strength
y172 = 0
drawindexed = 3,0,0
endif
"""
        report, native = self.convert(text)
        self.assertFalse(report["summary"]["blocked"])
        self.assertIn("material.active.hue_turns = (time*.08)%1", native)
        self.assertIn("material.active.textures_enabled = 0", native)
        self.assertNotIn("material = textures", native)
        draw, = json.loads(self.mod.files["draws.json"])
        self.assertEqual(draw["pending"]["diffuse"], ["main.ini:4"])
        self.assertEqual(draw["active"]["diffuse"], ["main.ini:6"])
        self.assertEqual(draw["active"]["textures_enabled"], ["main.ini:11"])

    def test_discard_null_remains_compatible_and_reads_are_opt_in(self):
        source = r"""[CommandListCheck]
Resource\RabbitFX\DiscardMap = null
ResourceSaved = ref Resource\RabbitFX\DiscardMap
"""
        old, legacy = self.convert(source, DEFAULTS[86], 86)
        self.assertEqual(old["requires"], ["base-textures", "material-state"])
        self.assertIn("material.discard = null", legacy)
        self.assertIn(r"ResourceSaved = ref Resource\RabbitFX\DiscardMap", legacy)
        report, native = self.convert(source)
        self.assertIn("ResourceSaved = ref material.discard", native)
        self.assertIn("discard", report["requires"])

    def test_overlay_roundtrip_retains_units_and_private_storage(self):
        report, native = self.convert(OVERLAY)
        self.assertEqual(report["summary"]["blocked"], 0)
        self.assertIn("material.hue = material.active.hue_turns*360", native)
        self.assertIn("material.value = material.active.value_offset*100", native)
        self.assertIn("ResourceOld = ref material.active.diffuse", native)
        self.assertIn("material.active.glow = ref ResourceOldGlow", native)
        self.assertIn("material.active.intensity = $amount", native)
        for bad in (OVERLAY.replace("if $bound", "if $other"),
                    OVERLAY + "ps-t2 = ref ResourceOld\n",
                    OVERLAY.replace("ps-t70 = ref ResourceTint", "ps-t70 = copy ResourceTint"),
                    OVERLAY.replace("x217*360", "x217*100")):
            report, native = self.convert(bad)
            self.assertGreater(report["summary"]["blocked"], 0)
            self.assertNotIn("material.active.diffuse = ref ResourceTint", native)

    def test_unrelated_game_bindings_and_dynamic_conditions_stay_legacy(self):
        for section, body in [
            ("CommandListUnknown", "ps-t70 = ref ResourceGame\nx172 = 1"),
            ("CustomShaderOwn", "ps-t60 = ref ResourceGame\nw217 = $factor"),
            ("CommandListUnknown", "ResourceTmp = ref ps-t70\nps-t70 = ref ResourceTmp"),
            ("CommandListUnknown", "if ps == $\\RabbitFX\\RabbitFXMain + 1\nps-t70 = ref ResourceGame\nendif"),
            ("CommandListUnknown", "if ps == $\\RabbitFX\\RabbitFXMainShadow\nendif"),
            ("Present", "if ps == $\\RabbitFX\\RabbitFXMain\nendif"),
        ]:
            source = f"[ResourceGame]\n[{section}]\n{body}\n"
            report, native = self.convert(source)
            self.assertGreater(report["summary"]["blocked"], 0)
            self.assertNotIn("material.", native)
