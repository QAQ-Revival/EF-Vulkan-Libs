# EF-Vulkan-Libs roadmap

## Current work

* Validate complete characters across the roster, world, combat, shadows, reflections and cutscenes. Track every fallback by index region and shader layout.
* Reduce queue waits and repeat uploads for animated meshes. Check the game frame time independently of generated images, resource lifetime and memory pressure after F10.
* Verify keyboard, pointer and controller menu navigation, saved selections, material routes, shader variants and compositing. Compare in-game results with the existing EFMI baseline.

## Later — per-character LOD0 lock

The author should be able to maintain a single high-detail replacement mesh for each component. Players should be able to opt in per character and return to normal distance-based selection.

* Identify lower-detail game draws by their own index and vertex regions, instance and pass. Keep their original LOD as the source for bone and material lookup. Route the chosen component to its LOD0 replacement where the mapping is known.
* Map lower-detail bone tables to the high-detail skeleton. Retain the right transforms, morphs, material slots, instance offsets and motion history for every pass. Avoid replacing an unrelated actor that shares a buffer or a hash.
* Handle components that disappear completely at a distance. A missing draw or missing pose data may require additional mapping. Fall back to the safe original or current LOD and report why when LOD0 cannot be reconstructed.
* Keep the lock independent of user INIs and existing saved outfits. Never require the author to ship separate LOD1, LOD2 or LOD3 replacement buffers.

Acceptance requires one LOD0-only test outfit, two simultaneous instances, a camera sweep through all available LOD thresholds, roster and world transitions, shadows, motion and changes of outfit. Check for gaps, double draws, pose discontinuities, memory growth and frame-time regressions. Disabling the option must restore ordinary LOD selection.
