#include "vulkan/frame/cutout_misses.h"
#include "vulkan/draw/pipeline_recipe.h"
#include "script/scripts.h"
#include <iostream>
#include <sstream>
#include <stdexcept>

int main() {
    using namespace ef::vk;
    CutoutMisses misses;
    GraphicsPipeline g;
    ef::Input in{};
    in.hash=0x21;in.depth=true;
    g.vs.fingerprint=0x35;
    g.vs.outputFormat[0]=VK_FORMAT_R32G32_SFLOAT;
    g.recipe=std::make_shared<PipelineRecipe>();
    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].stage=VK_SHADER_STAGE_VERTEX_BIT;stages[1].stage=VK_SHADER_STAGE_FRAGMENT_BIT;
    auto &snapshot=g.recipe->snapshot.info;
    snapshot.pStages=stages;snapshot.stageCount=1;
    auto window=[&] {
        std::ostringstream text;
        misses.append(text);
        return text.str();
    };
    auto pipeline=[&]{misses.note(in,g,true,CutoutError::Pipeline);};
    pipeline();pipeline();
    if (window()!=" miss=21/35/0/0.1.1.1/0.103.0/no-fragment/2" || !window().empty()) return 1;
    snapshot.stageCount=2;
    pipeline();
    g.ps.stage=VK_SHADER_STAGE_FRAGMENT_BIT;
    g.ps.fingerprint=0x77;
    pipeline();
    g.ps.uv0=true;g.ps.inputFormat[0]=VK_FORMAT_R32G32_SFLOAT;
    pipeline();
    g.layout=std::make_shared<PipelineLayout>();
    g.layout->extended=reinterpret_cast<VkPipelineLayout>(1);
    pipeline();
    g.perVertex[0]=g.perVertex[2]=true;
    pipeline();
    g.masked.enabled[0]=true;
    g.pixelSource=std::make_shared<GraphicsShader>();
    g.pixelSource->effects=true;
    // SPIR-V OpExecutionMode %1 EarlyFragmentTests.
    g.pixelSource->original={0x07230203,0x10000,0,2,0,(3u<<16)|16u,1,9};
    pipeline();
    g.layout->extended=nullptr;
    auto detail=window();
    for (auto word:{"unknown-fragment","no-uv0","layout","vertex","disabled","early"})
        if (detail.find(word)==detail.npos) return 2;
    g.recipe->depthFragment=std::make_shared<GraphicsShader>();
    g.layout->extended=reinterpret_cast<VkPipelineLayout>(1);
    pipeline();
    detail=window();
    g.recipe->depthFragment->variants[{0,ef::FragmentMode::Cutout,false,false}]=nullptr;
    pipeline();
    detail+=window();
    g.recipe->depthFragment.reset();
    g.layout->extended=nullptr;
    if (detail.find("depth-pipeline")==detail.npos || detail.find("depth-module")==detail.npos) return 5;
    for (auto code:{CutoutError::Texture,CutoutError::View,CutoutError::Pool,CutoutError::Upload,CutoutError::Set})
        misses.note(in,g,false,code);
    detail=window();
    for (auto word:{"texture","view","pool","upload","set"}) if (detail.find(word)==detail.npos) return 3;
    for (unsigned i=0;i<10;++i) {in.hash=i;pipeline();}
    in.hash=0;pipeline();
    detail=window();
    if (detail.find("missOther=2")==detail.npos || detail.find("layout/2")==detail.npos) return 4;
    std::cout<<"cutoutReasons=ok bounded=8 overflow=2 reset=ok\n";
}
