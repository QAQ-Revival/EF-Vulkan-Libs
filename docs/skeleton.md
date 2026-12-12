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

## Spatial identity

An entry with both `skeleton` and `spatial-identity` can set `identify=3,0.125,3,1,255` in its skeleton section. In order, the fields specify the number of distinct component bits, spatial cell width, search radius in cells, expiry in missing game frames and identification timeout in frames. Use a layout with enough components to meet the threshold. Each layout has up to 32 slots.

Pass `auto` in place of the explicit slot for every import on this layout. For example, `skeleton=NativeSkeletonBody,0,0,auto,0,ResourceOriginalConfig,ResourceOriginalMatrices` selects the first record. Retain both original source views until all instances have been emitted. Read `skeleton.slot` to address per-instance data. For a rolling input the runtime considers all positions in the incoming batch before selecting any one record. A constant input represents a single instance.

The first observation stays on the original path. Insufficient evidence, overlapping instances, equal-distance matches and full pools also keep the entire original draw. On slot reuse the runtime clears both poses before emitting a new snapshot. No positions are written to the diagnostics log.

When the inline matrix buffer and the instance record are separate, declare `identity-config` alongside `skeleton` and `spatial-identity`. Use `auto` and pass the original instance view after the scale.

```ini
skeleton=NativeSkeletonBody,0,0,auto,0,vs-cb4,constant,1,vs-cb2
vs-cb4=ref skeleton.config
```

This reads the three position coordinates at byte 48 of each 256-byte record relative to the selected view. The matrix buffer retains its own header. A missing or truncated identity view keeps the original draw. Omitting the ninth field keeps the existing single-source behaviour.

### Identifying an actor without a pose

Rigid components can declare `identity-only` in addition to `skeleton` and `spatial-identity`. Use `identify` in place of the matrix source. The lookup shares the layout's instance pool with the parts that supply poses.

```ini
skeleton=NativeSkeletonBody,0,0,auto,0,vs-cb2,identify
$outfit_slot=skeleton.slot
```

Only `skeleton.slot` is available after this command. The lookup clears the current pose bindings, preserves the original draw on uncertain identity and leaves stored matrices unchanged until a slot is recycled.

## Position shape keys

Declare `shape-keys` in the package capabilities for weighted full-position targets. The buffers use a 16-byte stride containing three float coordinates and one packed attribute. The following native command creates a new output from the base and accumulates both weighted differences in order.

```ini
shape=ResourceResult,ResourceBase,ResourceTargetA,$amountA,ResourceTargetB,$amountB
vb0=ref ResourceResult
```

Declare the base and targets as resources in the package. Keep the output separate from those sources. The command preserves the fourth word, skips zero weights and reuses a result only while the active source ranges, their revisions and the weights remain unchanged. A failed target leaves the original draw in place. Quantised sparse shape-key tables use the separate Core path.

## Height and head proportions

Declare `proportions` for direct transforms. Each operation writes a separate named output, so the input and earlier draw snapshots remain available.

```ini
height=ResourceScaledConfig,vs-cb2,$height,1
head=ResourceScaledHead,ResourcePositions,ResourceField,vs-cb2,vs-t0,$head_row,$bone_scale,$weight
vs-cb2=ref ResourceScaledConfig
vb0=ref ResourceScaledHead
```

`height` takes an output, the original instance configuration, a positive scale and an optional record count. It scales the three basis axes of both poses and preserves their translation, flags, offsets and any untouched records.

`head` takes an output, vertex input, trilinear displacement field, instance configuration, matrix palette, starting matrix row, positive palette scale and weight. A 16- or 40-byte vertex record retains all attributes after xyz. For a merged pose use `skeleton.config`, `skeleton.palette` and `skeleton.current+3*$head_bone` in the corresponding fields. The input field uses four float4 header rows followed by the displacement grid.
