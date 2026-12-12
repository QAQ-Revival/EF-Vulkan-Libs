import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import draw_report as report


class FrameTests(unittest.TestCase):
    def test_present_order_and_session_boundary(self):
        rows = """hunt present frame=1 chain=s1 image=swap3 result=0
EF-Vulkan-Libs ready 0.1.0.101 example
hunt present frame=1 chain=s4 image=swap6 colorSpace=0 result=0
hunt begin frame=1 matches=0 records=0 dropped=0
hunt end frame=1
hunt present frame=1 chain=s4 image=swap7 colorSpace=0 groupResult=0
"""
        frame, = report.parse(rows.splitlines(keepends=True))
        presents = frame[1]["presents"]
        self.assertEqual([p["image"] for p in presents], ["swap6", "swap7"])
        self.assertNotIn("result", presents[1])

    def test_resource_chain_keeps_only_latest_preceding_producers(self):
        lines = """hunt begin frame=18 matches=5 records=5 dropped=0
hunt draw seq=1 target0=i1/8x8/10/0/0/0
hunt draw seq=2 target0=i2/8x8/10/0/0/0
hunt draw seq=3 target0=i1/8x8/10/0/0/0 pst0.0=i2/8x8/10/0/0/0
hunt draw seq=4 target0=swap9/8x8/28 pst0.0=i1/8x8/10/0/0/0
hunt draw seq=5 target0=i2/8x8/10/0/0/0
hunt end frame=18
hunt begin frame=19 matches=1 records=1 dropped=0
hunt draw seq=1 target0=i7"""
        frame, = report.parse(lines.splitlines(keepends=True))
        self.assertEqual(frame[0], "18")
        chain = report.trace(frame[2], "swap9")
        self.assertEqual([r["seq"] for r in chain], ["2", "3", "4"])
        sources = {r["image"]: r for r in report.resources(chain)}
        self.assertEqual((sources["i1"]["reads"], sources["i1"]["writes"]), (1, 1))
        self.assertNotIn("i7", sources)

    def test_normal_samples_are_not_full_captures(self):
        parsed = report.parse(["passes 50 0/2 a1bc[0+120] i=0+1 outputs=3 skip+1\n"])
        frame, header, rows = parsed[0]
        self.assertTrue(header["sample"])
        self.assertEqual((frame, rows[0]["count"], rows[0]["ib"]), ("50", "120", "a1bc"))
        self.assertEqual(report.fingerprint("0x00A1BC"), "a1bc")
        self.assertFalse(report.parse(["hunt begin frame=4 records=20\n", "hunt end frame=4\n"]))


if __name__ == "__main__":
    unittest.main()
