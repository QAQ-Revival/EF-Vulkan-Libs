"""Synthetic blend buffers: 4 u16 indices then 4 u16 weights per vertex."""
import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import lod_fill

LAYOUT = """[NativeSkeletonBody]
bones=8
instances=2
component=0,4,identity,ResourceA
component=4,4,identity,ResourceB
[Other]
component=9,9,identity
"""


def blend(*vertices):
    return b"".join(struct.pack("<4H4H", *idx, *w) for idx, w in vertices)


class Fill(unittest.TestCase):
    def test_reads_only_the_skeleton_section(self):
        self.assertEqual(lod_fill.components(LAYOUT), [(0, 4), (4, 4)])

    def test_substitution_becomes_a_fill_table(self):
        full = blend(((1, 2, 0, 0), (200, 55, 0, 0)), ((3, 6, 0, 0), (128, 127, 0, 0)))
        lower = blend(((1, 1, 0, 0), (200, 55, 0, 0)), ((3, 5, 0, 0), (128, 127, 0, 0)))
        mapping, reweighted = lod_fill.substitutions(full, lower)
        self.assertEqual(reweighted, 0)
        chosen, mixed = lod_fill.merge([mapping])
        self.assertEqual((chosen, mixed), ({2: 1, 6: 5}, {}))
        result, refused = lod_fill.tables(chosen, [(0, 4), (4, 4)])
        self.assertEqual(refused, [])
        self.assertEqual(result, {0: [0xFFFF, 0xFFFF, 1, 0xFFFF], 1: [0xFFFF, 0xFFFF, 5, 0xFFFF]})

    def test_cross_component_targets_and_chains(self):
        result, refused = lod_fill.tables({3: 4, 1: 2, 2: 0}, [(0, 4), (4, 4)])
        # Bone 1 would reuse bone 2, which itself reuses bone 0: refused.
        self.assertEqual(result[0], [0xFFFF, 0xFFFF, 0, 4])
        self.assertEqual(refused, [[1, 2]])
        _, outside = lod_fill.tables({3: 9}, [(0, 4), (4, 4)])
        self.assertEqual(outside, [[3, 9]])

    def test_disagreeing_vertices_keep_the_majority(self):
        first = lod_fill.substitutions(blend(((2, 0, 0, 0), (255, 0, 0, 0))), blend(((1, 0, 0, 0), (255, 0, 0, 0))))[0]
        second = lod_fill.substitutions(blend(((2, 0, 0, 0), (255, 0, 0, 0))) * 2,
                                        blend(((3, 0, 0, 0), (255, 0, 0, 0))) * 2)[0]
        chosen, mixed = lod_fill.merge([first, second])
        self.assertEqual(chosen[2], 3)
        self.assertEqual(mixed[2], {"kept": 3, "otherVertices": 1})

    def test_mismatched_buffers_are_rejected(self):
        with self.assertRaises(ValueError):
            lod_fill.substitutions(b"\0" * 16, b"\0" * 32)


if __name__ == "__main__":
    unittest.main()
