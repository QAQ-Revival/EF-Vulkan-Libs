"""Guarded wrapper proofs, pre/post stability and complete reset patterns."""

import json
from pathlib import Path
import tempfile
import unittest

from test_material_state import Preview, DEFAULTS, helpers

WRAPPED = """[Constants]
global $bound = 0
[CommandListEnter]
run = CommandListCellIn
$bound = 1
[CommandListLeave]
if $bound
run = CommandListCellOut
$bound = 0
endif
[CommandListCaller]
run = CommandListEnter
drawindexed = 3,0,0
run = CommandListLeave
"""

GUARDED = """[Constants]
global $bound = 0
global $entered = 0
[CommandListTake]
if $selected
run = CommandListCellIn
$bound = 1
endif
[CommandListOpen]
if !$entered && $enabled
$entered = 1
run = CommandListTake
if $early
run = CommandListClose
endif
endif
[CommandListClose]
if $entered
if $bound
run = CommandListCellOut
$bound = 0
endif
$entered = 0
endif
[CommandListFinish]
run = CommandListClose
[TextureOverrideFace]
if $other
post $unrelated = 1
elif $mode > 0
run = CommandListOpen
post run = CommandListFinish
endif
"""


class FlowTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.base = Path(temp.name)
        self.root = self.base / "Mods" / "Group" / "Package"
        self.root.mkdir(parents=True)

    def scan(self, source, data=None):
        (self.root / "entry.ini").write_text((data or helpers("Cell", False)) + source)
        self.mod = Preview(self.root, 86, DEFAULTS[86])
        return self.mod.scan()

    def test_clear_requires_every_default(self):
        resets = [r"run = CommandList\RabbitFX\Clean", r"run = CommandList\RabbitFX\CleanTextures"]
        resets += [f"Resource\\RabbitFX\\{k} = null" for k in
                   ("Diffuse", "LightMap", "NormalMap", "RainMap", "DiscardMap", "FXMap", "GlowMap")]
        resets += [f"$\\RabbitFX\\{k} = {bit}" for k, bit in
                   (("h", 0), ("s", 0), ("v", 0), ("brightness", 1), ("interpolate", 1))]
        source = r"""[CommandListDraw]
Resource\RabbitFX\Diffuse = ref ps-t1
run = CommandList\RabbitFX\SetTextures
Resource\RabbitFX\GlowMap = ref ps-t2
run = CommandListCellIn
drawindexed = 3,0,0
run = CommandListCellOut
drawindexed = 3,3,0
"""
        body = helpers("Cell", True).replace("[CommandListCellOut]", "\n".join(resets + ["[CommandListCellOut]"]))
        self.assertEqual(self.scan(source, body)["summary"]["blocked"], 0)
        self.assertIn(b"material = clear", self.mod.files["entry.efvk"])
        a, b = json.loads(self.mod.files["draws.json"])
        self.assertFalse(a["active"] or a["pending"])
        self.assertIn("diffuse", b["active"])
        self.assertIn("glow", b["pending"])
        for bad in [body.replace("brightness = 1", "brightness = 4"),
                    body.replace(resets[1], "run = CommandListUnresolved")]:
            self.assertFalse(self.scan(source, bad)["scopes"])

    def test_local_wrapper_is_closed_and_private(self):
        self.assertEqual(self.scan(WRAPPED)["summary"]["scope_pairs"], 1)
        for bad in [WRAPPED + "CommandListOther = ref CommandListEnter\n",
                    WRAPPED + "[KeyA]\nrun = CommandListEnter\n",
                    WRAPPED.replace("drawindexed = 3,0,0", "run = CommandListUnknown"),
                    WRAPPED.replace("drawindexed = 3,0,0", "$bound = 0"),
                    WRAPPED.replace("run = CommandListLeave", "if $branch\nrun = CommandListLeave\nendif"),
                    WRAPPED.replace("if $bound", "if $other"),
                    WRAPPED.replace("global $bound = 0", "global persist $bound = 0")]:
            with self.subTest(source=bad):
                self.assertFalse(self.scan(bad)["scopes"])

    def test_guarded_pre_post(self):
        scope, = self.scan(GUARDED)["scopes"]
        self.assertTrue(scope["wrappers"][0]["post"])
        for bad in [GUARDED.replace("if $selected", "$mode = 0\nif $selected"),
                    GUARDED.replace("post run = CommandListFinish", "endif\nif $mode > 0\npost run = CommandListFinish"),
                    GUARDED.replace("elif $mode > 0", "elif time > 0"),
                    GUARDED.replace("$bound = 1", "$bound = 0"),
                    GUARDED.replace("$entered = 0\nendif", "$entered = 1\nendif")]:
            with self.subTest(source=bad):
                self.assertFalse(self.scan(bad)["scopes"])

    def test_verify_real_scalar_core_and_detect_drift(self):
        source = WRAPPED.replace("$bound = 1", "run = CommandList\\EFMIv1\\Utility\n$bound = 1")
        self.assertFalse(self.scan(source)["scopes"])
        helper = self.base / "Core/EFMI/Helper.ini"
        helper.parent.mkdir(parents=True)
        header = "namespace = EFMIv1\n[CommandListUtility]\n"
        helper.write_text(header + "$n = $n + 1\n")
        self.assertTrue(self.scan(source)["core_proofs"])
        self.assertIn(b"material = save-active", self.mod.files["entry.efvk"])
        helper.write_text(header + "run = CommandListUnknown\n")
        with self.assertRaises(ValueError):
            self.mod.write(self.base / "out")
        self.assertFalse(self.scan(source)["scopes"])
