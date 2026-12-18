"""Offline fixtures use the same framing, bindings and present records as draw_report."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import draw_report
from hdr import candidates, intervals


SCENE = "i1/80x40/10/0/0/0"
MAPPED = "i2/80x40/10/0/0/0"
SWAP = "swap9/80x40/28"


def capture(*rows, present="result=0", dropped=0):
    text = [f"hunt begin frame=8 matches={len(rows)+dropped} records={len(rows)} dropped={dropped}\n"]
    text += [f"hunt draw seq={i} kind=direct suppressed=0 ps=a{i} {row}\n" for i, row in enumerate(rows, 1)]
    text.append("hunt end frame=8\n")
    if present:
        text.append(f"hunt present frame=8 chain=s7 image=swap9 index=2 extent=80x40 vkFormat=37 colorSpace=0 {present}\n")
    frame, = draw_report.parse(text)
    return frame


def reviewed(present="result=0"):
    frame = capture(
        f"target0={SCENE} target8=i3/80x40/40/0/0/0",
        f"target0={MAPPED} pst1.2={SCENE} pst1.3=i4/8x4/26/0/0/0",
        f"target0={SWAP} pst0.1={MAPPED}",
        f"target0={SWAP} pst0.2=i5/16x16/10/0/0/0",
        present=present,
    )
    notes = {"8": {"signature": candidates.signature(frame), "unfiltered": True, "passes": {
        "1": {"role": "scene", "write": "replace"},
        "2": {"role": "tonemap", "write": "replace", "scene_input": "pst1.2", "aux": {"pst1.3": "bloom"}},
        "3": {"role": "display", "write": "replace", "scene_input": "pst0.1"},
        "4": {"role": "ui", "write": "overlay"},
    }}}
    return frame, notes


class CandidateTests(unittest.TestCase):
    def test_review_cannot_override_a_filter_or_an_incompatible_colour_write(self):
        frame, notes = reviewed()
        def analyse():
            notes["8"]["signature"] = candidates.signature(frame)
            return candidates.analyse(frame, notes)
        frame[1]["filtered"] = "1"
        self.assertEqual(analyse()["blocked"], "filtered-recording")
        frame[1]["filtered"] = "0"
        self.assertEqual(analyse()["paths"][0]["reason"], "missing-colour-state")
        for row in frame[2]:
            row["rgb0"] = "direct"
        frame[2][-1]["rgb0"] = "blend"
        self.assertEqual(analyse()["paths"][0]["status"], "probe")
        frame[2][1]["rgb0"] = "blend"
        self.assertEqual(analyse()["paths"][0]["reason"], "blended-replacement")
        for state in ("disabled", "partial", "logic", "unknown", "unrecognised"):
            frame[2][1]["rgb0"] = state
            self.assertEqual(analyse()["paths"][0]["reason"], "unsupported-colour-write")

    def test_observed_overrides_only_block_their_colour_path(self):
        frame, notes = reviewed()
        frame[2][1]["action"] = "replace"
        notes["8"]["signature"] = candidates.signature(frame)
        self.assertEqual(candidates.analyse(frame, notes)["paths"][0]["reason"], "modified-draw-bindings")
        frame[2][1]["action"] = "fallback"
        frame[2][3]["action"] = "skip"
        notes["8"]["signature"] = candidates.signature(frame)
        self.assertEqual(candidates.analyse(frame, notes)["paths"][0]["status"], "probe")
        frame[1]["unresolvedIndirect"] = "1"
        self.assertEqual(candidates.analyse(frame)["blocked"], "incomplete-indirect-draws")

    def test_float_to_float_boundary_under_reviewed_overlay(self):
        frame, notes = reviewed()
        raw, = candidates.analyse(frame)["paths"]
        self.assertEqual(raw["reason"], "unconfirmed-load-or-blend")
        route, = candidates.analyse(frame, notes)["paths"]
        self.assertEqual(route["status"], "probe")
        self.assertEqual([s["seq"] for s in route["steps"]], [4, 3, 2, 1])
        self.assertEqual((route["pair"]["producer"], route["pair"]["consumer"]), (1, 2))
        self.assertEqual(route["pair"]["binding"], "pst1.2")
        self.assertEqual(route["present"]["colorSpace"], 0)
        frame[2][0]["ps"] = "ffff"
        self.assertEqual(candidates.analyse(frame, notes)["blocked"], "different-recording")

    def test_group_results_and_missing_presents_do_not_confirm_an_image(self):
        for present, status in [(None, "review"), ("groupResult=0", "review"),
                                ("result=-1000001004", "blocked"), ("result=1000001003", "probe")]:
            with self.subTest(present=present):
                self.assertEqual(candidates.analyse(*reviewed(present))["paths"][0]["status"], status)

    def test_mixed_ui_and_video_are_not_promoted(self):
        for role in ("ui", "video", "mixed"):
            frame, notes = reviewed()
            notes["8"]["passes"]["1"]["role"] = role
            self.assertEqual(candidates.analyse(frame, notes)["paths"][0]["status"], "blocked")
        frame, notes = reviewed()
        del notes["8"]["passes"]["2"]["aux"]
        self.assertEqual(candidates.analyse(frame, notes)["paths"][0]["reason"], "multiple-inputs-need-review")

    def test_no_aliases_across_mips_layers_or_recording_order(self):
        sink = f"target0={SWAP} pst0.1={SCENE}"
        for src in ("i1/80x40/10/0/1/0", "i1/80x40/10/1/0/0", "i1/80x40/26/0/0/0", "-", "v1"):
            result = candidates.analyse(capture("target0=" + src, sink))
            self.assertEqual(result["paths"][0]["status"], "blocked")
        late = capture(sink, f"target0={SCENE}")
        self.assertEqual(candidates.analyse(late)["paths"][0]["reason"], "no-preceding-writer")
        self.assertIn("blocked", candidates.analyse(capture(sink, dropped=1)))

    def test_normalised_colour_repacked_as_float(self):
        source = "i0/80x40/28/0/0/0"
        frame = capture(f"target0={source}", f"target0={SCENE} pst0.0={source}", f"target0={SWAP} pst0.0={SCENE}")
        self.assertEqual(candidates.analyse(frame)["paths"][0]["reason"], "normalised-or-unknown-upstream")
        frame = capture(f"target0={SWAP} pst0.0={source}")
        self.assertNotIn("pair", candidates.analyse(frame)["paths"][0])

    def test_paired_intervals_are_bound_to_the_reviewed_draw(self):
        report = candidates.analyse(*reviewed())
        sample = dict(frame=8, signature=report["signature"], swap="swap9", consumer=2, binding="pst1.2",
                      before="i1/80x40/10/0/0", after="i2/80x40/10/0/0",
                      aligned=True, linearised=True, exposure_accounted=True, unmixed=True,
                      input=[[.49, .51], [1.95, 2.05], [3.9, 4.1]],
                      output=[[.39, .41], [.97, .99], [.98, 1.]])
        self.assertEqual(intervals.evaluate(report, sample), "reduced-highlight-separation")
        for change, expected in [({"binding": "pst1.3"}, "wrong-boundary"),
                                 ({"unmixed": False}, "insufficient-context"),
                                 ({"output": sample["input"]}, "no-resolved-reduction"),
                                 ({"input": sample["output"]}, "insufficient-signal"),
                                 ({"input": [[.5, .5], [2, 2], [3, float("inf")]]}, "insufficient-signal")]:
            self.assertEqual(intervals.evaluate(report, {**sample, **change}), expected)


if __name__ == "__main__":
    unittest.main()
