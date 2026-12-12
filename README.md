# EF-Vulkan-Libs

Independent NVIDIA Vulkan runtime for EFMI on Windows x64. This repository starts with its own source and history. Vulkan-Headers and MinHook are pinned source dependencies.

The first milestone compiles static index-region overrides from Mods into a hash table. An adjacent .vkini takes precedence over its .ini. Disabled folders and unsupported sections are ignored. Complex EFMI scripts are outside this milestone.

Build with a recursive checkout, CMake 3.24+ and Visual Studio 2022 or newer.

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

Run `node build.cjs` to produce the QAQ-Revival package. The version uses the first-parent commit count in this repository. For the offscreen Vulkan test, install the Vulkan SDK and use `node build.cjs --gpu`. This test submits real indexed draws on NVIDIA hardware and checks occlusion query results.

## Preview scope

The launcher loads `d3d11.dll` from the importer directory. The filename is its existing entry slot. This build only instruments Vulkan procedure lookups in Endfield.exe and uses the NVIDIA device that the application creates. No Direct3D device, driver setting change or system layer registration is needed. Startup and counters go to `ef-vulkan.log` beside the library.

The preview recognises indexed draws with a readable mapped 16-bit or 32-bit index region. A static TextureOverride can match its CRC32C, optionally qualified by match_index_count and match_first_index. It supports handling=skip alone, or one explicit drawindexed with a local index file and matching fixed-stride vertex files for the game's existing pipeline. The smoke test in tests/gpu.cpp contains a minimal example. If files, layouts or ranges do not match, the original draw runs.

Changing files requires a restart. Scripted controls, texture overrides by image, GPU-only index buffers, custom shaders, merged skeletons, ShapeKeys, menus and hot reload are pending. Use the existing Vulkan over DX12 backend for those Mods.

Build the optional `ef_audit` target to count supported static sections with `build/Release/ef_audit.exe <Mods>`. It scans the directory without writing any files. A parsed section still needs a matching indexed draw, accessible data and a compatible layout at runtime.

For unsupported scripts, literal index counts, hashes and optional first indices are indexed separately. The log reports matching draws in `pending_draws`, including EFMI callback candidates in `callback_draws`. These are potential matches before script conditions. A pending match always leaves the game draw intact.
