#pragma once
#include "settings.h"
#include <iosfwd>

namespace ef {class Scripts;struct Frame;}
namespace ef::uid {
// Settings and diagnostics are exchanged with the render thread. Only
// the callbacks on the game UI thread can inspect or update a label.
void configure(const std::filesystem::path &base,const Scripts &scripts,std::ostream &log);
void sample_hud(const Frame &input);
bool hud_hidden() noexcept;
void on_frame();
void suspend();
void report(std::ostream &log);
Settings confirmed() noexcept;
}
