# ShaderRegex compatibility

Run `ef_audit.exe <Mods> --shader-probe` to list rejected groups and check predicates against the sibling ShaderCache directory. The rejection list names each group and the part that could not be translated. A group may coexist with a separate Vulkan implementation in the same file.

## Selection

An exact `[ShaderOverride]` uses the Vulkan bridge's 16-digit hash. The runtime computes FNV-1 with a zero seed over the original SPIR-V bytes before applying any visibility or material edits. Copy `vsHash` or `psHash` from a [draw capture](draw-analysis.md). The shorter `vs` and `ps` values are CRC32C fingerprints. DX11 bytecode for similar source generally has a different hash.

```ini
[ShaderOverrideExample]
hash=05712e0cf5df6c7c
filter_index=17
if index_count == 3
    handling=skip
endif
```

The hash above illustrates the syntax. Use the value from the target program. A matching vertex or pixel section can run even on a draw with no readable index or vertex buffer. Pre commands run in vertex and pixel order before geometry callbacks. Post commands run after those callbacks. A filter-only section makes the index available to scripts without forcing execution of every draw. The default index is 1. Zero is a valid explicit index. An unmatched bound shader reads as positive zero and an unbound shader reads as negative zero.

Commands for the same hash are appended in load order, and the last explicit filter wins. The runtime counts duplicate hashes in `shaderConflicts` unless all participating sections allow duplicates or one opts into `overrule`. Use command-list `if` for conditions. A malformed hash, `condition`, `match_*`, `model`, `depth_filter` or `disable_scissor` rejects the section. A native section can add `only_when=follow_scale` to run only while a follow anchor is scaled, see [skeleton](skeleton.md#following-a-scaled-owner). F10 relinks the commands against retained pipeline hashes.

A fragment group with explicit `SpirvPattern` sections uses those sections in order. A failed step discards all edits for that group. Groups with `vk_material_textures` use their texture assignments and draw callbacks. Declaration and sampling predicates without rewrites only run when the shader interface and sampled channels provide the required evidence.

For direct 2D samples the compiler tracks which original components reach reads and output stores. Overwriting a lane removes it from later uses while preserving earlier reads. Multiplication and interpolation can forward channels from one sample. Branches must agree on both the sample and the surviving lanes. An unresolved consumer or an ambiguous combination of samples blocks a first-sample decision.

## Resource and input declarations

A matching ShaderRegex command list can run without an index-buffer hash, a vertex-buffer match or a separate ShaderOverride. The runtime checks the pipeline at creation and relinks on F10. A filter with no commands remains available to slot and shader expressions without scheduling extra draws. Material-specific shadow, fade and translated translucency work stays with its owning material pass.

```ini
[ShaderRegexCheckOutput]
shader_model=ps_5_0
filter_index=31
if ps == 31
    pre checktextureoverride=ps-t[0:0]
endif

[ShaderRegexCheckOutput.Pattern]
dcl_output o0\.xyzw\n
```

This example checks the first pixel texture only on a program with the specified output. An unresolved indirect call still uses the original draw when a callback might read an argument or change script state. The shader probe reports the number of independently scheduled rules as `pipelinePredicates`.

Declaration filters can distinguish signed, unsigned and floating-point views. The projected resource lines cover typed buffers, read-only structured buffers, 1D and 2D images and their arrays, volumes, cubes and cube arrays. Multisampled images expose their dimension to scripts. Their DXBC declaration is omitted because the SPIR-V image type alone does not establish the sample count.

For a pixel input filter, the compiler inspects the original SPIR-V when it first matches the pipeline. It tracks the input lanes selected by loads, extracts, shuffles, basic arithmetic and direct texture coordinates. It preserves constant, nonperspective, centroid and sample interpolation. This mapping reserves v0 for fragment position and starts ordinary locations at v1. Packed inputs, unresolved aliases and unsupported uses prevent the match. An input declared as a four-component vector can therefore match a two-channel DXBC read without matching an unrelated four-channel filter.

The script operands `srv_first_slot`, `srv_last_slot`, `srv_slot_count` and their `cb_` counterparts use shader declarations. Binding a different view or clearing a slot does not change the range. An empty range has a count of zero and endpoints of -1. For an undeclared slot, type queries return zero and size, stride and dimension queries return -1.

The optional comparison test compiles one HLSL program with the Windows DX11 compiler and the Vulkan toolchain, then compares the resource, pixel input and output lines. The DX11 compiler is linked only into that test.

## DX11 conditional cutout

The compiler recognises a guarded, point-sampled mask in a pixel shader replacement. The match is independent of the group name and temporary names. Declare a 1D parameter table at t120 and a 2D mask at a separate slot in t0 through t127.

* The replacement keeps the matched header. It loads a parameter row from 0 through 255, tests a lane for equality with a finite value and checks that the texture is bound.
* Coordinates are the fractional xy of a linear input, scaled by the dimensions at mip zero and converted to unsigned texel coordinates. One sampled channel below a finite threshold discards the fragment.
* The DXBC pattern must match the reflected header. This convention maps v1 to location 0. The coordinate input must be float2 or float4. Explicit interpolation modifiers, forced early depth tests, unrecognised operations and mismatched registers prevent this translation.
* On each draw the first enabled rule with a bound script texture supplies the mask. The selected ID travels in a private row following the 256 script rows. The mask uses a separate descriptor so the original t60 and t61 remain available to other SPIR-V edits. Missing textures and inactive parameters leave that draw unchanged.

The runtime keeps the original shader modules and validates the modified SPIR-V before constructing a replacement pipeline. On reload the old commands keep their private pipelines and bindings until the recording is released.

## Conditional camera fade

A second DX11 translation handles a parameter-controlled fade discard. The shader must compute the screen-space noise and the two distance thresholds, and the comparison may only feed the proven discard blocks. Texture-driven hair coverage and unrelated discard branches stay intact.

For depth-only output the original pattern must describe the floor and noise multiplier. Single-output variants additionally require evidence for the corresponding shader family, such as a 3D texture, a flat input, or a structured buffer with a three-component varying and fragment coordinates. When an outline replacement explicitly discards all fragments on binding a mask, that decision applies to the current legacy draw and its texture only. Explicit native material settings take priority.

The shader probe reports converted rules and matching cached modules separately. A shader group can compile successfully without any matching pipeline in the cache.

## Material replacements

For conditional texture substitutions the compiler follows the loaded parameter lane, the texture dimension tests and the corresponding sample captures. It extracts the virtual slots for diffuse, light map, normal map, rain and discard textures. Supported effect blocks supply the cutout slot, emission map and HSV controls. The runtime uses the reflected sampler roles of the active pipeline. A virtual slot that overlaps a real pixel texture stays unchanged.

When a file also declares a compatible Vulkan material route, that route owns the callbacks. Matching SPIR-V effects take precedence. A single redirected rain sample uses the combined native shader so unrelated reads of the original texture survive. Incompatible slots or additional instructions are reported by the shader probe.

Single-target shadow draws need one texture sample at UV0 and a verified comparison controlling a discard. A red channel tested against a material threshold selects the discard map. Alpha multiplied by a uniform and tested against a second uniform selects the diffuse texture. Extra samples, unrelated branches and a binding shared with the vertex stage prevent the substitution.

## Vertex and depth UVs

Some vertex-only overrides declare an extra float2 that feeds a secondary texture coordinate. When the original input layout and the normal calculation prove the adjacent attributes' roles, the runtime can remove an unused direct copy, reproduce a missing copy from the game shader or move the copy to the expected output location. Optimised shaders may leave unused locations empty. Every active game output and fragment input must still match. The original pipeline and the Mod's shader source remain unchanged.

If the game optimises away the normal dot product, an exact duplicate attribute can establish the same input bytes. This requires matching offset, binding and format in a supported packed or repeated coordinate layout. The override must still compute the normal. A forwarded coordinate may be copied or reconstructed from its original X and Y lanes in order. Swizzled and transformed values do not qualify.

If both depth stages omit UV0, the renderer can forward an existing float2 vertex input to the mask shader. A successful colour pass must have copied that coordinate directly with the same replacement index buffer, UV view, draw range, attribute format and mask. The game may select different original LODs. Padding or trimming the end of each vertex is allowed only when the complete UV pair survives at offset zero. Evidence is checked on each draw and cleared on reload. Missing evidence preserves the original depth behaviour and is reported as `missing-mesh-uv`.

## Vertex normal selection

For the conditional smooth normal pattern the compiler keeps the original declaration checks and the parameter comparison. The draw must also have a matching vertex shader. A material flag in the last row of CB3 must select a three-component vector derived from the two-channel colour and the square root of one minus its clamped squared length. The comparison must control just that selection.

The enabled variant changes the comparison in a private vertex module. Other reads of the uniform, pending recordings and the original shader remain intact. A missing proof, a second selected value, a side effect in the branch or an explicit replacement vertex program leaves the original selection in place.
