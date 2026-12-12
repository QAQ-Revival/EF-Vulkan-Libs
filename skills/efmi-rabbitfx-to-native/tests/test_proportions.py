"""Synthetic single-package fixtures for the optional proportions renderer."""
from hashlib import sha256
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from legacy import LegacyMod
from preview import CAPABILITIES, DEFAULTS, Preview
from proportions import KERNELS, LAYOUTS, OWNERS, signature
from shape_review import fingerprint

ORIGINAL = """namespace = Proxy
[ResourceScaledConfig]
type = RWBuffer
format = R32G32B32A32_UINT
array = 16
[ResourceHeadSkeleton]
[ResourceHeadField]
type = StructuredBuffer
stride = 16
filename = grid.buf
[CommandListBindConfig]
cs-cb0 = ref vs-cb2
[CommandListConfigBegin]
x0 = $scale
run = CustomShaderConfigScale
vs-cb2 = copy ResourceScaledConfig
[CommandListHeadBegin]
if vb0->Stride == 40
run = CustomShaderHeadMorphPosed40
else
run = CustomShaderHeadMorphPosed
endif
[CustomShaderConfigScale]
cs = height.hlsl
run = CommandListBindConfig
cs-u0 = ref ResourceScaledConfig
dispatch = 1, 1, 1
cs-u0 = null
cs-cb0 = null
"""
POSED = """[CustomShaderHeadMorphPosed{suffix}]
cs = pose{suffix}.hlsl
run = CommandListBindConfig
cs-t0 = ref ResourceHeadSkeleton
cs-t2 = ref ResourceHeadField
dispatch = $groups, 1, 1
cs-t2 = null
cs-t0 = null
cs-cb0 = null
"""
ROUTE = """run = commandlist@configbegin
run = commandlist@headbegin
drawindexed = index_count, first_index, first_vertex
run = commandlist@headend
run = commandlist@configend"""


class ProportionTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.base = Path(tmp.name).resolve()
        self.root = self.base / "Mods" / "Group" / "Model"
        self.root.mkdir(parents=True)
        self.helper = self.root / "scale.ini"
        self.original = ORIGINAL + POSED.format(suffix="") + POSED.format(suffix="40")
        self.helper.write_text(self.original, encoding="utf-8-sig")
        self.caller = self.root / "draw.ini"
        self.caller.write_text("[CommandListDraw]\n" + ROUTE.replace("@", "\\Proxy\\"))
        self.grid = self.root / "grid.buf"
        self.grid.write_bytes(struct.pack("<12f", 0,0,0,2,1,1,1,2,1,1,1,0) + bytes(144))
        (self.root / "height.hlsl").write_bytes(b"scale")
        (self.root / "part.hlsli").write_bytes(b"field")
        for suffix in ("", "40"):
            (self.root / f"pose{suffix}.hlsl").write_bytes(b'#include "part.hlsli"\npose' + suffix.encode())
        # Only this synthetic fixture is allowlisted within each test. Freeze
        # the trusted call signature before introducing negative cases.
        mod = LegacyMod(self.root)
        mod.read(self.helper)
        _, trusted = signature({v[0].section.lower(): v for v in mod.rows.values()})
        self.enterContext(patch.dict(LAYOUTS, nested=(LAYOUTS["nested"][0], trusted)))
        self.enterContext(patch.dict(OWNERS, nested=sha256(ROUTE.encode()).hexdigest()))
        self.enterContext(patch.dict(KERNELS, configscale=fingerprint(b"scale"),
                                     headmorphposed=fingerprint(b"fieldpose"),
                                     headmorphposed40=fingerprint(b"fieldpose40")))

    def scan(self, version=106, caps=CAPABILITIES):
        preview = Preview(self.root, version, caps)
        return preview, preview.scan()

    def test_explicit_version_and_complete_replay(self):
        for version, caps in [(104, CAPABILITIES), (106, DEFAULTS[106])]:
            preview, report = self.scan(version, caps)
            self.assertNotIn("proportions_review", report)
            self.assertNotIn("scale.efvk", preview.files)
        preview, report = self.scan()
        self.assertEqual(report["requires"], ["base-textures", "proportions"])
        data = preview.files["scale.efvk"]
        self.assertTrue(data.startswith(b"\xef\xbb\xbf"))
        self.assertEqual(data.count(b"height = "), 1)
        self.assertEqual(data.count(b"head = "), 2)
        self.assertEqual(data.count(b"dispatch = "), 3)
        self.assertIn(b"cs-cb0->Size >= 256", data)
        self.assertIn(b"w0 == 1", data)
        self.assertIn(b"cs-u5->Size <= 163840", data)
        self.assertEqual(self.scan()[0].files, preview.files)
        active = self.root / "scale.efvk"
        active.write_bytes(data)
        (self.root / "ef-vulkan.mod").write_bytes(preview.files["ef-vulkan.mod.preview"])
        self.assertEqual(self.scan()[1]["entry_review"]["status"], "matches-preview")
        active.write_bytes(data + b"; personal edit")
        self.assert_preserved()
        self.assertTrue(active.read_bytes().endswith(b"; personal edit"))

    def assert_preserved(self):
        preview, report = self.scan()
        self.assertNotIn("scale.efvk", preview.files)
        self.assertNotIn("proportions", report["requires"])
        self.assertFalse(report["proportions_review"]["helpers"])
        self.assertTrue(report["proportions_review"]["retained"])

    def test_caller_kernel_and_alias_changes(self):
        for bad in (self.original.replace("x0 = $scale", "x0 = $other"),
                    self.original.replace("dispatch = $groups", "dispatch = 2", 1),
                    self.original.replace("cs-t0 = ref", "cs-t0 = copy", 1),
                    self.original + "[CommandListExtra]\nrun = CustomShaderHeadMorphPosed\n",
                    self.original + "[CommandListExtra]\npost CommandListBindConfig = ref CommandListOther\n",
                    self.original + "[CommandListExtra]\nResourceAlias = ref ResourceScaledConfig\n",
                    self.original + "[ResourceEFVKInput]\n"):
            self.helper.write_text(bad)
            self.assert_preserved()
        self.helper.write_text(self.original)
        original = self.caller.read_bytes()
        for caller in [original.replace(b"drawindexed", b"post drawindexed"),
                       original.replace(b"CommandListDraw", b"Present")]:
            self.caller.write_bytes(caller)
            self.assert_preserved()
        self.caller.write_bytes(original)
        (self.root / "part.hlsli").write_bytes(b"changed field evaluation")
        self.assert_preserved()

    def test_dependencies_rechecked_before_publish(self):
        preview, report = self.scan()
        self.assertEqual(len(report["proportions_review"]["inputs"]), 5)
        for file in (self.grid, self.root / "part.hlsli"):
            raw = file.read_bytes()
            file.write_bytes(raw[:-1] + b"x")
            with self.assertRaises(ValueError):
                preview.write(self.base / "out")
            file.write_bytes(raw)
        self.grid.write_bytes(bytes(192))
        self.assert_preserved()


if __name__ == "__main__":
    unittest.main()
