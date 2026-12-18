#pragma once
#include "patch.h"
#include <spirv-tools/libspirv.hpp>
#include <functional>
#include <map>
#include <set>

namespace ef {
struct FragmentSource {
    spvtools::SpirvTools tools;
    std::map<std::string,std::string> names;
    std::set<std::string> types;
    std::string text;
    bool glsl{},imageQuery{};
    FragmentSource(std::span<const u32> words,std::string &error);
};
bool fragment_header(std::span<const u32> words);
std::string fragment_types(const std::set<std::string> &defined={});
Patched validate_fragment(std::span<const u32> words,Patched result,std::string &error);
Patched rewrite_fragment(std::span<const u32> words,u32 set,
    const std::function<Patched(std::string &)> &rewrite,std::string &error,bool maskBinding=false);

struct MaterialCode {
    std::string globals,functions;
};
void add_cutout(MaterialCode &code,bool two,bool shadow=false);
void add_shadow_coverage(MaterialCode &code);
void add_emission(MaterialCode &code,bool two);
}
