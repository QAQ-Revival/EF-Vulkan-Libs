#include "shader.h"
#include <spirv/unified1/spirv.h>
#include <glslang/Public/ShaderLang.h>
#include <glslang/Public/ResourceLimits.h>
#include <SPIRV/GlslangToSpv.h>
#include <spirv-tools/optimizer.hpp>
#include <algorithm>
#include <mutex>
#include <regex>

namespace ef {
namespace {
std::string lower_parameters(std::string src) {
    if (src.find("t120")==src.npos && src.find("T120")==src.npos) return src;
    // t120 identifies the EFMI parameter table independently of the
    // author's choice of variable name. Preserve indexing and swizzles.
    static const std::regex table(R"(\bTexture1D\s*<\s*float4\s*>\s*([A-Za-z_]\w*)\s*:\s*register\s*\(\s*t120\s*(?:,\s*space0\s*)?\)\s*;)",std::regex::icase);
    std::vector<std::string> names;
    for (std::sregex_iterator i(src.begin(),src.end(),table),end;i!=end;++i)
        names.push_back((*i)[1].str());
    if (names.empty()) return src;
    src=std::regex_replace(src,table,"cbuffer EFParameters : register(b15) { float4 $1[256]; };");
    if (src.find("Load")==src.npos) return src;
    // Only translate literal rows in mip zero of these same tables.
    // Other textures keep their coordinates and mip selection.
    static const std::regex load(R"(\b([A-Za-z_]\w*)\s*\.\s*Load\s*\(\s*u?int2\s*\(\s*(25[0-5]|2[0-4][0-9]|1[0-9]{2}|[1-9]?[0-9])[uU]?\s*,\s*0[uU]?\s*\)\s*\))");
    std::string result;
    size_t copied=0;
    for (std::sregex_iterator i(src.begin(),src.end(),load),end;i!=end;++i) {
        const auto &hit=*i;
        const auto name=hit[1].str();
        if (std::find(names.begin(),names.end(),name)==names.end()) continue;
        result.append(src,copied,hit.position()-copied);
        result+=name+'['+hit[2].str()+']';
        copied=hit.position()+hit.length();
    }
    if (!copied) return src;
    result.append(src,copied);
    return result;
}
}

std::vector<u32> compile_hlsl(std::string_view source,VkShaderStageFlagBits stage,std::string &error,bool invertY) {
    static bool initialized=glslang::InitializeProcess();
    if (!initialized) return {};
    auto lang=stage==VK_SHADER_STAGE_COMPUTE_BIT?EShLangCompute:
        stage==VK_SHADER_STAGE_VERTEX_BIT?EShLangVertex:EShLangFragment;
    auto src=lower_parameters(std::string(source));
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
    // Only the D3D vertex override needs a viewport-dependent conversion.
    // Leave UVs, motion vectors and the native Vulkan programs untouched.
    if (lang==EShLangVertex && invertY) shader.setInvertY(true);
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
