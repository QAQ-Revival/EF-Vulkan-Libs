# ShaderRegex compatibility

Run `ef_audit.exe <Mods> --shader-probe` to list rejected groups and check predicates against the sibling ShaderCache directory. The rejection list names each group and the part that could not be translated. A group may coexist with a separate Vulkan implementation in the same file.

## Selection

A fragment group with explicit `SpirvPattern` sections uses those sections in order. A failed step discards all edits for that group. Groups with `vk_material_textures` use their texture assignments and draw callbacks. Declaration and sampling predicates without rewrites only run when the shader interface and sampled channels provide the required evidence.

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
