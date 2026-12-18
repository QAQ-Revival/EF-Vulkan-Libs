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
