#include "vertex_passthrough.h"
#include "vertex_uv_edit.h"
#include <spirv-tools/libspirv.hpp>
#include <spirv/unified1/spirv.h>
#include <algorithm>
#include <bitset>
#include <unordered_map>

namespace ef {
namespace {
using Formats=decltype(Interface::inputFormat);
constexpr auto uv=VK_FORMAT_R32G32_SFLOAT;
bool without(const Formats &from,const Formats &to,u32 skip) {
    if (skip>=from.size() || from[skip]!=uv || to.back()) return false;
    for (u32 i=0;i+1<from.size();++i)
        if (from[i+(i>=skip)]!=to[i] || (!to[i] && to[i+1])) return false;
    return true;
}
bool provides(const Formats &actual,const Formats &required) {
    bool used=false;
    for (size_t i=0;i<required.size();++i) if (required[i]) {
        if (actual[i]!=required[i]) return false;
        used=true;
    }
    return used;
}
struct Port {u32 id,location;};
struct Move {Port in,out;u32 value;size_t store;};
struct Flow {
    shader::PortMap inputs,outputs;
    std::unordered_map<u32,u32> stores;
    std::bitset<16> qualified;
    bool direct(const Move &m) const {
        auto count=stores.find(m.out.id);
        return count!=stores.end() && count->second==1 && !qualified[m.out.location];
    }
    std::bitset<16> squared;
    std::vector<Move> copies;
    bool read(std::span<const u32> w) {
        if (w.size()<6 || w[0]!=SpvMagicNumber) return false;
        std::unordered_map<u32,u32> locations,loads;
        std::vector<u32> decorations;
        unsigned entries=0;
        for (size_t i=5;i<w.size();) {
            auto n=w[i]>>16,op=w[i]&65535;
            if (!n || n>w.size()-i) return false;
            const auto *p=w.data()+i;
            if (op==SpvOpEntryPoint) {
                if (++entries!=1 || n<5 || p[1]!=SpvExecutionModelVertex) return false;
            } else if (op==SpvOpDecorate && n>=3) {
                if (p[2]==SpvDecorationFlat || p[2]==SpvDecorationNoPerspective ||
                    p[2]==SpvDecorationCentroid || p[2]==SpvDecorationSample) decorations.push_back(p[1]);
                if (p[2]==SpvDecorationComponent || p[2]==SpvDecorationIndex) return false;
                if (p[2]==SpvDecorationLocation && (n!=4 || p[3]>=16 || !locations.emplace(p[1],p[3]).second)) return false;
            } else if (op==SpvOpVariable && n>=4 && locations.contains(p[2])) {
                if (p[3]==SpvStorageClassInput) inputs.emplace(p[2],locations.at(p[2]));
                else if (p[3]==SpvStorageClassOutput) outputs.emplace(p[2],locations.at(p[2]));
            } else if ((op==SpvOpAccessChain || op==SpvOpInBoundsAccessChain || op==SpvOpCopyObject ||
                        op==SpvOpPtrAccessChain || op==SpvOpInBoundsPtrAccessChain) && n>=4 && outputs.contains(p[3])) {
                qualified.set(outputs.at(p[3]));
            } else if ((op==SpvOpCopyMemory || op==SpvOpCopyMemorySized) && n>=3 && outputs.contains(p[1])) {
                qualified.set(outputs.at(p[1]));
            } else if (op==SpvOpFunctionCall && n>=5) {
                for (u32 j=4;j<n;++j) if (outputs.contains(p[j])) qualified.set(outputs.at(p[j]));
            } else if (op==SpvOpLoad && n==4 && inputs.contains(p[3])) {
                loads.emplace(p[2],p[3]);
            } else if (op==SpvOpDot && n==5 && p[3]==p[4] && loads.contains(p[3])) {
                squared.set(inputs.at(loads.at(p[3])));
            } else if (op==SpvOpStore && n>=3 && outputs.contains(p[1])) {
                ++stores[p[1]];
                if (n!=3 || !loads.contains(p[2])) {i+=n;continue;}
                const u32 src=loads.at(p[2]);
                copies.push_back({{src,inputs.at(src)},{p[1],outputs.at(p[1])},p[2],i});
            }
            i+=n;
        }
        for (auto id:decorations) if (outputs.contains(id)) qualified.set(outputs.at(id));
        return entries==1 && locations.size()==inputs.size()+outputs.size();
    }
};

// Remove just a single load and store. Any other use of a removed ID
// (another load, arithmetic, interpolation qualifiers, pointer aliases)
// remains in place and causes the mandatory SPIR-V validation to fail.
std::vector<u32> project(const std::vector<u32> &w,const Flow &flow,const Move &m) {
    std::vector<u32> result(w.begin(),w.begin()+5);
    result.reserve(w.size());
    auto erased=[&](u32 id){return id==m.in.id || id==m.out.id || id==m.value;};
    for (size_t i=5;i<w.size();) {
        const auto *p=w.data()+i;
        const auto n=p[0]>>16,op=p[0]&65535;
        if (op==SpvOpEntryPoint) {
            u32 first=3;
            while (first<n && (p[first]>>24)) ++first;
            if (++first>n) return {};
            const auto start=result.size();
            result.insert(result.end(),p,p+first);
            for (auto j=first;j<n;++j) if (!erased(p[j])) result.push_back(p[j]);
            if (result.size()-start+2!=n) return {};
            result[start]=((n-2)<<16)|op;
        } else if (op==SpvOpDecorate && n==4 && p[2]==SpvDecorationLocation) {
            if (!erased(p[1])) {
                const u32 skip=flow.inputs.contains(p[1])?m.in.location:m.out.location;
                result.insert(result.end(),p,p+n);
                if (p[3]>skip) --result.back();
            }
        } else if (i!=m.store && !(op==SpvOpName && n>=3 && erased(p[1])) &&
                   !(op==SpvOpVariable && n==4 && erased(p[2])) &&
                   !(op==SpvOpLoad && n==4 && p[2]==m.value)) {
            result.insert(result.end(),p,p+n);
        }
        i+=n;
    }
    return result;
}

// Keep the exact game attribute declarations. Both interfaces must use the
// surviving vec2 in a dot(v,v), distinguishing the normal from the spare UV.
bool attributes(const VkPipelineVertexInputStateCreateInfo &v,const Formats &formats,u32 normal) {
    if (v.pNext || !v.pVertexAttributeDescriptions || !v.pVertexBindingDescriptions ||
        v.vertexAttributeDescriptionCount!=std::count_if(formats.begin(),formats.end(),[](auto f){return f!=0;}))
        return false;
    std::bitset<16> seen;
    for (u32 i=0;i<v.vertexAttributeDescriptionCount;++i) {
        const auto &a=v.pVertexAttributeDescriptions[i];
        if (a.location>=formats.size() || !formats[a.location] || seen.test(a.location)) return false;
        seen.set(a.location);
        if (a.location!=normal) continue;
        if (a.format!=VK_FORMAT_R16G16_SFLOAT && a.format!=VK_FORMAT_R32G32_SFLOAT &&
            a.format!=VK_FORMAT_R16G16_SNORM && a.format!=VK_FORMAT_R16G16_UNORM &&
            a.format!=VK_FORMAT_R8G8B8A8_SNORM && a.format!=VK_FORMAT_R8G8B8A8_UNORM) return false;
        auto bindings=std::span(v.pVertexBindingDescriptions,v.vertexBindingDescriptionCount);
        if (std::none_of(bindings.begin(),bindings.end(),[&](const auto &b) {
            return b.binding==a.binding && b.inputRate==VK_VERTEX_INPUT_RATE_VERTEX;
        })) return false;
    }
    return seen.test(normal);
}
}

bool forwards_uv(std::span<const u32> words,u32 input,u32 output) {
    Flow f;
    if (!f.read(words)) return false;
    return std::any_of(f.copies.begin(),f.copies.end(),[&](const auto &copy) {
        return copy.in.location==input && copy.out.location==output && f.direct(copy);
    });
}

std::optional<GraphicsSource> project_vertex_uv(const GraphicsSource &source,const Interface &vertex,
    const Interface &pixel,std::span<const u32> game,const VkPipelineVertexInputStateCreateInfo &input,const char **reason) {
    auto step=[reason](const char *name){if (reason) *reason=name;};
    step("stage");
    const auto &s=source.reflection;
    if (s.stage!=VK_SHADER_STAGE_VERTEX_BIT || !s.position || !vertex.position || s.complexIO ||
        vertex.instanceIndex!=s.instanceIndex || vertex.drawIndex!=s.drawIndex ||
        !graphics_varyings(vertex,pixel)) return {};
    Flow replacement,original;
    step("ports");
    if (!replacement.read(source.words) || !original.read(game)) return {};
    step("shape");
    const Move *chosen=nullptr;
    for (const auto &m:replacement.copies) {
        const auto k=m.in.location;
        if (k+1>=s.inputFormat.size() || !without(s.inputFormat,vertex.inputFormat,k) ||
            !replacement.direct(m) || s.outputFormat[m.out.location]!=uv ||
            vertex.inputFormat[k]!=uv || vertex.outputFormat[m.out.location]==uv) continue;
        step("normal");
        if (!replacement.squared[k+1] || !original.squared[k]) continue;
        step("attribute");
        if (!attributes(input,vertex.inputFormat,k)) continue;
        if (chosen) {step("ambiguous");return {};}
        chosen=&m;
    }
    GraphicsSource result;
    if (chosen) {
        step("live-uv");
        result.words=project(source.words,replacement,*chosen);
    } else {
        // On the longer game layout the fragment may consume an extra
        // coordinate. Prove its input and output from the original VS.
        const Move *path=nullptr;
        std::optional<u32> old;
        for (const auto &m:original.copies) {
            const auto k=m.in.location,dst=m.out.location;
            if (k+1>=s.inputFormat.size() || vertex.inputFormat[k]!=uv ||
                vertex.inputFormat[k+1]!=uv || vertex.outputFormat[dst]!=uv ||
                pixel.inputFormat[dst]!=uv || !original.direct(m) || !original.squared[k+1] ||
                !attributes(input,vertex.inputFormat,k) || !attributes(input,vertex.inputFormat,k+1)) continue;
            std::optional<u32> location;
            if (s.inputFormat==vertex.inputFormat) {
                if (!replacement.squared[k+1]) continue;
                for (const auto &copy:replacement.copies) if (copy.in.location==k) {
                    if (location || !replacement.direct(copy) || s.outputFormat[copy.out.location]!=uv) return {};
                    location=copy.out.location;
                }
                if (!location || *location==dst) continue;
            } else if (!without(vertex.inputFormat,s.inputFormat,k) || !replacement.squared[k]) continue;
            if (path) {step("ambiguous");return {};}
            path=&m;old=location;
        }
        if (!path) return {};
        step(old?"uv-order":"uv-insert");
        result.words=shader::forward_uv(source.words,replacement.inputs,replacement.outputs,
                                       path->in.location,path->out.location,old);
    }
    if (result.words.empty() || !spvtools::SpirvTools(SPV_ENV_VULKAN_1_1).Validate(result.words)) return {};
    result.reflection=reflect(result.words);
    step("varyings");
    const auto &io=result.reflection;
    if (!io.position || io.inputFormat!=vertex.inputFormat || !provides(io.outputFormat,vertex.outputFormat) ||
        !graphics_varyings(io,pixel)) return {};
    step("projected");
    return result;
}
}
