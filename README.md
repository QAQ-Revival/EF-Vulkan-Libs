# EF-Vulkan-Libs

Independent NVIDIA Vulkan runtime for Endfield EFMI on Windows x64. Choose **Vulkan** in the EFMI component card. The existing **Vulkan over DX12** and **DX11** packages remain separate. Changing a runtime requires restarting the game.

## Source map

| Area | Start here | Responsibility |
| --- | --- | --- |
| DLL | [bootstrap](src/bootstrap/entry.cpp) | Importer entry, Qt login forwarding, exports and version resources |
| CPU data | [efmi](src/efmi/resources.h) | Resource views, index matching, image decoding and reference kernels |
| Scripts | [compiler](src/script/compiler/loader.cpp) → [program](src/script/program.h) → [VM](src/script/vm/interpreter.cpp) | INI selection and compilation, command execution, variables and saved state |
| Shaders | [shader](src/shader/shader.h) | HLSL compilation, SPIR-V reflection and fragment rules |
| Compute | [compute](src/compute/kernels.h) | Private queue, kernel compilation, input reuse, image uploads and dispatch |
| Device | [vulkan](src/vulkan/loader.cpp) | Procedure routing, device and command buffer lifetime, queue submission |
| Game resources | [resources](src/vulkan/resources) | Buffer mappings, index transfers, image tracking and descriptor sets |
| Rendering | [draw](src/vulkan/draw/indexed_draw.cpp) | Pass selection, material bindings, replacement packets and game state restoration |
| Pipeline variants | [variants](src/vulkan/draw/variants.cpp) | Owned creation state, wide bone indices, shader variants and first-use caching |
| Frame and UI | [frame](src/vulkan/frame/frame.cpp) | Frame boundaries, input, swapchain surfaces, menu rendering and diagnostics |
| UID | [controller](src/uid/controller.cpp) | Per-label visibility, Unity component lifetime and compatibility with legacy UID rules |

To follow one replacement, start in [indexed_draw.cpp](src/vulkan/draw/indexed_draw.cpp).
It builds an input for [the script VM](src/script/vm/draw.cpp), which captures a packet for each emitted draw.
[packet.cpp](src/vulkan/draw/packet.cpp) prepares and records those draws.
[recording.cpp](src/vulkan/recording.cpp) keeps uploads alive until the command buffer can release them.

The compiler discards its parsing state after loading. The VM communicates with the renderer through
[scripts.h](src/script/scripts.h) and an injected compute callback. Both script layers and the CPU
kernels build in `efrules` without Vulkan. Keep new implementations in their owning module and
list their source files in [CMakeLists.txt](CMakeLists.txt) so they compile independently.

## Runtime

Native packages can opt into [named material textures and emission](docs/materials.md) per Mod. A package without a native manifest keeps the existing INI selection.

The [RabbitFX preview skill](skills/efmi-rabbitfx-to-native/SKILL.md) scans a single Mod for dependencies and produces an inactive preview. For 0.1.0.88 use `--runtime 88 --capabilities base-textures,glow,cutout,rain,material-state,active-material,discard` to include all recognised paths. Review unresolved references and check weather and shadow changes in game before replacing an existing entry.

The launcher loads `d3d11.dll` from the importer directory. The Windows graphics entry points used by the Qt login UI forward to the system library. Mod draws, buffer and texture replacements, compute pipelines and menus use the game's NVIDIA Vulkan device. The runtime does not require DXGI presentation.

