#include "glow_misses.h"
#include "script/scripts.h"
#include "vulkan/draw/state.h"
#include <ostream>

namespace ef::vk {
namespace {
std::string_view cause(const GraphicsPipeline &g,bool maskOnly,CutoutError failure) {
    if (maskOnly) return "mask-only";
    switch (failure) {
    case CutoutError::Texture:return "texture";
    case CutoutError::View:return "view";
    case CutoutError::Pool:return "pool";
    case CutoutError::Upload:return "upload";
    case CutoutError::Set:return "set";
    case CutoutError::Pipeline:break;
    default:return "other";
    }
    if (g.ps.stage!=VK_SHADER_STAGE_FRAGMENT_BIT) return "unknown-fragment";
    if (g.ps.outputs!=3) return "outputs";
    if (!g.ps.uv0) return "no-uv0";
    if (!g.ps.color0) return "no-color0";
    if (!g.layout || !g.layout->extended) return "layout";
    if (!g.fixed || !g.perVertex[0] || !g.perVertex[2]) return "vertex";
    if (!g.pixelSource || !g.pixelSource->effects || !g.glow.enabled[0]) return "disabled";
    const auto &modules=g.pixelSource->variants;
    auto normal=modules.find({g.layout->extras,FragmentMode::Glow,false,false});
    if (normal!=modules.end() && !normal->second) return "module";
    return "pipeline";
}
}
void GlowMisses::note(const Input &in,const GraphicsPipeline &g,bool wide,bool maskOnly,CutoutError failure) noexcept {
    const Key key{in.hash,g.vs.fingerprint,g.ps.fingerprint,in.outputs,g.ps.outputs,
        U(g.ps.inputFormat[0]),U(g.ps.outputFormat[0]),wide,maskOnly,in.singleRainSample,
        in.materials[0]>=0,cause(g,maskOnly,failure)};
    for (U i=0;i<used;++i) if (rows[i].key==key) {++rows[i].count;return;}
    if (used==rows.size()) {++other;return;}
    rows[used++]={key,1};
}
void GlowMisses::append(std::ostream &out) {
    for (U i=0;i<used;++i) {
        const auto &[k,n]=rows[i];
        out<<" glowMiss="<<std::hex<<k.ib<<'/'<<k.vs<<'/'<<k.ps<<std::dec
           <<'/'<<k.attachments<<'.'<<k.outputs<<'.'<<k.uv<<'.'<<k.color
           <<'/'<<k.wide<<'.'<<k.maskOnly<<'.'<<k.singleRain<<'.'<<k.material<<'/'<<k.cause<<'/'<<n;
    }
    if (other) out<<" glowOther="<<other;
    used=0;other=0;
}
}
