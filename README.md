# EF-Vulkan-Libs

Independent NVIDIA Vulkan runtime for Endfield EFMI on Windows x64. Choose **Vulkan** in the EFMI component card. The existing **Vulkan over DX12** and **DX11** packages remain separate. Changing a runtime requires restarting the game.

## Runtime

The launcher loads `d3d11.dll` from the importer directory. The Windows graphics entry points used by the Qt login UI forward to the system library. Mod draws, buffer and texture replacements, compute pipelines and menus use the game's NVIDIA Vulkan device. The runtime does not require DXGI presentation.

* Load explicit includes, the QAQR active persist list, EFMI Core and enabled Mods. A sibling `.vkini` takes precedence over the matching INI.
* Compile command lists, expressions, scoped variables, pools, callbacks and texture overrides. Read existing persisted values and keep native changes in `ef-vulkan-user.ini`.
* Match indexed draws, reflect SPIR-V bindings and restore game bindings after replacement. The EFMI reference kernels operate on mapped data. Custom HLSL kernels use a separate compute queue if the device has one available.
* Process DDS and common WIC images, scripted menu quads and hotkeys. F10 reloads scripts and file resources. Recorded commands retain their own uploads.
* Read fragment ShaderRegex SpirvPattern sections for EFMI materials, including the extra parameter, glow and mask bindings used by RabbitFX. Shader changes need a game restart to recreate game pipelines. The runtime leaves the original pipeline intact if the revised SPIR-V does not validate.
* See `ef-vulkan.log` beside the library for device selection, draw counts, fallback details and frame cost. A successfully executed command list alone cannot verify the final image.
* For the temporary depth comparison, hold **F8** without modifiers while the game has focus. This omits original mesh draws without colour output for indexed regions recently replaced in a colour pass. Shadows may change. Release F8 to return to normal rendering. The log reports the number omitted and the recent frame pattern for each region. No setting is saved.

This is an experimental backend. General DX11 ShaderRegex translation, arbitrary custom graphics pipelines, indirect draws, inaccessible GPU-only data and complex multi-pass rendering still have limitations. See the [roadmap](ROADMAP.md).

## Build and checks

Use a recursive checkout, CMake 3.24+, Python 3, Visual Studio 2022 or later and Node 24 for packaging. The shader compiler and its pinned dependencies build from source.

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

Run `node build.cjs` to produce the QAQ-Revival package. Versions follow the first-parent commit count in this repository. With an NVIDIA GPU and the Vulkan SDK installed, `node build.cjs --gpu` also runs the native draw and swapchain tests. Use the Vulkan validation layer when testing driver-facing changes.

Build target `ef_audit` to inspect a Mods folder. Pass the path as the first argument. The optional `--probe` and GPU-enabled `--gpu-probe` replay indexed draws using synthetic game data. The GPU probe executes local Mod shaders. Only use it on Mods you trust. The tool does not write to the Mods or configuration files.
