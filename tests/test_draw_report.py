import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import draw_report as report


class FrameTests(unittest.TestCase):
    def test_pass_end_arguments_stay_separate_from_draws(self):
        rows = """hunt arguments frame=8 observed=passEnd sampled=1 args=b2/4/16
EF-Vulkan-Libs ready 0.1.0.180 example
hunt arguments frame=8 observed=passEnd sampled=1 args=b5/8/16
hunt begin frame=8 matches=1 records=1 dropped=0 unresolvedIndirect=2
hunt draw seq=1 action=original count=12
hunt end frame=8
hunt arguments frame=8 observed=passEnd sampled=1 args=b7/12/20 counter=b9/0/4 base=-5
hunt arguments frame=9 observed=passEnd sampled=1 args=b8/0/20
hunt arguments frame=8 observed=passEnd sampled=1 args=b8/0/20"""
        lines = rows.splitlines(keepends=True)
        (frame, head, draws), = report.parse(lines)
        self.assertEqual([d["count"] for d in draws], ["12"])
        self.assertEqual(head["unresolvedIndirect"], "2")
        (number, meta, samples), = report.parse(lines, arguments=True)
        self.assertEqual((number, meta["argumentRows"]), (frame, 2))
        self.assertEqual([v["buffer"] for r in samples for v in report.buffers(r)], ["b5", "b7", "b9"])
        self.assertEqual(samples[1]["base"], "-5")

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

    def test_dispatches_keep_order_and_write_storage_images(self):
        lines = """hunt begin frame=4 matches=2 records=2 dropped=0 computed=2 computeDropped=0
hunt draw seq=1 target0=i1/8x8/10/0/0/0
hunt dispatch after=1 kind=direct groups=1x1x1 cs=9 cst0.0=i1/8x8/10/0/0/0 csu0.1=i2/8x8/10/0/0/0 csw0.2=b3/0/16
hunt dispatch after=1 kind=indirect args=b4/0/12 cs=-
hunt draw seq=2 target0=i5/8x8/28 pst0.0=i2/8x8/10/0/0/0
hunt transfer after=2 kind=blit src=i5/8x8/28 dst=swap9/8x8/28
hunt end frame=4
"""
        stream = lines.splitlines(keepends=True)
        (_, head, draws), = report.parse(stream)
        self.assertEqual([r["seq"] for r in draws], ["1", "2"])
        self.assertEqual(head["computed"], "2")
        (_, _, rows), = report.parse(stream, dispatches=True)
        self.assertEqual([r.get("seq") or r["kind"] for r in rows], ["1", "dispatch", "dispatch", "2", "transfer"])
        self.assertEqual(rows[-1]["operation"], "blit")
        chain = report.trace(rows, "swap9")
        self.assertEqual([r.get("seq") or r["kind"] for r in chain], ["1", "dispatch", "2", "transfer"])
        sources = {r["image"]: r for r in report.resources(chain)}
        self.assertEqual((sources["i2"]["writes"], sources["i2"]["reads"]), (1, 1))
        self.assertEqual([v["buffer"] for v in report.buffers(rows[1])], ["b3"])

    def test_normal_samples_are_not_full_captures(self):
        parsed = report.parse(["passes 50 0/2 a1bc[0+120] i=0+1 outputs=3 skip+1\n"])
        frame, header, rows = parsed[0]
        self.assertTrue(header["sample"])
        self.assertEqual((frame, rows[0]["count"], rows[0]["ib"]), ("50", "120", "a1bc"))
        self.assertEqual(report.fingerprint("0x00A1BC"), "a1bc")
        self.assertEqual(report.shader_hash("0x05712E0CF5DF6C7C"), "05712e0cf5df6c7c")
        with self.assertRaises(report.argparse.ArgumentTypeError):
            report.shader_hash("f5df6c7c")
        self.assertFalse(report.parse(["hunt begin frame=4 records=20\n", "hunt end frame=4\n"]))

    def test_sample_preserves_multiple_vertex_decisions_and_requested_work(self):
        line = ("passes 85 1/1 a1bc[2+120] i=4+3 outputs=3 skip+10 "
                "customVS=a1/0/game customVS=a1/1/invertY customVS=a1/7/keepY extent=2560x1440\n")
        row = report.parse([line])[0][2][0]
        self.assertEqual(row["customVS"], "a1/0/game,a1/1/invertY,a1/7/keepY")
        self.assertEqual((row["custom"], row["retained"]), ("2", "1"))
        self.assertEqual((row["requested"], row["planned"]), ("skip", "10"))
        self.assertEqual((row["start"], row["instances"], row["width"]), ("4", "3", "2560"))
        self.assertNotIn("action", row)

    def test_trace_follows_mip_and_layer_and_ignores_non_writers(self):
        rows = [{"seq": str(seq), "target0": target} for seq, target in enumerate((
            "i1/8x8/10/0/2/0", "i1/4x4/10/1/2/0", "i1/8x8/10/0/0/0",
            "i1/8x8/10/0/2/0", "i1/8x8/10/0/2/0", "swap9/8x8/28"))]
        rows[3]["suppressed"] = "1"
        rows[4]["action"] = "skip"
        rows[5]["pst0.7"] = "i1/8x8/10/0/2/0"
        self.assertEqual(report.trace(rows, "swap9"), [rows[0], rows[5]])
        self.assertEqual(report.trace(rows, "i1", 1, 2), [rows[1]])
        self.assertEqual(report.trace(rows, "i1", 1, 1), [])
        item = report.resources(rows)[0]
        self.assertEqual((item["reads"], item["writes"], item["omitted"]), (1, 3, 2))

    def test_buffer_windows_do_not_guess_indexed_vertex_ranges(self):
        row = dict(seq="1", kind="indexed", index="b1/8/30", first="5", count="3", indexBytes="2",
                   vb0="b2/100/96/12", psb0="b9/0/7", **{"psb0.2": "b2/256/512", "psfmt0.2": "100"})
        ib, vb, cb = report.buffers(row)
        self.assertEqual((ib["drawOffset"], ib["drawBytes"]), (18, 6))
        self.assertNotIn("drawOffset", vb)
        self.assertEqual((cb["offset"], cb["size"]), (256, 512))
        self.assertEqual(cb["vkFormat"], 100)
        self.assertNotIn("vkFormat", vb)
        row.pop("index")
        row["kind"] = "direct"
        self.assertEqual(next(report.buffers(row))["drawOffset"], 160)
        row["first"] = "6"
        self.assertEqual(next(report.buffers(row))["range"], "outside-binding")

    def test_interleaved_recordings_and_draw_failures(self):
        base = {"recording": "8", "pass": "1", "target0": "i8/8x8/10/0/0/0"}
        rows = [dict(base, action="replace", game="4", retained="1"), dict(base, recording="9", custom="2"),
                dict(base, action="fallback", failure="vertex")]
        first, second = report.passes(rows)
        self.assertEqual(first["actions"], {"replace": 1, "fallback": 1})
        self.assertEqual(first["failures"], {"vertex": 1})
        self.assertEqual(first["packets"], {"game": 4, "custom": 0, "retained": 1, "variant": 0})
        self.assertEqual(second["packets"]["custom"], 2)
        self.assertEqual(second["targets"], ["i8"])
        with self.assertRaises(ValueError):
            report.passes([{"seq": "5"}])


if __name__ == "__main__":
    unittest.main()
