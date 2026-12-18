#include "predicates.h"
#include "regex.h"
#include <algorithm>

namespace ef {
namespace {
std::string_view components(VkFormat format) {
    switch (format) {
    case VK_FORMAT_R32_SFLOAT:case VK_FORMAT_R32_UINT:case VK_FORMAT_R32_SINT:return "x";
    case VK_FORMAT_R32G32_SFLOAT:case VK_FORMAT_R32G32_UINT:case VK_FORMAT_R32G32_SINT:return "xy";
    case VK_FORMAT_R32G32B32_SFLOAT:case VK_FORMAT_R32G32B32_UINT:case VK_FORMAT_R32G32B32_SINT:return "xyz";
    case VK_FORMAT_R32G32B32A32_SFLOAT:case VK_FORMAT_R32G32B32A32_UINT:case VK_FORMAT_R32G32B32A32_SINT:return "xyzw";
    default:return {};
    }
}

bool matches(const Interface &s,const VertexSignature &pattern) {
    if (s.stage!=VK_SHADER_STAGE_VERTEX_BIT || !s.position || !s.instanceIndex || s.complexIO ||
        s.cb.empty() || s.cb.size()<pattern.indexed.size() ||
        (!pattern.allowMore && s.cb.size()!=pattern.indexed.size()) || s.t.empty()) return false;
    const auto &first=s.t.front();
    if (first.type!=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER || !first.stride || first.descriptors!=1 || !first.readOnly)
        return false;
    for (size_t i=0;i<s.cb.size();++i) {
        if (!s.cb[i].size || s.cb[i].descriptors!=1) return false;
        if (i<pattern.indexed.size() && pattern.indexed[i]!=s.cb[i].indexed) return false;
    }
    if (std::none_of(s.inputFormat.begin(),s.inputFormat.end(),[](auto f){return !components(f).empty();}))
        return false;
    if (pattern.widths.size()>s.outputFormat.size()) return false;
    for (size_t i=0;i<s.outputFormat.size();++i) {
        if (i<pattern.widths.size()) {
            if (components(s.outputFormat[i]).size()!=pattern.widths[i]) return false;
        } else if (s.outputFormat[i]!=VK_FORMAT_UNDEFINED) return false;
    }
    return true;
}

}

bool translucent_lighting(const Interface &vs,const Interface &ps) {
    if (ps.stage!=VK_SHADER_STAGE_FRAGMENT_BIT || !ps.uv0 || !ps.color0 || ps.complexIO ||
        (ps.outputs!=1 && ps.outputs!=3) || vs.outputFormat[0]!=VK_FORMAT_R32G32_SFLOAT) return false;
    // The two skinned forward passes export different varyings before the
    // final scalar. Outlines and depth-only passes use shorter interfaces.
    static const VertexSignature cloth{{2,3,3,4,3,3,3,3,1},{},true};
    static const VertexSignature skin{{2,3,3,4,3,3,3,4,3,1},{},true};
    return matches(vs,cloth) || matches(vs,skin);
}

bool translucent_shadow(const Interface &vs,const Interface &ps) {
    // The camera depth pass can expose identical varyings. The light pass
    // indexes its instances through CB1 and reads a fixed transform in CB2.
    static const VertexSignature signature{{2,3,3,3,3,1},{false,true,false},true};
    return !ps.outputs && !ps.complexIO && vs.outputFormat[0]==VK_FORMAT_R32G32_SFLOAT &&
        vs.outputFormat[5]==VK_FORMAT_R32_UINT && matches(vs,signature);
}

static bool matches_fade(const Interface &ps,FadeRule::Scope guard) {
    if (!ps.cameraFade || ps.stage!=VK_SHADER_STAGE_FRAGMENT_BIT || ps.complexIO) return false;
    if (guard==FadeRule::Depth) return ps.outputs==0;
    if (ps.outputs!=1 || ps.cb.empty()) return false;
    if (guard==FadeRule::Volume) return ps.sampled3D;
    if (!ps.color0) return false;
    if (guard==FadeRule::Flat) return ps.flatInput;
    return ps.linearXYZ && ps.fragCoord && std::any_of(ps.t.begin(),ps.t.end(),[](const auto &r) {
        return r.type==VK_DESCRIPTOR_TYPE_STORAGE_BUFFER && r.stride && r.readOnly;
    });
}

bool fade_family(const Interface &ps) {
    return matches_fade(ps,FadeRule::Depth) || matches_fade(ps,FadeRule::Flat) ||
           matches_fade(ps,FadeRule::Structured);
}

// Expose only the declaration evidence available from reflection. A
// missing declaration must never be inferred from a neighbouring slot.
std::string shader_declarations(const Interface &s,bool pixelInputs,std::span<const u32> code) {
    std::string text=s.stage==VK_SHADER_STAGE_VERTEX_BIT?"vs_5_0\n":"ps_5_0\n";
    for (u32 i=0;i<s.cb.size();++i) {
        auto &r=s.cb[i];
        if (!r.size || r.descriptors!=1) continue;
        text+="dcl_constantbuffer CB"+std::to_string(i)+"["+std::to_string((r.size+15)/16)+"], ";
        text+=r.indexed?"dynamicIndexed\n":"immediateIndexed\n";
    }
    for (u32 i=0;i<s.t.size();++i) {
        auto &r=s.t[i];
        if (r.descriptors!=1) continue;
        if (r.type==VK_DESCRIPTOR_TYPE_STORAGE_BUFFER) {
            if (r.stride && r.readOnly)
                text+="dcl_resource_structured t"+std::to_string(i)+", "+std::to_string(r.stride)+"\n";
            continue;
        }
        // A multisample declaration also requires the sample count. SPIR-V
        // only distinguishes single-sample from multisample here.
        static constexpr std::string_view resources[]={"","buffer","texture1d","texture1darray","texture2d",
            "texture2darray","","","texture3d","texturecube","texturecubearray"};
        const auto dim=r.dimension();
        if (dim>=std::size(resources) || resources[dim].empty()) continue;
        text+="dcl_resource_";
        text+=resources[dim];
        text+=r.uintImage?" (uint,uint,uint,uint) t":r.sintImage?" (sint,sint,sint,sint) t":" (float,float,float,float) t";
        text+=std::to_string(i)+"\n";
    }
    if (pixelInputs && !code.empty()) {
        auto declarations=pixel_inputs(s,code);
        if (!declarations) return {};
        text+=*declarations;
    } else if (pixelInputs && s.stage==VK_SHADER_STAGE_FRAGMENT_BIT && !s.complexIO) {
        for (u32 i=0;i<s.inputFormat.size();++i) {
            auto f=s.inputFormat[i];
            if (f!=VK_FORMAT_R32G32_SFLOAT && f!=VK_FORMAT_R32G32B32A32_SFLOAT) continue;
            text+="dcl_input_ps linear v"+std::to_string(i+1)+"."+std::string(components(f))+"\n";
        }
    }
    if (s.stage==VK_SHADER_STAGE_FRAGMENT_BIT && !s.complexIO)
        for (u32 i=0;i<s.outputFormat.size();++i) {
            const auto mask=components(s.outputFormat[i]);
            if (!mask.empty()) text+="dcl_output o"+std::to_string(i)+"."+std::string(mask)+"\n";
        }
    return text;
}

static std::string vertex_declarations(const Interface &vs) {
    if (!vs.position || vs.complexIO) return {};
    auto result=shader_declarations(vs);
    for (u32 i=0;i<vs.inputFormat.size();++i) {
        auto width=components(vs.inputFormat[i]);
        if (!width.empty()) result+="dcl_input v"+std::to_string(i)+"."+std::string(width)+"\n";
    }
    result+="dcl_output_siv o0.xyzw, position\n";
    for (u32 i=0;i<vs.outputFormat.size();++i) {
        auto width=components(vs.outputFormat[i]);
        if (!width.empty()) result+="dcl_output o"+std::to_string(i+1)+"."+std::string(width)+"\n";
    }
    return result;
}

ShaderMatches match_declarations(const Interface &vs,const Interface &ps,std::span<const ShaderPredicate> rules,
                                 std::span<const TextureSample> samples,ShadowSample single,std::span<const u32> pixelCode) {
    ShaderMatches result;
    for (bool vertex:{true,false}) {
        const auto &shader=vertex?vs:ps;
        if (shader.stage!=(vertex?VK_SHADER_STAGE_VERTEX_BIT:VK_SHADER_STAGE_FRAGMENT_BIT)) continue;
        std::string evidence,vertexHeader;
        std::optional<std::string> inputHeader;
        auto &filter=vertex?result.vertex:result.pixel;
        bool callbacks=false;
        for (const auto &rule:rules) {
            if (!(vertex?rule.vertex:rule.pixel)) continue;
            if (rule.normal) {
                if (!vertex) continue;
                if (vertexHeader.empty()) vertexHeader=vertex_declarations(shader);
                if (!vertexHeader.empty() && apply_pattern(vertexHeader,rule.normal->header,{}))
                    result.normalChecks.emplace_back(rule.normal->parameter,rule.normal->value);
                continue;
            }
            if (rule.fade && (vertex || result.fade || !matches_fade(shader,rule.fade->scope))) continue;
            if (rule.single && (vertex || result.single || single.role!=rule.single->role ||
                single.slot<0 || size_t(single.slot)>=shader.t.size())) continue;
            if (rule.signature && !matches(shader,*rule.signature)) continue;
            if (rule.lodCopy && !shader.lodCopy) continue;
            if (rule.factor && std::none_of(shader.scalarProducts.begin(),shader.scalarProducts.end(),
                [&](float c){return c>=rule.factor->begin && c<rule.factor->end;})) continue;
            if (!std::all_of(rule.samples.begin(),rule.samples.end(),[&](const SampleCondition &condition) {
                for (auto sample:samples) {
                    if (sample.slot>=24) continue;
                    if (!sample.channels) return false;
                    if (sample.channels<condition.firstMin || sample.channels>condition.firstMax) continue;
                    return sample.channels>=condition.channelsMin && sample.channels<=condition.channelsMax &&
                           (condition.slot<0 || int(sample.slot)==condition.slot);
                }
                return false;
            })) continue;
            if (!rule.patterns.empty()) {
                auto *header=&evidence;
                if (rule.inputs) {
                    if (vertex || pixelCode.empty()) continue;
                    if (!inputHeader) inputHeader=shader_declarations(shader,true,pixelCode);
                    if (inputHeader->empty()) continue;
                    header=&*inputHeader;
                } else if (evidence.empty()) evidence=shader_declarations(shader);
                if (!std::all_of(rule.patterns.begin(),rule.patterns.end(),[&](const auto &pattern) {
                    return apply_pattern(*header,pattern,{});
                })) continue;
            }
            if (rule.filter && !filter) filter=rule.filter;
            if (rule.fade) result.fade=rule.fade;
            if (rule.single) {result.single=rule.single;result.shadowSlot=single.slot;}
            if (rule.compositePoint) {result.compositePoint=true;continue;}
            if (rule.commands.before || rule.commands.after) {
                callbacks=true;
                result.commands.push_back(rule.commands);
            }
        }
        if (callbacks && !filter) filter=1.f;
    }
    return result;
}
} // namespace ef
