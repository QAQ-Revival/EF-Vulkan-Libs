# EF-Vulkan-Libs

Independent NVIDIA Vulkan runtime for EFMI on Windows x64. This repository starts with its own source and history. Vulkan-Headers and MinHook are pinned source dependencies.

The first milestone compiles static index-region overrides from Mods into a hash table. An adjacent .vkini takes precedence over its .ini. Disabled folders and unsupported sections are ignored. Complex EFMI scripts are outside this milestone.

Build with a recursive checkout, CMake 3.24+ and Visual Studio 2022 or newer.

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```
