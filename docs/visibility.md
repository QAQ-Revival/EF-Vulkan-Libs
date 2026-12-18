# Profile visibility

Settings apply when the native Vulkan runtime loads and on F10. The files live beside the runtime DLL. Leave a file absent to inherit the existing behaviour of that group. Use UTF-8 and at most 4096 bytes per file, including any BOM.

The existing `ef-vulkan-uid.ini` controls the numeric labels.

```ini
[uid]
watermark=hide
menu=inherit
card=inherit
```

Version 0.1.0.204 adds `ef-vulkan-names.ini`. Keeping the files separate allows earlier versions to read their original settings.

```ini
[names]
menu=hide
card=show
```

Each file needs all the keys shown for its section. A malformed file leaves the last valid selection for that group in effect. The other group can still reload.

* `inherit` releases changes made by the runtime and leaves legacy rules in effect.
* `hide` hides the identified label. A page can reuse its component. The runtime restores the saved visibility when ownership changes.
* `show` releases the runtime's hide and suppresses a matching legacy skip while the label is confirmed. Other mods or the game can still hide the label.

The runtime identifies nicknames through their page hierarchy. A personal profile takes priority over its enclosing pause menu. Unknown labels and the latency display stay untouched. The runtime reads node names and visibility state only. Verify each page before sharing a recording.

The numeric masks in `UID controls` assign 1 to the watermark, 2 to the pause menu UID, 4 to the card UID, 8 to the menu nickname and 16 to the card nickname. `confirmed` is the latest active set. `seen`, `hiddenReadback` and `restored` accumulate across page transitions with the same selection.

## Native feature settings

Version 0.1.0.206 reads the optional `ef-vulkan-options.ini` file at startup and F10. The same byte limit applies. These are its defaults. Keys can be omitted. An invalid file retains the previous selection.

```ini
[native]
hud_key=off
menu=on
glow=on
rain=on
translucency=on
```

Choose `f6`, `f7`, `f8` or `f9` for a hold shortcut. A conflicting script or enabled menu takes precedence. Release the key to restore the game interface. Escape, focus loss and reloading also cancel the shortcut. Release the key before using it again.

This control requires an active [Canvas Group](https://docs.unity3d.com/2022.3/Documentation/Manual/class-CanvasGroup.html) at `UINode/UIRoot`. It applies to the group's opacity, including menus in that group. The runtime temporarily omits its own overlay after confirming the opacity change. Input is unchanged. Children that ignore parent groups and UI outside this hierarchy can remain visible. Missing groups and key conflicts appear in the runtime report. The runtime never creates a group or disables a game object.

The other switches affect native commands. Turning off the menu also disables its shortcuts and palette. Glow and rain can be disabled independently. Turning off translucency keeps nonzero draws opaque and preserves material cutouts. Legacy material and menu scripts retain their own controls.

Version 0.1.0.209 also accepts `proportions=on` (default) or `proportions=off`. Off selects [author-defined height and head defaults](skeleton.md#author-defaults) in participating packs without changing saved slider values.

Version 0.1.0.212 accepts `no_fade=on` (default) or `no_fade=off`. It is the default for the [per-draw fade rule](materials.md#camera-fade) of native materials. Off restores the game's instance fade on Mod draws whose shaders the module-wide edit leaves alone. A pack's own `material.no_fade` value and a legacy switch still take precedence. Earlier versions reject a file containing this key.

Version 0.1.0.217 also accepts `lod0=on` (default) or `lod0=off`, the [LOD0 lock](skeleton.md#routing-lower-lods-to-the-lod0-section) of packs that declare `lod0-lock`.

Version 0.1.0.216 accepts `radial_blur=on` (default) or `radial_blur=off`. Off removes the radial blur that skills and dashes add to the final image. The runtime recognises that variant of the game's last post-processing program when it is created and builds one extra pipeline without the blur taps. Every other step of that program, including grading, bloom and vignette, is unchanged. The switch takes effect at the next frame after F10. The log reports `Postfx radial_blur ready` once the variant has been seen. Depth of field and the game's own motion blur run as compute work and have no switch yet.
