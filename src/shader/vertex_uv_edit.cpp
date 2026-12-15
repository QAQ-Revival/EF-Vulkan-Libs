#include "vertex_uv_edit.h"
#include "fragment.h"
#include <spirv-tools/libspirv.hpp>
#include <spirv/unified1/spirv.h>

namespace ef::shader {
namespace {
// The shader has already passed the single-entry port scan. Only an
// existing float2 input/output type pair can be used for a new varying.
struct Pair {
    u32 type{},in{},out{},main{};
    size_t entry{},types{},function{},exit{};

    bool locate(std::span<const u32> words) {
        u32 scalar=0,active=0;
        for (size_t i=5;i<words.size();i+=words[i]>>16) {
            const auto p=words.data()+i;
            const auto n=p[0]>>16,op=p[0]&65535;
            if (!n || n>words.size()-i) return false;
            if (op==SpvOpEntryPoint && n>=5) {entry=i;main=p[2];}
            if (!types && op>=SpvOpTypeVoid && op<=SpvOpTypeForwardPointer) types=i;
            if (op==SpvOpTypeFloat && n==3 && p[2]==32) scalar=p[1];
            if (op==SpvOpTypeVector && n==4 && p[2]==scalar && p[3]==2) type=p[1];
            if (op==SpvOpTypePointer && n==4 && p[3]==type) {
                if (p[2]==SpvStorageClassInput) in=p[1];
                if (p[2]==SpvStorageClassOutput) out=p[1];
            }
            if (op==SpvOpFunction && n==5) {
                if (!function) function=i;
                active=p[2];
            }
            if (op==SpvOpFunctionEnd) active=0;
            if (active && active==main && op==SpvOpReturn) {
                if (exit) return false;
                exit=i;
            }
        }
        return main && entry && entry<types && types<function && function<exit && type && in;
    }
};
}

// Reinsert a proven direct UV path, preserving all existing variables,
// or move the path already present in the override to the game's slot.
std::vector<u32> forward_uv(std::span<const u32> words,const PortMap &inputs,const PortMap &outputs,
                            u32 in,u32 out,std::optional<u32> oldOutput) {
    const bool insert=!oldOutput;
    Pair pair;
    if (words.size()<6 || !words[3] || words[3]>=kDefaultMaxIdBound-3 ||
        (insert && (!pair.locate(words) || !pair.out))) return {};
    const u32 newIn=words[3],newOut=words[3]+1,value=words[3]+2;
    std::vector<u32> result(words.begin(),words.begin()+5);
    if (insert) result[3]+=3;
    result.reserve(words.size()+28);
    for (size_t i=5;i<words.size();) {
        const u32 n=words[i]>>16,op=words[i]&65535;
        if (!n || n>words.size()-i) return {};
        if (i==pair.types) result.insert(result.end(),{
            (4u<<16)|SpvOpDecorate,newIn,SpvDecorationLocation,in,
            (4u<<16)|SpvOpDecorate,newOut,SpvDecorationLocation,out});
        if (i==pair.function) result.insert(result.end(),{
            (4u<<16)|SpvOpVariable,pair.in,newIn,SpvStorageClassInput,
            (4u<<16)|SpvOpVariable,pair.out,newOut,SpvStorageClassOutput});
        if (i==pair.exit) result.insert(result.end(),{
            (4u<<16)|SpvOpLoad,pair.type,value,newIn,(3u<<16)|SpvOpStore,newOut,value});
        auto at=result.size();
        result.insert(result.end(),words.begin()+i,words.begin()+i+n);
        if (i==pair.entry) {
            if (n>65533) return {};
            result[at]+=2u<<16;
            result.insert(result.end(),{newIn,newOut});
        }
        if (op==SpvOpDecorate && n==4 && words[i+2]==SpvDecorationLocation) {
            auto &loc=result.back();
            if (inputs.contains(words[i+1])) {
                if (insert && loc>=in) ++loc;
            } else if (outputs.contains(words[i+1])) {
                if (insert) {if (loc>=out) ++loc;}
                else if (loc==*oldOutput) loc=out;
                else if (loc>*oldOutput && loc<=out) --loc;
                else if (loc<*oldOutput && loc>=out) ++loc;
            }
            if (loc>=16) return {};
        }
        i+=n;
    }
    return result;
}
std::vector<u32> expose_uv(std::span<const u32> words,u32 input,u32 output) {
    Pair pair;
    if (!fragment_header(words) || !words[3] || words[3]>=kDefaultMaxIdBound-3 ||
        !pair.locate(words) || (words[pair.entry]>>16)==65535) return {};
    u32 source=0;
    std::unordered_map<u32,u32> locations;
    for (size_t i=5;i<pair.function;i+=words[i]>>16) {
        const auto *p=words.data()+i;
        const auto op=p[0]&65535,n=p[0]>>16;
        if (op==SpvOpDecorate && n>=3) {
            if (p[2]==SpvDecorationLocation && n==4) locations[p[1]]=p[3];
            if (p[2]==SpvDecorationIndex || p[2]==SpvDecorationComponent) return {};
        }
        if (op!=SpvOpVariable || n!=4 || !locations.contains(p[2])) continue;
        if (p[3]==SpvStorageClassOutput && locations[p[2]]==output) return {};
        if (p[3]==SpvStorageClassInput && locations[p[2]]==input) {
            if (p[1]!=pair.in || source) return {};
            source=p[2];
        }
    }
    if (!source) return {};
    const u32 target=words[3],value=target+1;
    size_t cursor=0;
    std::vector<u32> result;
    result.reserve(words.size()+20);
    auto copy=[&](size_t end) {
        result.insert(result.end(),words.begin()+cursor,words.begin()+end);
        cursor=end;
    };
    copy(pair.entry+(words[pair.entry]>>16));
    result[pair.entry]+=1u<<16;
    result.push_back(target);
    copy(pair.types);
    result.insert(result.end(),{(4u<<16)|SpvOpDecorate,target,SpvDecorationLocation,output});
    copy(pair.function);
    result[3]+=2;
    if (!pair.out) {
        pair.out=result[3]++;
        result.insert(result.end(),{(4u<<16)|SpvOpTypePointer,pair.out,SpvStorageClassOutput,pair.type});
    }
    result.insert(result.end(),{(4u<<16)|SpvOpVariable,pair.out,target,SpvStorageClassOutput});
    copy(pair.exit);
    result.insert(result.end(),{(4u<<16)|SpvOpLoad,pair.type,value,source,(3u<<16)|SpvOpStore,target,value});
    copy(words.size());
    std::string error;
    return validate_fragment(words,{std::move(result),1},error).words;
}
} // namespace ef::shader
