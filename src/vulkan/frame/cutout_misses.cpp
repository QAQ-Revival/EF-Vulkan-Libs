#include "cutout_misses.h"
#include "script/scripts.h"
#include "vulkan/draw/pipeline_recipe.h"
#include <spirv/unified1/spirv.h>
#include <ostream>

namespace ef::vk {
namespace {
const char *cause(const GraphicsPipeline &g,CutoutError reason) {
    switch (reason) {
    case CutoutError::Texture:return "texture";
    case CutoutError::View:return "view";
    case CutoutError::Pool:return "pool";
    case CutoutError::Upload:return "upload";
    case CutoutError::Set:return "set";
    case CutoutError::MeshUV:return "missing-mesh-uv";
    case CutoutError::Pipeline:break;
    }
    if (g.recipe && g.recipe->depthFragment) {
        if (!g.layout || !g.layout->extended) return "layout";
        const auto &variants=g.recipe->depthFragment->variants;
        auto found=variants.find({g.layout->extras,FragmentMode::Cutout,false,false});
        return found!=variants.end() && !found->second?"depth-module":"depth-pipeline";
    }
    if (g.recipe) {
        const auto &p=g.recipe->snapshot.info;
        if (p.stageCount==1 && p.pStages && p.pStages[0].stage==VK_SHADER_STAGE_VERTEX_BIT)
            return "no-fragment";
    }
    if (g.ps.stage!=VK_SHADER_STAGE_FRAGMENT_BIT) return "unknown-fragment";
    if (!g.ps.uv0) return "no-uv0";
    if (!g.layout || !g.layout->extended) return "layout";
    if (!g.fixed || !g.perVertex[0] || !g.perVertex[2]) return "vertex";
    if (!g.pixelSource || !g.pixelSource->effects || !g.masked.enabled[0]) return "disabled";
    const auto &w=g.pixelSource->original;
    for (size_t i=5;i<w.size();) {
        auto n=w[i]>>16,op=w[i]&65535;
        if (!n || n>w.size()-i || op==SpvOpFunction) break;
        if (op==SpvOpExecutionMode && n>=3 && w[i+2]==SpvExecutionModeEarlyFragmentTests) return "early";
        i+=n;
    }
    const auto &variants=g.pixelSource->variants;
    auto found=variants.find({g.layout->extras,g.masked.mode,false,false});
    if (found!=variants.end() && !found->second) return "module";
    return "pipeline";
}
}

void CutoutMisses::note(const Input &in,const GraphicsPipeline &g,bool wide,CutoutError error) noexcept {
    const Key key{in.hash,g.vs.fingerprint,g.ps.fingerprint,in.outputs,U(g.vs.inputFormat[1]),
        U(g.vs.outputFormat[0]),U(g.ps.inputFormat[0]),g.recipe?g.recipe->snapshot.info.stageCount:0,
        in.depth,wide,g.masked.enabled[0],g.layout && g.layout->extended,
        g.fixed && g.perVertex[0] && g.perVertex[2],g.ps.stage==VK_SHADER_STAGE_FRAGMENT_BIT,
        g.pixelSource && g.pixelSource->effects,error};
    for (U i=0;i<used;++i) if (rows[i].key==key) {++rows[i].count;return;}
    if (used==rows.size()) {++other;return;}
    rows[used++]={key,cause(g,error),1};
}

void CutoutMisses::append(std::ostream &out) {
    for (U i=0;i<used;++i) {
        const auto &[k,reason,n]=rows[i];
        out<<" miss="<<std::hex<<k.ib<<'/'<<k.vs<<'/'<<k.ps<<std::dec
           <<'/'<<k.colors<<'.'<<k.depth<<'.'<<k.wide<<'.'<<k.stages
           <<'/'<<k.vsIn<<'.'<<k.vsOut<<'.'<<k.psIn<<'/'<<reason<<'/'<<n;
    }
    if (other) out<<" missOther="<<other;
    used=0;other=0;
}
}
