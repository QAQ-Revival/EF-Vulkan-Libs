# Native merged skeletons

A native pack can declare `requires=base-textures,skeleton` in its `ef-vulkan.mod`. Keep the existing legacy entries for earlier runtimes. A missing remap, invalid component range, overlapping components or an undeclared capability rejects the native group. This feature is independent of the legacy Core script files.

```ini
[NativeSkeletonBody]
bones=2
instances=2
component=0,2,ResourceRemap,identity

[ResourceRemap]
type=Buffer
format=R16_UINT
filename=reverse.buf

[TextureOverrideBody]
hash=12340000
match_index_count=3
handling=skip
skeleton=NativeSkeletonBody,0,0,$slot,0,vs-cb2,vs-t0,1
vs-cb2=ref skeleton.config
vs-t0=ref skeleton.palette
drawindexed=3,0,0
```

Each `component` gives an offset and count in bones, followed by one mapping per LOD starting at zero. Use `identity` for sequential indices. The map contains one unsigned 8-, 16- or 32-bit source bone index per destination bone. Multiple components may reuse the same source table.

The `skeleton` command takes the layout, zero-based component, source LOD, resolved instance slot, draw record index, input configuration, matrix source and an optional scale. The example assumes the owner already set `$slot` for the selected actor. Use a negative value for unknown identity. An unresolved identity, invalid LOD or invalid matrix range leaves the original draw in place.

* For a rolling source, bind `skeleton.config` to the chosen instance CB and `skeleton.palette` to the matrix stream. The config describes one selected record. Emit that instance with a zero-based instance index.
* For an inline source, use `constant` in place of `vs-t0` in the command. Supply the selected CB region and use draw record index zero. Bind `skeleton.config` to the same CB slot to provide four header rows followed by the merged current pose.
* `skeleton.current`, `skeleton.history` and `skeleton.lod` expose the selected row offsets and LOD during this draw. The offsets are in float4 rows. A repeated component for the same slot and frame reuses its imported pose unless a more detailed LOD arrives.

Keep identity resolution, outfit state and mesh selection separate. This feature does not force an LOD or select a character from a buffer hash alone.
