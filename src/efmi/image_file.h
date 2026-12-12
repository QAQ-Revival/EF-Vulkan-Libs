#pragma once
#include "resources.h"
#include <fstream>

namespace ef {
struct ImageFile {
    u32 width{},height{},mips=1,dxgi{};
    bool dds{};
};
using PixelDestination=std::function<std::span<unsigned char>(size_t)>;
// Leave the stream at the first DDS mip. WIC decodes RGBA only when
// requested. Both paths report the same format to scripts and uploads.
bool open_image(const std::filesystem::path &file,std::ifstream &stream,ImageFile &info,const PixelDestination &pixels={});
}
