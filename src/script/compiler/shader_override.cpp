#include "compiler.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdlib>

namespace ef::script {
void Compiler::load_shader_override(const Section &s,Id key,const fs::path &dir) {
    uint64_t hash{};
    std::optional<float> filter;
    unsigned share=0;
    bool scaled=false;
    auto reject=[&](const char *why) {
        ++program.stats.invalid;
        ++program.failures[string("shader override ")+why];
    };
    for (const auto &line:s.lines) {
        auto [name,raw]=pair_of(line);
        auto v=lower(raw);
        if (name=="hash") {
            take(v,"0x");
            if (hash || v.size()!=16) return reject("hash");
            auto parsed=std::from_chars(v.data(),v.data()+v.size(),hash,16);
            if (parsed.ec!=std::errc{} || parsed.ptr!=v.data()+v.size() || !hash) return reject("hash");
        } else if (name=="filter_index") {
            char *end{};
            auto value=std::strtof(v.c_str(),&end);
            if (end==v.c_str() || *end || !std::isfinite(value)) return reject("filter");
            filter=value;
        } else if (name=="allow_duplicate_hash") {
            if (v=="overrule") share=2;
            else if (v=="true" || v=="1") share=1;
            else if (v!="false" && v!="0") return reject("duplicate option");
        } else if (name=="only_when") {
            // The runtime skips the section before building the draw input.
            if (!native || v!="follow_scale") return reject("unsupported condition");
            scaled=program.stats.features.followScale=true;
        } else if (name=="depth_filter" || name=="model" || name=="disable_scissor" ||
                   name=="condition" || name.starts_with("match_")) {
            // An ignored condition could turn a scoped skip into a global one.
            return reject("unsupported condition");
        }
    }
    if (!hash) return reject("missing hash");
    const auto before=program.stats.invalid;
    compile(key,s,dir);
    program.lists.at(key).scaledOnly=scaled;
    const auto post=program.intern("#shaderpost"+std::to_string(program.stats.sections));
    compile(post,s,dir,true);
    auto &after=program.lists.at(post);
    if (std::any_of(after.code.begin(),after.code.end(),[](const auto &op){
        return op.op!=Op::Branch && op.op!=Op::Jump;
    })) program.lists.at(key).post=post;
    if (program.stats.invalid!=before) return;
    auto &group=program.shaderOverrides[hash];
    if (group.ids.empty()) group.share=share;
    else if (share==2 || group.share==2) group.share=2;
    else if (!share || !group.share) {
        ++program.stats.shaderConflicts;
        group.share=0;
    }
    if (filter) group.filter=*filter;
    group.ids.push_back(key);
    ++program.stats.shaderOverrides;
}
}
