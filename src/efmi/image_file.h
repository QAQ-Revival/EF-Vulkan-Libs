#pragma once
#include "resources.h"
#include <fstream>

namespace ef {
struct ImageFile {
    u32 width{},height{},mips=1,dxgi{};
    bool dds{};
};
// Leave the stream at the first DDS mip. WIC decodes RGBA only when
// requested. Both paths report the same format to scripts and uploads.
bool open_image(const std::filesystem::path &file,std::ifstream &stream,ImageFile &info,Bytes *pixels=nullptr);
}
