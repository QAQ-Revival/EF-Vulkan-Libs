# Reviewing scene highlights offline

Use the standard Python 3 library and the repository's [draw report](../draw_report.py) to inspect an existing hunting log. The commands below run from the repository root. They only read inputs and print JSON. They never perform a capture or change display settings.

```sh
python -B tools/hdr/candidates.py capture.log --all
python -B tools/hdr/candidates.py capture.log --frame 8 --swap swap9 --notes review.json
python -B tools/hdr/candidates.py capture.log --frame 8 --notes review.json --intervals pair.json
python -B -m unittest discover -s tests -p test_hdr_candidates.py
```

The default is the last complete frame from the latest launch. Each swapchain image has a separate path.

Version 0.1.0.208 adds `filtered` and an RGB write classification for each observed colour target. The analyser rejects captures with selectors even when a review marks them as complete. A blended write cannot be marked as a replacement. Partial, disabled, logic and unknown writes block the colour path. A direct write still needs review for geometry coverage, subpass loads, depth and shader discards. Older logs keep the manual review path.

* **blocked** means that a dependency is missing, ambiguous, outside the scene path or unsuitable for comparing highlights. Check the reason, writer history or unresolved slots.
* **review** identifies a floating-point input that needs independent verification. A missing present, a group result or multiple presentations of the same image cannot establish a unique presentation.
* **probe** proposes a pair of measurement sites. It requires explicit review, an unfiltered recording and a single matching individual present accepted by the driver. A successful or suboptimal queue result does not prove which pixels appeared on screen.

## Pass review

Start without annotations. Compare the reported steps with independent shader and attachment evidence before assigning roles. The synthetic fixture in [the tests](../../tests/test_hdr_candidates.py) uses the following structure. Substitute the signature from the exact frame, including its presentation records. Never reuse example roles for a different recording.

```json
{
  "8": {
    "signature": "<frame signature>",
    "unfiltered": true,
    "passes": {
      "1": {"role": "scene", "write": "replace"},
      "2": {"role": "tonemap", "write": "replace", "scene_input": "pst1.2", "aux": {"pst1.3": "bloom"}},
      "3": {"role": "display", "write": "replace", "scene_input": "pst0.1"},
      "4": {"role": "ui", "write": "overlay"}
    }
  }
}
```

Keys are frame numbers and recording sequence numbers. Use `scene` for an independently verified scene-colour origin, `linear-post` for a linear processing stage, `tonemap` for the suspected mapping pass and `display` for a display-side transfer. Mark unexplained combinations as `mixed`. A `replace` requires verified coverage. Only an explicitly marked display-side UI overlay permits walking back to an earlier writer of that same image.

Name the scene binding and account for other inputs in `aux`. Recognised auxiliary roles are `depth`, `surface`, `lighting`, `bloom`, `lut`, `exposure`, `ui` and `video`. UI and video may be separated only at a reviewed display stage. Never infer a role from resolution, primitive count or shader hash alone. The digest prevents accidental mismatches. It cannot validate the annotation itself.

The lookup key is the image, base mip and array layer. An unobserved writer, unresolved view, conflicting format or unknown blend blocks the path. Draw views contain DXGI format numbers. The present's `vkFormat` and `colorSpace` are Vulkan values. RGB float formats 2, 10 and 26 can preserve extended values. A 10-bit UNORM surface, a final SDR frame or a float copy of a normalised image cannot demonstrate retained scene highlights. The mapping pass can itself write FP16.

## Paired luminance intervals

Pass one anonymous summary for a single reviewed frame. The example contains synthetic linear luminance values, with no coordinates, images or raw pixels.

```json
{
  "frame": 8, "signature": "<frame signature>", "swap": "swap9",
  "consumer": 2, "binding": "pst1.2",
  "before": "i1/80x40/10/0/0", "after": "i2/80x40/10/0/0",
  "aligned": true, "linearised": true, "exposure_accounted": true, "unmixed": true,
  "input": [[0.49, 0.51], [1.95, 2.05], [3.90, 4.10]],
  "output": [[0.39, 0.41], [0.97, 0.99], [0.98, 1.00]]
}
```

Use the exact `pair` fields printed by the tool. Compare a diffuse reference and two increasingly bright neutral regions at the input and output of the same pass, before UI composition. Each interval should include quantisation, local variation and spatial alignment error. A first experiment could use three small regions per side, for example 4 by 4 internal samples per region, 96 samples total. Repeat on an adjacent real game frame if the first result is informative. Require known transfer functions, accounted exposure and verified spatial correspondence. Leave `unmixed` false if bloom, video, overlays or local grading could explain the difference.

The input contrast lower bound is the brighter region's lower bound divided by the dimmer region's upper bound. The output upper bound uses the opposite extremes. When the latter is strictly smaller and the input highlights are separable above the diffuse reference, the result is `reduced-highlight-separation`. This does not establish clipping, a particular curve, absolute luminance or HDR output capability.

## Measured luminance

Version 0.1.0.211 can record [anonymous histograms](../../docs/draw-analysis.md#luminance-summaries) of the images that small screen passes read. Summarise them without annotations.

```sh
python -B tools/hdr/luminance.py capture.log --text
python -B tools/hdr/luminance.py capture.log --frame 8
python -B -m unittest discover -s tests -p test_hdr_luminance.py
```

A row is `extended` when a float RGB format actually held a component above 1.0. `above1` is the share of valid texels whose largest component reached 1.0. The three quantiles are upper bucket edges of weighted luminance, in stops relative to 1.0.

A pair joins the input of one pass with the next reading of that pass's own colour output in the same frame. `confines-to-unity` means an extended input and an output that stayed at or below 1.0. This marks the pass as a mapping candidate and shows that its input kept highlight values in that frame. It cannot separate tone mapping from a clamp, a threshold or a mask. Read the saved fragment program and check the pass with the [review](#pass-review) before assigning a role. An output that nobody read again, such as the swapchain image, has no pair.

Values are raw view results. An sRGB view returns linear values, a UNORM view of encoded content returns encoded values, and exposure applied inside the consumer is not included. Compare several scenes, including a bright sky and a dark interior, before estimating a reference white.

## Minimum evidence still missing

The runtime records incoming bindings in recording order. Filtered captures can report zero dropped rows. Graphics descriptors may be unused, dynamically indexed or writable. A frame-level present cannot resolve command-buffer ordering, generated frames, hidden copies or cross-queue dependencies.

1. First add metadata for filtering, capture completeness, command-buffer generation, submit order and the relevant present dependency. Keep opaque or unordered work explicitly unknown.
2. For shortlisted draws, record the actual colour-write mask, blend and attachment load/store state, coverage evidence, selected input view range and any Mod replacement. A clear or a fullscreen triangle alone cannot prove full coverage.
3. If a key image lacks a producer, follow only the matching copy, resolve, blit or compute write. The existing texture upload invalidation callbacks do not record those edges.
4. Only after these checks compare paired anonymous intervals. Nothing in this tool selects an output colour space or authorises a runtime change.
