#pragma once
#include <filesystem>
#include <iosfwd>

namespace ef::uid {
// Settings and diagnostics are exchanged with the render thread. Only
// the callbacks on the game UI thread can inspect or update a label.
void configure(const std::filesystem::path &base,std::ostream &log);
void on_frame();
void suspend();
void report(std::ostream &log);
unsigned controlled() noexcept;
}
