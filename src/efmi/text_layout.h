#pragma once
#include "resources.h"

namespace ef {
using GlyphWidths=std::array<unsigned char,128>;
// Extract the advance row for each 16-character block of the 256x96 atlas.
// The caller validates the source image and channel mapping.
GlyphWidths glyph_widths(const unsigned char *rgba,u32 red);
bool layout_text(Compute &cs,const GlyphWidths &widths);
}
