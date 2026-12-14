#pragma once
#include <spirv-tools/libspirv.hpp>
#include <stdexcept>
#include <string>
#include <vector>

namespace camera_fixture {
// The second distance is always negative so even a perfect zero in the
// noise pattern cannot survive. The native cutout remains independent.
inline const std::string source=R"(
OpCapability Shader
%glsl = OpExtInstImport "GLSL.std.450"
OpMemoryModel Logical GLSL450
OpEntryPoint Fragment %main "main" %uv %color %normal
OpExecutionMode %main OriginUpperLeft
OpDecorate %uv Location 0
OpDecorate %color Location 0
OpDecorate %normal Location 1
OpDecorate %config Block
OpMemberDecorate %config 0 Offset 0
OpDecorate %state DescriptorSet 0
OpDecorate %state Binding 4
%void = OpTypeVoid
%fn = OpTypeFunction %void
%bool = OpTypeBool
%f = OpTypeFloat 32
%v2 = OpTypeVector %f 2
%v4 = OpTypeVector %f 4
%pin = OpTypePointer Input %v2
%pout = OpTypePointer Output %v4
%config = OpTypeStruct %v4
%uniform = OpTypePointer Uniform %config
%scalar = OpTypePointer Uniform %f
%i = OpTypeInt 32 0
%i0 = OpConstant %i 0
%i1 = OpConstant %i 1
%i2 = OpConstant %i 2
%state = OpVariable %uniform Uniform
%zero = OpConstant %f 0
%one = OpConstant %f 1
%negative = OpConstant %f -1
%a = OpConstant %f 0.06711056
%b = OpConstant %f 0.00583715
%factors = OpConstantComposite %v2 %a %b
%k = OpConstant %f 52.9829178
%white = OpConstantComposite %v4 %one %one %one %one
%uv = OpVariable %pin Input
%color = OpVariable %pout Output
%normal = OpVariable %pout Output
%main = OpFunction %void None %fn
%entry = OpLabel
%coord = OpLoad %v2 %uv
%ptrD = OpAccessChain %scalar %state %i0 %i0
%ptrA = OpAccessChain %scalar %state %i0 %i1
%ptrB = OpAccessChain %scalar %state %i0 %i2
%d = OpLoad %f %ptrD
%first = OpLoad %f %ptrA
%second = OpLoad %f %ptrB
%max = OpExtInst %f %glsl NMax %first %second
%limit = OpFSub %f %one %max
%floor = OpExtInst %v2 %glsl Floor %coord
%dot = OpDot %f %floor %factors
%inner = OpExtInst %f %glsl Fract %dot
%prod = OpFMul %f %k %inner
%n = OpExtInst %f %glsl Fract %prod
%cmp = OpFOrdGreaterThanEqual %bool %d %zero
%absolute = OpExtInst %f %glsl FAbs %n
%neg = OpFNegate %f %absolute
%sign = OpSelect %f %cmp %absolute %neg
%d1 = OpFSub %f %d %sign
%d2 = OpFSub %f %limit %n
%min = OpExtInst %f %glsl NMin %d1 %d2
%cond = OpFOrdLessThan %bool %min %zero
OpSelectionMerge %merge None
OpBranchConditional %cond %kill %merge
%kill = OpLabel
OpKill
%merge = OpLabel
OpStore %color %white
OpStore %normal %white
OpReturn
OpFunctionEnd
)";

inline std::string screen_fixture() {
    auto fixture=camera_fixture::source;
    auto replace=[&](std::string_view a,std::string_view b) {fixture.replace(fixture.find(a),a.size(),b);};
    replace(" %uv %color %normal"," %uv %color %normal %position");
    replace("OpDecorate %uv Location 0","OpDecorate %uv Location 0\nOpDecorate %position BuiltIn FragCoord");
    replace("%color = OpVariable",R"(
%pixel = OpTypePointer Input %v4
%position = OpVariable %pixel Input
%color = OpVariable)");
    replace("%floor = OpExtInst %v2 %glsl Floor %coord",R"(
%screen = OpLoad %v4 %position
%xy = OpVectorShuffle %v2 %screen %screen 0 1
%floor = OpExtInst %v2 %glsl Floor %xy)");
    return fixture;
}

inline std::vector<uint32_t> assemble(const std::string &text=source) {
    std::vector<uint32_t> words;
    spvtools::SpirvTools tools(SPV_ENV_VULKAN_1_1);
    if (!tools.Assemble(text,&words) || !tools.Validate(words))
        throw std::runtime_error("Invalid camera fixture");
    return words;
}

inline std::vector<uint32_t> depth_only() {
    auto text=source;
    for (const auto *line:{" %color %normal","OpDecorate %color Location 0","OpDecorate %normal Location 1",
            "%color = OpVariable %pout Output","%normal = OpVariable %pout Output",
            "OpStore %color %white","OpStore %normal %white"})
        text.erase(text.find(line),std::string_view(line).size());
    return assemble(text);
}
}
