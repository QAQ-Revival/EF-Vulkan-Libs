# Native material entries

Version 1 supports diffuse, light and normal textures. The runtime reads `ef-vulkan.mod` in an enabled Mod directory. Keep the existing scripts beside their native counterparts when distributing a Mod for multiple backends.

```ini
version = 1
requires = base-textures
entry = body.ini
entry = misc/face.ini
```

This example selects `body.efvk` and `misc/face.efvk` together. An entry keeps the logical INI name for implicit namespaces, explicit includes and ordering. Its assets stay relative to the script directory. A native-only package may omit the corresponding INIs.

The loader compiles all named scripts before selecting them. Missing or disabled files, duplicate entries, unsupported capabilities and compilation errors leave the group on the legacy path. The usual sibling `.vkini` takes priority over `.ini` there. Other INIs still load, including shared helpers and the scripts of other characters. A nested manifest owns its own directory. See `nativeEntries`, `fallbackPacks` and warnings in `ef-vulkan.log` after startup or F10.

## Applying textures

Inside an `.efvk` draw callback, stage the textures for one material and apply them together.

```ini
material.diffuse = ref ResourceOutfitColor
material.lightmap = ref ResourceOutfitLight
material.normal = ref ResourceOutfitNormal
material = textures
drawindexed = 300, 0, 0

material.diffuse = ResourceTrim
material = textures
drawindexed = 60, 300, 0
material = clear
```

All three fields accept a resource, pool element, game pixel texture or `null`. They retain the source view and mip chain. Use sRGB views for colour authored in sRGB and linear views for light and normal data. The renderer resolves the roles on a recognised game pass. An unrecognised role keeps the game binding.

Applying textures replaces the previous selection and empties the pending fields. The second draw above uses just the trim override. An emitted draw keeps its own resource versions. Clearing the material discards pending and active overrides. The caller's next indexed draw starts empty, including after a script failure.

## Checking a package

Run `ef_audit.exe <Mods> --material-probe` on a trusted fixture built with GPU tests enabled. The probe runs compute shaders and counts texture bindings in emitted packets using synthetic main-pass slots. Compare the same fixture with and without its manifest. The probe cannot verify the game's slot assignment or final pixels.

This first capability covers base textures only. Keep packages that need other effects on their complete legacy entry until those capabilities are available.
