"""Read-only coverage checks with synthetic scripts and no texture assets."""

from pathlib import Path
import tempfile
import unittest

from test_material_state import helpers
from preview import CAPABILITIES, DEFAULTS, Preview


class EntryReviewTests(unittest.TestCase):
    def test_split_manifests_preserve_order_without_following_other_folders(self):
        from entry_review import declared
        raw = (b"version=1\nrequires=base-textures,entry-parts\n"
               b"entry=screen.ini\npart=layers/z.efpart\npart=layers/a.efpart\n")
        parts = []
        self.assertEqual(declared(raw, parts)[2], [])
        self.assertEqual([p["file"] for p in parts], ["layers/z.efpart", "layers/a.efpart"])
        self.assertIn("missing-entry-parts", declared(raw.replace(b",entry-parts", b""))[2])
        for extra in (b"part=layers/A.efpart\n", b"part=../other.efpart\n", b"part=old.ini\n"):
            self.assertTrue(declared(raw + extra)[2])

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.manifest = self.root / "ef-vulkan.mod"

    def test_equal_files_do_not_imply_complete_manifest(self):
        (self.root / "body.ini").write_text("namespace = Old\n[CommandListUnused]\n")
        (self.root / "body.vkini").write_text(r"""namespace = Outfit
[ResourceRain]
[CommandListBody]
Resource\RabbitFX\RainMap = ref ResourceRain
run = CommandList\RabbitFX\SetTextures
""")
        (self.root / "face").mkdir()
        (self.root / "face/trim.ini").write_text("[CommandListTrim]\nrun = CommandList\\RabbitFX\\Clean\n")
        mod = Preview(self.root, 88, CAPABILITIES)
        self.assertEqual(mod.scan()["entry_review"]["status"], "no-manifest")
        for path in ("body.efvk", "face/trim.efvk"):
            (self.root / path).write_bytes(mod.files[path])
        self.manifest.write_text("version=1\nrequires=base-textures\nentry=BODY.ini\n")
        report = Preview(self.root, 88, CAPABILITIES).scan()
        self.assertEqual(sum(bool(s.get("matches_native")) for s in report["sources"]), 2)
        diff = report["entry_review"]
        self.assertEqual(diff["status"], "differs")
        self.assertEqual(diff["listed_byte_matches"], 1)
        self.assertEqual(diff["unlisted"], ["face/trim.ini"])
        self.assertEqual(diff["unused_native"], ["face/trim.efvk"])
        self.assertEqual(diff["missing_requires"], ["rain"])
        self.manifest.write_text("version=1\nrequires=rain,base-textures\nentry=face\\trim.ini\nentry=./Body.ini\n")
        self.assertEqual(Preview(self.root, 88, CAPABILITIES).scan()["entry_review"]["status"], "matches-preview")
        (self.root / "body.efvk").write_text("; customised\n")
        self.assertEqual(Preview(self.root, 88, CAPABILITIES).scan()["entry_review"]["different_bytes"], ["body.ini"])
        self.assertEqual((self.root / "body.efvk").read_text(), "; customised\n")

    def test_invalid_or_missing_entries_do_not_get_followed(self):
        self.manifest.write_text("version=1\nrequires=base-textures\nentry=missing.ini\n"
                                 "entry=./Missing.ini\nentry=../elsewhere.ini\n")
        diff = Preview(self.root, 88, CAPABILITIES).scan()["entry_review"]
        self.assertEqual(diff["declaration_errors"], ["duplicate-entry", "invalid-entry"])
        self.assertEqual(diff["missing_or_excluded"], ["missing.ini"])
        self.assertEqual(diff["listed_byte_matches"], 0)

    def test_conditional_discard_is_not_fx_or_scope_restore(self):
        (self.root / "coat.ini").write_text(helpers("Layer", True) + r"""[ResourceCoatCutout]
[CommandListClothes]
run = CommandListLayerIn
if $style
Resource\RabbitFX\DiscardMap = ref ResourceCoatCutout
endif
run = CommandList\RabbitFX\SetTextures
Resource\RabbitFX\FXMap = null
run = CommandList\RabbitFX\Run
drawindexed = 3,0,0
run = CommandListLayerOut
drawindexed = 3,3,0
""")
        default = Preview(self.root, 88, DEFAULTS[88]).scan()
        self.assertFalse(default["discard_inputs"][0]["mapped"])
        report = Preview(self.root, 88, CAPABILITIES).scan()
        self.assertEqual(report["summary"]["operations"]["discard"], 2)
        source, = report["discard_inputs"]
        self.assertTrue(source["mapped"])
        self.assertEqual(source["candidate_draw_sites"], 1)
        self.assertEqual(source["value"], "ref ResourceCoatCutout")
        self.assertIn("discard", report["requires"])
        self.assertNotIn("cutout", report["requires"])
