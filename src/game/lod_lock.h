#pragma once
#include <iosfwd>

namespace ef::lod {
// LOD0 lock: pins the game's own LOD selection of characters, NPCs,
// enemies and weapons to LOD0, so far models are posed, simulated and drawn
// with the full LOD0 mesh and skeleton. Packs need no lower-LOD sections.
// configure and report run on the render thread; the hooks run on the
// game's main thread.
void configure(bool enabled,std::ostream &log);
void on_frame();
void report(std::ostream &log);
}
