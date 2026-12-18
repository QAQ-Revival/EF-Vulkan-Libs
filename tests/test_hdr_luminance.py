"""Synthetic rows in the format written by the runtime's luminance capture."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from hdr import luminance

SCENE = "i1/80x40/26/0/0/0"
MAPPED = "i2/80x40/28/0/0/0"
SWAP = "swap9/80x40/28"


def row(seq, image, top, luma, channel=None, extra="", frame=8):
    return (f"hunt luminance frame={frame} recording=5 pass=2 seq={seq} slot=pst1.2 image={image} "
            f"texels=3200 lumaBelow=0 lumaAbove=0 channelBelow=0 channelAbove=0 negative=0 nonfinite=0 "
            f"top={top} luma={luma} channel={channel or luma}{extra}\n")


def capture(*rows):
    draws = [f"hunt draw seq=1 kind=direct target0={MAPPED} pst1.2={SCENE}\n",
             f"hunt draw seq=2 kind=direct target0={SWAP} pst0.1={MAPPED}\n"]
    return ["hunt begin frame=8 matches=2 records=2 dropped=0\n", *draws, "hunt end frame=8\n", *rows]


class Histograms(unittest.TestCase):
    def test_expands_the_compact_form(self):
        counts = luminance.histogram("20:5,0,7")
        self.assertEqual((counts[20], counts[21], counts[22], sum(counts)), (5, 0, 7, 12))
        self.assertEqual(sum(luminance.histogram("-")), 0)
        for broken in ("47:1,1", "-1:1", "3:1,-2", "x"):
            with self.assertRaises(ValueError):
                luminance.histogram(broken)

    def test_quantiles_use_the_upper_bucket_edge(self):
        counts = luminance.histogram("22:50,0,49,1")
        self.assertEqual(luminance.stop(counts, 0, 0, 0.5), -0.5)
        self.assertEqual(luminance.stop(counts, 0, 0, 0.99), 0.5)
        self.assertEqual(luminance.stop(counts, 0, 0, 0.999), 1.0)
        self.assertEqual(luminance.stop(counts, 100, 0, 0.5), float("-inf"))
        self.assertEqual(luminance.stop(counts, 0, 900, 0.5), float("inf"))
        self.assertIsNone(luminance.stop([0] * 48, 0, 0, 0.5))


class Rows(unittest.TestCase):
    def test_extended_values_need_a_float_format_and_counts(self):
        scene, = luminance.parse([row(1, SCENE, 37.5, "20:3000,0,0,0,150,50")])[8]
        self.assertTrue(scene["extended"])
        self.assertEqual(scene["aboveUnity"], 200)
        self.assertAlmostEqual(scene["share"], 0.0625)
        mapped, = luminance.parse([row(2, MAPPED, 1, "20:3200")])[8]
        self.assertFalse(mapped["extended"])
        dim, = luminance.parse([row(1, SCENE, 0.8, "20:3200")])[8]
        self.assertFalse(dim["extended"])

    def test_a_new_launch_discards_earlier_rows(self):
        frames = luminance.parse([row(1, SCENE, 2, "24:3200"), "EF-Vulkan-Libs ready 0.1.0.211 abc\n",
                                  row(1, SCENE, 3, "24:3200", frame=9)])
        self.assertEqual(list(frames), [9])

    def test_incomplete_and_malformed_rows_are_dropped(self):
        whole = row(1, SCENE, 2, "24:3200")
        self.assertEqual(luminance.parse([whole[:-1], whole.replace("top=2", "top=bright"),
                                          whole.replace("luma=24:3200", "luma=47:1,1")]), {})

    def test_skips_are_counted_by_reason(self):
        skipped = "hunt luminance frame=8 recording=5 pass=2 seq=1 slot=pst1.2 image=" + SCENE + " skipped=bindings\n"
        frame = luminance.report(capture(skipped, skipped.replace("seq=1", "seq=2")))["8"]
        self.assertEqual(frame["skipped"], {"bindings": 2})
        self.assertEqual(frame["pairs"], [])


class Pairs(unittest.TestCase):
    def test_a_pass_that_confines_an_extended_input(self):
        result = luminance.report(capture(row(1, SCENE, 37.5, "20:3000,0,0,0,150,50"),
                                          row(2, MAPPED, 1, "20:3200")))
        pair, = result["8"]["pairs"]
        self.assertEqual((pair["consumer"], pair["readBy"], pair["verdict"]), (1, 2, "confines-to-unity"))
        self.assertEqual((pair["input"], pair["output"]), (SCENE, MAPPED))
        self.assertIn("confines-to-unity", luminance.text(result))

    def test_other_outcomes(self):
        kept = "i2/80x40/10/0/0/0"
        lines = capture(row(1, SCENE, 37.5, "20:3000,0,0,0,150,50"), row(2, kept, 12, "20:3000,0,0,0,200"))
        lines[1] = lines[1].replace(MAPPED, kept)
        self.assertEqual(luminance.report(lines)["8"]["pairs"][0]["verdict"], "keeps-extended-range")
        dim = capture(row(1, SCENE, 0.9, "20:3200"), row(2, MAPPED, 0.9, "20:3200"))
        self.assertEqual(luminance.report(dim)["8"]["pairs"][0]["verdict"], "display-range-input")

    def test_an_output_nobody_read_again_has_no_pair(self):
        result = luminance.report(capture(row(1, SCENE, 37.5, "20:3000,0,0,0,150,50")))
        self.assertEqual(result["8"]["pairs"], [])
        self.assertEqual(luminance.report(capture(row(1, SCENE, 2, "24:3200")), frame=7), {})


if __name__ == "__main__":
    unittest.main()
