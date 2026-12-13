# Inspecting draws

Run `python tools/draw_report.py ef-vulkan.log --all --ib fa04a7b6` to filter the existing two-frame samples by an example EFMI index hash. Each sampled line aggregates matching draws. The two counts refer to consecutive game frames, which may have several presentations.

## Optional capture

The runtime reads `ef-vulkan-hunting.ini` beside the active native DLL at launch and on F10. There is no capture by default. A minimal file looks like this.

```ini
[hunting]
enabled=1
frames=1
```

Press **Ctrl+F8** while the game has focus to record the next one to four game frames. A frame has a limit of 4,096 records or approximately 4 MiB. Check `dropped` in the frame header before drawing conclusions. Opaque GPU-generated indirect commands remain on the original path. The capture describes the game's incoming draw bindings, before Mod substitutions. It contains no screen images, text strings, raw vertex data or GPU addresses.

To narrow the capture, add any combination of `ib`, `vs`, `ps` (hexadecimal CRC32C) and `count`, `first`, `start` (decimal). The last field is the first instance. An exact filter using either `ib` + `count` + `first` or `vs` + `ps` + `count` also enables a temporary skip. Hold **Ctrl+F9** to omit matching draws while focused. Release the keys to restore normal drawing on the next game frame. Set `enabled=0` or remove the file and press F10 to disable hunting.

## Resource bindings

An indirect indexed draw can be resolved from inline updates, fills or copies of known bytes in the same recording. A later overwrite of a copy source does not affect the copy. The same rule covers read-only vertex and uniform buffers. Stride padding between indirect commands can be absent. A gap in a required field, an unknown GPU write or a shader that depends on the multi-draw index keeps the original indirect command. The runtime never waits for GPU readback to infer these arguments.

```powershell
python tools/draw_report.py ef-vulkan.log --resources
python tools/draw_report.py ef-vulkan.log --frame 102 --image i55
python tools/draw_report.py ef-vulkan.log --image swap9 --trace --json
```

* `target0` through `target7` identify colour attachments. `target8` identifies depth or stencil.
* `pst1.5` identifies a fragment image at descriptor set 1, binding 5. `vsb0.2` identifies a vertex buffer descriptor at set 0, binding 2. The first descriptor in each binding is shown.
* Image entries use the order `image/extent/DXGI-format/mip/array-layer/hash`. A missing format or hash is shown as zero. Unresolved image views use a capture-local view number. Buffers use `buffer/offset/length`, followed by stride for vertex inputs.
* The frame header in JSON can include `presents`. Each entry identifies the swapchain generation, image, index, extent, Vulkan format, colour space and driver result. A `groupResult` applies to the whole present call and cannot confirm success for an individual chain. A missing entry leaves the final image unconfirmed.
* `--trace` walks back to the latest observed writer for each input in recording order. This helps locate candidate passes. It cannot establish submission order, load and blend dependencies, unseen writes, or the brightness of pixel values. An FP16 attachment alone cannot establish native HDR support.