* Load explicit includes, the QAQR active persist list, EFMI Core and enabled Mods. A sibling `.vkini` takes precedence over the matching INI.
* Compile command lists, expressions, scoped variables, pools, callbacks and texture overrides. Read existing persisted values and keep native changes in `ef-vulkan-user.ini`.
* When a draw script aborts, restore the previous variables, callback aliases, named resource bindings and shader parameters before running another draw. Completed GPU writes and previously submitted commands retain their own lifetime.
* Match indexed draws, reflect SPIR-V bindings and restore game bindings after replacement. The EFMI reference kernels operate on mapped data. Custom HLSL kernels use a separate compute queue if the device has one available.
* For reviewed head deformation shaders, up to 4,096 vertices can use a local trilinear field lookup. The runtime matches the expanded shader source and verifies the layout. It leaves larger streams, custom computations and unsupported bindings on Vulkan. The log counts these paths as `cpuHead` and `gpuHead`.
* For unmapped index buffers, track the byte ranges supplied by transfers, inline updates and fills. Draws in a recording can see earlier writes in that recording. Other recordings see uploads after successful queue submission. Unknown ranges and buffers that shaders can modify remain ineligible for this fallback.
* Process DDS mip chains, WIC images, linear and sRGB texture views, scripted menu quads, EFMI text and hotkeys. F10 reloads scripts and file resources. Recorded commands retain their own uploads.
* Compute shaders can read sampled game textures from complete host uploads. When a game slot feeds a compute input through a named resource, a fixed-size copy_desc target can identify which uploads to retain before staging memory is reused. The cache is capped at 128 MiB. Other sources require a matching buffer and content checksum.
* Read-only Mod textures share an upload by source path and format override. A driver budget sample once per second lets the runtime retire old file images under memory pressure. Recently sampled textures, recorded draws and writable images keep their contents. Without a budget reading, the file cache uses the local heap size to decide when to trim. The `memory MiB` line reports estimated process usage, the current budget and the size of cached file images. A zero budget indicates that the estimate is unavailable.
* If an unavailable game image is the source of a single new copy_desc output, skip that texture replacement, keep the current mesh and retry the material later. The log counts these as unavailableTextures. Other compute failures fall back to the original draw.
* Prepare compute pipelines on a low-priority worker after script loading. Identical source after resolving includes shares one pipeline. A draw can compile its own shader immediately without waiting for the remaining files. F10 and device shutdown stop the worker before freeing its resources.
* Read fragment ShaderRegex SpirvPattern sections for EFMI materials, including the extra parameter, glow and mask bindings used by RabbitFX. Shader changes need a game restart to recreate game pipelines. The runtime leaves the original pipeline intact if the revised SPIR-V does not validate.
* See `ef-vulkan.log` beside the library for device selection, draw counts, fallback details and frame cost. A successfully executed command list alone cannot verify the final image.
* For supported pipelines, retain private shader sources, a compatible render pass, the pipeline layout and a [copy of the creation parameters](src/vulkan/draw/pipeline_snapshot.cpp). Build the selected bone width and fragment effect on the first matching Mod draw, then reuse it. Unrecognised creation chains use immediate creation while their arguments are still valid.
* Compare equivalent camera routes with `python tools/frame_report.py before.log after.log --start 50 --end 170`. Each percentile belongs to its own reporting window. `variants` counts candidate combinations and driver creations. First-use time includes patching and overlaps binding time. `slowest` relates the longest game frame to original driver calls, setup and first use. Work from different threads can overlap.
* With frame generation, the log separates submitted game frames from presentations. The runtime consumes a signalled batch of Mod draws before starting another one if its first presentation has yet to arrive.
* Transition records cover the six preceding game frames and up to 64 frames at a focus or presentation-rate change. The boundary column uses P for presentation, D for a new Mod draw and R for Reflex. Counts compare the first replacement instance records in matched depth and colour passes. Use an in-game comparison to confirm any visual effect.
* In adjacent frame samples, compare the depth image, mip and layer range across passes. A value of -1 means a dynamic depth or stencil setting was unavailable during sampling. For large instance blocks the log separates the shader declaration, descriptor range and accessible byte window.
* The position and bone checksums cover up to 24 indexed vertices per replacement draw in sampled colour passes. Each pair reports current and previous data. The sample counts list instance records, positions, previous positions, current matrices and previous matrices in order. A zero count means there was no comparable CPU snapshot.
* When a Mod deforms an original mesh, sampling can follow the caller's mapped indices. The three vb3 counts show how often the fourth vertex binding kept the game stream, used the replacement position stream or used a separate replacement.

This is an experimental backend. General DX11 ShaderRegex translation, arbitrary custom graphics pipelines, indirect draws, inaccessible GPU-only data and complex multi-pass rendering still have limitations. See the [roadmap](ROADMAP.md).

## UID visibility

From 0.1.0.89, the QAQR native Vulkan card can control the persistent UID, ESC menu number and profile card number independently. Each defaults to `inherit`. Saving a change writes `ef-vulkan-uid.ini` beside the active DLL. Press F10 after saving in a running session. Installing a new DLL still requires a game restart.

```ini
[uid]
watermark=inherit
menu=inherit
card=inherit
```

* `inherit` leaves that label to the game and existing Mods. Selecting it for all three disables native visibility control.
* `hide` limits visible characters and culls the matching text renderer. `show` releases those changes and lets the game draw the label. Neither mode reads the displayed number or changes nicknames, latency labels or HUD hotkeys.
* The [legacy matcher](src/uid/legacy.cpp) only suspends the corresponding skip commands of the reviewed Hide UI＆UID script while the matching component is confirmed. Hiding a label can remove the final draw that resets a menu or card rule. From 0.1.0.90 the runtime clears any such pending flag at the frame boundary. Modified scripts and other Mods can still affect the result. The original files stay intact.

Check each screen before sharing it. The runtime log reports the active component mask (1 for watermark, 2 for menu, 4 for card). A zero mask means no confirmed control. The [EFF compatibility plugin](https://github.com/BakaMai/EFF-EFMI-Compatibility-Plugin/blob/aa4b419740608eaa6769f7b0b5c3b637fc2fc638/src/hide_uid.c#L806-L884) provided the reference for the Unity node names.

## Optional UI diagnostics

An empty `ef-vulkan-ui-probe.flag` next to the active DLL enables a short observation on startup or F10. Stay on the screen being tested for five seconds. The report samples three pairs of frames in recording order and assigns temporary labels to graphics objects. It stores counts, geometry categories and image dimensions in `ef-vulkan.log`. It does not read UI text or save images. Removing the flag stops future observations. This diagnostic leaves visibility and existing Mod controls unchanged.

## Build and checks

Use a recursive checkout, CMake 3.24+, Python 3, Visual Studio 2022 or later and Node 24 for packaging. The shader compiler and its pinned dependencies build from source.

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

Run `node build.cjs` to produce the QAQ-Revival package. Versions follow the first-parent commit count in this repository. With an NVIDIA GPU and the Vulkan SDK installed, `node build.cjs --gpu` also runs the native draw and swapchain tests. Use the Vulkan validation layer when testing driver-facing changes.

Build target `ef_audit` to inspect a Mods folder. Pass the path as the first argument. The optional `--probe` and GPU-enabled `--gpu-probe` replay indexed draws using synthetic game data. Use `--warm-probe` to finish background compilation before the same GPU replay. Compare first-use time and check the draw, dispatch and failure counts. The GPU probes execute local Mod shaders. Only use them on Mods you trust. The tool does not write to the Mods or configuration files.
