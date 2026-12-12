#include "shader.h"
#include <spirv_reflect.h>
#include <glslang/Public/ShaderLang.h>
#include <glslang/Public/ResourceLimits.h>
#include <SPIRV/GlslangToSpv.h>
#include <spirv-tools/optimizer.hpp>
#include <algorithm>
#include <mutex>
#include <regex>

namespace ef {
namespace {
// A DX structured element can be tightly packed while its SPIR-V array
// requires tail padding. Only expand records whose fields remain contiguous.
u32 packed_stride(const SpvReflectBlockVariable &element) {
    if (!element.member_count) {
        if (element.numeric.matrix.column_count) return 0;
        return element.numeric.scalar.width/8*std::max(1u,element.numeric.vector.component_count);
    }
    u32 end=0;
    for (u32 i=0;i<element.member_count;++i) {
        const auto &field=element.members[i];
        if (field.offset!=end || !field.size) return 0;
        end+=field.size;
    }
    return end;
}

// EFMI uses two sizes for one uniform binding. A resource copy needs the
// whole block. A shader test counts float4 registers up to the last access,
// including only the used prefix of the final dynamically indexed record.
struct Accesses {
    std::unordered_map<u32,u32> constants;
    std::unordered_map<u32,std::vector<std::span<const u32>>> chains;
    std::unordered_set<u32> loaded;
    void add(std::span<const u32> instruction) {
        const auto opcode=instruction.front()&0xffff;
        if (instruction.size()<4) return;
        if (opcode==SpvOpConstant) constants[instruction[2]]=instruction[3];
        else if (opcode==SpvOpAccessChain || opcode==SpvOpInBoundsAccessChain)
            chains[instruction[3]].push_back(instruction.subspan(4));
        else if (opcode==SpvOpLoad) loaded.insert(instruction[3]);
    }
    void describe(const SpvReflectDescriptorBinding &binding,Register &r) const {
        if (loaded.contains(binding.spirv_id)) r.used=r.size;
        auto list=chains.find(binding.spirv_id);
        if (list==chains.end()) {if (binding.accessed) r.used=r.size;return;}
        for(auto path:list->second) {
            const SpvReflectBlockVariable *node=&binding.block;
            size_t offset=0;
            u32 bytes=r.size;
            size_t depth=0;
            for(auto index:path) {
                auto n=constants.find(index);
                if (depth<node->array.dims_count) {
                    auto count=node->array.dims[depth++];
                    if (!count || !node->array.stride) break;
                    if (n==constants.end()) r.indexed=true;
                    auto element=n==constants.end()?count-1:n->second;
                    if (element>=count) break;
                    bytes=node->array.stride;
                    offset+=size_t(bytes)*element;
                } else if (node->member_count && n!=constants.end() && n->second<node->member_count) {
                    node=node->members+n->second;
                    offset+=node->offset;
                    bytes=node->size;
                    depth=0;
                } else break;
            }
            r.used=std::max(r.used,u32(std::min<size_t>(offset+bytes,r.size)));
        }
    }
};
}
Interface reflect(std::span<const u32> words) {
    Interface out;
    SpvReflectShaderModule module{};
    if (spvReflectCreateShaderModule(words.size_bytes(),words.data(),&module)!=SPV_REFLECT_RESULT_SUCCESS) return out;
    bool deterministic=module.shader_stage==SPV_REFLECT_SHADER_STAGE_COMPUTE_BIT;
    for (u32 i=0;i<module.output_variable_count;++i) {
        auto location=module.output_variables[i]->location;
        if (location<8) out.outputs|=1u<<location;
    }
    // Descriptor binding numbers need not follow the order of the shader's
    // declarations. EFMI addresses CBs and views by declaration order.
    std::unordered_map<u32,size_t> order;
    std::unordered_map<u32,bool> unsignedType;
    std::unordered_map<u32,u32> source;
    std::vector<u32> samples;
    Accesses access;
    for (size_t pos=5;pos<words.size();) {
        auto n=words[pos]>>16;
        if (!n || n>words.size()-pos) break;
        access.add(words.subspan(pos,n));
        if ((words[pos]&65535)==SpvOpVariable && n>=4) order.emplace(words[pos+2],pos);
        // Follow a sampled operand through loads and combined samplers
        // back to its descriptor variable. Shader declarations alone
        // include resources never used by the current game pass.
        const u32 op=words[pos]&65535;
        if (deterministic && ((op==SpvOpCapability && n>=2 && words[pos+1]!=SpvCapabilityShader) ||
            (op>=SpvOpAtomicLoad && op<=SpvOpAtomicXor) || op==SpvOpControlBarrier ||
            op==SpvOpMemoryBarrier || op==SpvOpAtomicFlagTestAndSet || op==SpvOpAtomicFlagClear ||
            (op==SpvOpVariable && n>=4 && words[pos+3]==SpvStorageClassWorkgroup))) deterministic=false;
        if (n>=4) {
            auto origin=[&](u32 id){auto it=source.find(id);return it==source.end()?id:it->second;};
            if (op==SpvOpLoad || op==SpvOpSampledImage || op==SpvOpImage || op==SpvOpCopyObject ||
                op==SpvOpAccessChain || op==SpvOpInBoundsAccessChain) source[words[pos+2]]=origin(words[pos+3]);
            if (op>=SpvOpImageSampleImplicitLod && op<=SpvOpImageDrefGather) {
                auto id=origin(words[pos+3]);
                if (std::find(samples.begin(),samples.end(),id)==samples.end()) samples.push_back(id);
            }
        }
        switch(words[pos]&65535) {
        case SpvOpTypeInt: if(n>=4) unsignedType[words[pos+1]]=words[pos+3]==0; break;
        case SpvOpTypeImage: if(n>=3) unsignedType[words[pos+1]]=unsignedType[words[pos+2]]; break;
        case SpvOpTypePointer: if(n>=4) unsignedType[words[pos+1]]=unsignedType[words[pos+3]];break;
        case SpvOpVariable: if(n>=3) unsignedType[words[pos+2]]=unsignedType[words[pos+1]];break;
        default: break;
        }
        pos+=n;
    }
    std::vector<const SpvReflectDescriptorBinding *> bindings;
    for (u32 i=0;i<module.descriptor_binding_count;++i) bindings.push_back(module.descriptor_bindings+i);
    std::sort(bindings.begin(),bindings.end(),[&](auto a,auto b){return order.at(a->spirv_id)<order.at(b->spirv_id);});
    std::unordered_map<u32,u32> indices;
    for (auto *b:bindings) {
        Register r{b->set,b->binding,static_cast<VkDescriptorType>(b->descriptor_type),b->block.size,0};
        r.uintImage=unsignedType[b->spirv_id];
        r.sampled2D=b->image.dim==SpvDim2D && !b->image.arrayed &&
            (r.type==VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE || r.type==VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
        if (b->block.member_count) {
            const auto &member=b->block.members[b->block.member_count-1];
            r.stride=member.array.stride;
            if (!r.stride && member.type_description) r.stride=member.type_description->traits.array.stride;
            if (module.shader_stage==SPV_REFLECT_SHADER_STAGE_COMPUTE_BIT &&
                r.type==VK_DESCRIPTOR_TYPE_STORAGE_BUFFER && r.stride && !member.offset) {
                const auto packed=packed_stride(member);
                if (packed<r.stride) r.packedStride=packed;
            }
        }
        if (r.type==VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER) access.describe(*b,r);
        out.bindings.push_back(r);
        switch (r.type) {
        case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER: out.cb.push_back(r); break;
        case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:
        case VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:
        case VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:
        case VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER:
            indices[b->spirv_id]=u32(out.t.size());out.t.push_back(r);break;
        default:break;
        }
    }
    for(auto sample:samples) if (auto it=indices.find(sample);it!=indices.end()) out.sampled.push_back(it->second);
    if (deterministic) {
        unsigned writable=0;
        for (const auto &b:out.bindings) {
            if (b.type!=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER && b.type!=VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER) deterministic=false;
            if (b.binding>=192) ++writable;
        }
        out.replayable=deterministic && writable==1;
    }
    spvReflectDestroyShaderModule(&module);
    return out;
}

std::vector<u32> compile_hlsl(std::string_view source, VkShaderStageFlagBits stage, std::string &error) {
    static bool initialized=glslang::InitializeProcess();
    if (!initialized) return {};
    auto lang=stage==VK_SHADER_STAGE_COMPUTE_BIT?EShLangCompute:
        stage==VK_SHADER_STAGE_VERTEX_BIT?EShLangVertex:EShLangFragment;
    // t120 in EFMI is a table of registers. A constant buffer has the
    // same 16-byte layout and requires no extra image for each dispatch.
    static const std::regex params(R"(Texture1D\s*<\s*float4\s*>\s*IniParams\s*:\s*register\s*\(\s*t120\s*\)\s*;)",std::regex::icase);
    std::string src=std::regex_replace(std::string(source),params,
        "cbuffer EFParameters : register(b15) { float4 IniParams[256]; };");
    // D3D accepts an explicit zero semantic index for position. glslang
    // otherwise assigns it an ordinary varying location, leaving the
    // vertex stage without a Position output. Match both sides of the link.
    if (stage!=VK_SHADER_STAGE_COMPUTE_BIT) {
        static const std::regex position(R"(:\s*SV_Position0\b)",std::regex::icase);
        src=std::regex_replace(src,position,": SV_Position");
    }
    const char *text=src.c_str();
    glslang::TShader shader(lang);
    shader.setStrings(&text,1);
    shader.setEntryPoint("main"); shader.setSourceEntryPoint("main");
    shader.setPreamble(lang==EShLangCompute?"#define COMPUTE_SHADER 1\n":lang==EShLangVertex?
        "#define VERTEX_SHADER 1\n":"#define PIXEL_SHADER 1\n");
    shader.setEnvInput(glslang::EShSourceHlsl,lang,glslang::EShClientVulkan,100);
    shader.setEnvClient(glslang::EShClientVulkan,glslang::EShTargetVulkan_1_1);
    shader.setEnvTarget(glslang::EShTargetSpv,glslang::EShTargetSpv_1_3);
    shader.setHlslIoMapping(true);
    shader.setAutoMapLocations(true);
    shader.setAutoMapBindings(true);
    shader.setShiftBinding(glslang::EResTexture,32);
    shader.setShiftBinding(glslang::EResSsbo,32);
    shader.setShiftBinding(glslang::EResUav,192);
    shader.setShiftBinding(glslang::EResImage,192);
    shader.setShiftBinding(glslang::EResSampler,224);
    const auto flags=EShMessages(EShMsgReadHlsl|EShMsgHlslOffsets|EShMsgVulkanRules|EShMsgSpvRules);
    if (!shader.parse(GetDefaultResources(),100,false,flags)) { error=shader.getInfoLog();return {}; }
    glslang::TProgram program;
    program.addShader(&shader);
    if (!program.link(flags) || !program.mapIO()) {error=program.getInfoLog();return {};}
    auto *ir=program.getIntermediate(lang);
    if (!ir) return {};
    glslang::SpvOptions options;
    options.disableOptimizer=false;options.validate=true;
    std::vector<u32> words;
    spv::SpvBuildLogger logger;
    glslang::GlslangToSpv(*ir,words,&logger,&options);
    // HLSL RWTexture2D<float4> describes the shader value, not the
    // storage format. EFMI's writable colour targets are RGBA8 UNORM.
    for (size_t pos=5;pos<words.size();) {
        unsigned n=words[pos]>>16;
        if (!n || pos+n>words.size()) return {};
        if ((words[pos]&65535)==SpvOpTypeImage && n>=9 && words[pos+3]==SpvDim2D &&
            words[pos+7]==2 && words[pos+8]==SpvImageFormatRgba32f) words[pos+8]=SpvImageFormatRgba8;
        // Sampled texel buffers get their channel count and width from
        // VkBufferView. EFMI binds R16_FLOAT to a Buffer<float4> and uses x.
        if ((words[pos]&65535)==SpvOpTypeImage && n>=9 && words[pos+7]==1)
            words[pos+8]=SpvImageFormatUnknown;
        pos+=n;
    }
    error=logger.getAllMessages();
    if (error.find("error:")!=std::string::npos) return {};
    // The format rewrite can collapse two previously distinct OpTypeImage
    // declarations. Fold those before validating the final module.
    spvtools::Optimizer optimizer(SPV_ENV_VULKAN_1_1);
    optimizer.RegisterPass(spvtools::CreateRemoveDuplicatesPass());
    spvtools::OptimizerOptions opts;
    opts.set_run_validator(false);
    std::vector<u32> normalized;
    spvtools::SpirvTools validator(SPV_ENV_VULKAN_1_1);
    validator.SetMessageConsumer([&](auto,auto,auto,auto message){error+=message;});
    if (!optimizer.Run(words.data(),words.size(),&normalized,opts) || !validator.Validate(normalized)) return {};
    return normalized;
}
}
