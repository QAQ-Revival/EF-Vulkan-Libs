#pragma once
#include <filesystem>
#include <iosfwd>

namespace ef {
class Scripts;
namespace camera {
// Free camera: after the game has placed its main camera for the frame,
// adds a key-controlled move, turn, roll and zoom in the engine itself, so
// culling, history matrices and motion vectors follow the new view.
// configure, on_frame and report run on the render thread; the hooks and
// all camera writes run on the game's main thread.
void configure(const std::filesystem::path &base,const Scripts &scripts,std::ostream &log);
void on_frame();
void report(std::ostream &log);
}
}
