#include "shader/predicates.h"
#include "script/scripts.h"
#include "vulkan/ttl/sequence.h"
#include "vulkan/ttl/pass.h"
#include <fstream>
#include <iostream>

using namespace ef;
#define CHECK(x) do {if (!(x)) {std::cerr<<"Failure line "<<__LINE__<<": " #x "\n";return 1;}}while(0)
int main() {
    const auto mods=std::filesystem::path("lod-copy-case/Mods");
    std::filesystem::create_directories(mods);
    std::ofstream(mods/"patterns.ini")<<R"ini([ShaderRegexMultiply]
shader_model=vs_5_0
filter_index=123
[ShaderRegexMultiply.Pattern]
\n\h*mul(?:_sat)?\hr\d+\.[xyzw],\hr\d+\.[xyzw],\hl\(4\.58366\d*\)\n
[ShaderRegexLod]
shader_model=ps_5_0
filter_index=321
[ShaderRegexLod.Pattern]
^ps_5_0\n(?:dcl_globalFlags[^\n]*\n)?dcl_constantbuffer CB0\[\d+\], immediateIndexed\ndcl_sampler s0, mode_default\ndcl_resource_texture2d \(float,float,float,float\) t0\ndcl_input_ps linear v1\.xy\ndcl_output o0\.xyzw\nsample_l_indexable\(texture2d\)\(float,float,float,float\) o0\.xyzw, v1\.xyxx, t0\.xyzw, s0, cb0\[\d+\]\.[xyzw]\nret\b
)ini";
    Scripts vm;
    vm.load(mods);
    const auto &rules=vm.shader_predicates();
    CHECK(rules.size()==2 && !vm.stats().unsupportedRegex);
    auto compile=[](std::string source,VkShaderStageFlagBits stage) {
        std::string error;
        auto words=compile_hlsl(source,stage,error);
        if (words.empty()) throw std::runtime_error(error);
        return reflect(words);
    };
    auto vertex=[&](std::string expr) {
        return compile("float4 main(float x:POSITION):SV_Position{return float4("+expr+",x,x,1);}",VK_SHADER_STAGE_VERTEX_BIT);
    };
    auto pixel=[&](std::string expr) {
        return compile("Texture2D<float4> t : register(t0); SamplerState s : register(s0);"
                       "cbuffer B:register(b0){float4 b;}; float4 main(float2 uv:TEXCOORD0):SV_Target{return "+expr+";}",
                       VK_SHADER_STAGE_FRAGMENT_BIT);
    };
    auto vs=vertex("saturate(x*4.583663)");
    auto ps=pixel("t.SampleLevel(s,uv,b.y)");
    CHECK(ps.lodCopy && vs.scalarProducts.size()==1);
    auto out=match_declarations(vs,ps,rules);
    CHECK(out.vertex==123 && out.pixel==321);
    CHECK(!match_declarations(vertex("x*4.583674"),{},rules).vertex);
    CHECK(!match_declarations(vertex("x+4.583663"),{},rules).vertex);
    CHECK(!pixel("t.SampleLevel(s,uv,b.y)*2").lodCopy);
    CHECK(!pixel("t.SampleLevel(s,uv.yx,b.y)").lodCopy);
    CHECK(!pixel("t.SampleLevel(s,uv,0)").lodCopy);
    CHECK(!pixel("t.SampleLevel(s,uv,b.y+1)").lodCopy);
    CHECK(!pixel("t.Sample(s,uv)").lodCopy);
    CHECK(!pixel("t.SampleLevel(s,uv,b.y).zyxw").lodCopy);
    ttl::Sequence event;
    const ttl::Image scene{1,0,0,1920,1080,26},depth{2,0,0,1920,1080,40},copy{3,0,0,1920,1080,41};
    CHECK(!event.finish(12,depth,copy));
    CHECK(event.begin(12,scene,depth) && event.begin(12,scene,depth));
    auto impostor=depth;
    ++impostor.serial;
    CHECK(!event.finish(12,impostor,copy));
    impostor=depth;impostor.layer=1;
    CHECK(!event.finish(12,impostor,copy));
    impostor=copy;impostor.width=1280;
    CHECK(!event.finish(12,depth,impostor));
    CHECK(!event.finish(13,depth,copy));
    CHECK(event.finish(12,depth,copy) && !event.finish(12,depth,copy));
    CHECK(!event.begin(13,scene,copy));
    CHECK(event.begin(13,scene,depth));
    event.note(2,true);event.note(2,true);
    CHECK(event.requests==2 && event.compatible && event.litPass==2);
    event.note(3,true);
    CHECK(!event.compatible);
    CHECK(event.begin(14,scene,depth) && !event.requests);
    event.note(5,false);event.note(5,true);
    CHECK(!event.compatible);
    constexpr uint64_t MiB=1ull<<20;
    CHECK(ttl::layer_headroom(0,0)==0);
    CHECK(ttl::layer_headroom(1024*MiB,1025*MiB)==0);
    CHECK(ttl::layer_headroom(16384*MiB,15693*MiB)==0);
    CHECK(ttl::layer_headroom(16384*MiB,4000*MiB)==1024*MiB);
    VkAttachmentDescription attachments[2]{};
    for (auto &a:attachments) {a.samples=VK_SAMPLE_COUNT_1_BIT;a.storeOp=VK_ATTACHMENT_STORE_OP_STORE;}
    attachments[0].finalLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    attachments[1].finalLayout=VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    VkAttachmentReference colourRef{0},depthRef{1};
    VkSubpassDescription sub{};
    sub.colorAttachmentCount=1;sub.pColorAttachments=&colourRef;sub.pDepthStencilAttachment=&depthRef;
    VkRenderPassCreateInfo info{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    info.subpassCount=1;info.pSubpasses=&sub;info.attachmentCount=2;info.pAttachments=attachments;
    ttl::PassScope pass;
    pass.begin(ttl::StoredTargets::classic(info),{{0,0},{1920,1080}});
    CHECK(pass.covers(1920,1080) && !pass.covers(1280,720));
    attachments[1].storeOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
    CHECK(!ttl::StoredTargets::classic(info).available());
    VkRenderingAttachmentInfo a{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO},d=a;
    a.imageView=reinterpret_cast<VkImageView>(1);d.imageView=reinterpret_cast<VkImageView>(2);
    a.imageLayout=attachments[0].finalLayout;d.imageLayout=attachments[1].finalLayout;
    a.storeOp=d.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo render{VK_STRUCTURE_TYPE_RENDERING_INFO};
    render.layerCount=1;render.colorAttachmentCount=1;render.pColorAttachments=&a;render.pDepthAttachment=&d;
    pass.begin(ttl::StoredTargets::dynamic(render),{{10,0},{1920,1080}});
    CHECK(pass.serial==2 && pass.stored.available() && !pass.covers(1920,1080));
    render.flags=VK_RENDERING_SUSPENDING_BIT;
    CHECK(!ttl::StoredTargets::dynamic(render).available());
}
