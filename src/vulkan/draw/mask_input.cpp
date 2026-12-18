#include "depth_cutout.h"
#include "packet.h"
#include "pipeline_recipe.h"
#include "shader/vertex_passthrough.h"
#include "vulkan/runtime_state.h"
#include <algorithm>

namespace ef::vk {
namespace {
struct MeshUV {
    DescriptorState::MaskKey key;
    VkFormat format;
    u32 stride;
};

// Require an actual mesh override. Pointer reuse alone cannot revive
// evidence after a resource was replaced or its recording was released.
std::optional<MeshUV> mesh(const GraphicsPipeline &g,const Packet &p,const BatchDraw &draw) {
    const auto &ib=p.slots.ib,&vb=p.slots.vb[1];
    if (!g.recipe || !g.perVertex[1] || g.vs.complexIO || g.vs.inputFormat[1]!=VK_FORMAT_R32G32_SFLOAT ||
        !ib.data || ib.original>=0 || !vb.data || vb.original>=0 || !p.cutout.data ||
        !draw.ib.buffer || !draw.vb[1].buffer || draw.maxVertex<0 || draw.nonIndexed) return {};
    const auto stride=draw.stride[1]?u32(draw.stride[1]):g.stride[1];
    // prepare_packet can pad or trim VB1 for this pipeline. View::repack
    // copies the smaller prefix of each vertex. Only that prefix can be
    // evidence. The special 4-byte source path never performs a repack.
    const auto source=vb.data->stride;
    if (!source || (vb.data->sourceStride && vb.data->sourceStride!=source) ||
        (source==4 && stride!=source))
        return {};
    const auto *input=g.recipe->snapshot.info.pVertexInputState;
    if (!input || input->pNext || !input->pVertexAttributeDescriptions) return {};
    for (auto &a:std::span(input->pVertexAttributeDescriptions,input->vertexAttributeDescriptionCount)) {
        if (a.location!=1 || a.binding!=1 || a.offset) continue;
        const auto prefix=std::min(source,stride);
        if ((a.format!=VK_FORMAT_R32G32_SFLOAT || prefix<8) &&
            (a.format!=VK_FORMAT_R16G16_SFLOAT || prefix<4)) return {};
        // Colour and shadow LODs can have different original IB hashes.
        // The replacement indices, coordinates and mask must all agree.
        return MeshUV{{ib.index_width(),draw.draw.first,draw.draw.count,draw.draw.base,
                       uintptr_t(ib.data.get()),ib.offset,uintptr_t(vb.data.get()),vb.offset,
                       uintptr_t(p.cutout.data.get()),p.cutout.viewFormat},a.format,source};
    }
    return {};
}
}

void note_mask_uv(GraphicsPipeline &g,const Packet &p,const BatchDraw &draw) {
    if (!g.recipe || g.vs.outputFormat[0]!=VK_FORMAT_R32G32_SFLOAT ||
        g.ps.inputFormat[0]!=VK_FORMAT_R32G32_SFLOAT || g.ps.complexIO) return;
    auto &recipe=*g.recipe;
    if (!recipe.forwardsMaskUV) {
        recipe.forwardsMaskUV=false;
        const auto &info=recipe.snapshot.info;
        for (u32 i=0;i<info.stageCount;++i) {
            const auto &stage=info.pStages[i];
            if (stage.stage==VK_SHADER_STAGE_VERTEX_BIT && recipe.sources[i] && !stage.pSpecializationInfo &&
                stage.pName && std::string_view(stage.pName)=="main")
                recipe.forwardsMaskUV=forwards_uv(recipe.sources[i]->original,1,0);
        }
    }
    if (!*recipe.forwardsMaskUV) return;
    auto uv=mesh(g,p,draw);
    if (!uv) return;
    auto &proofs=rt->desc.maskInputs;
    auto it=proofs.find(uv->key);
    if (it!=proofs.end() && !it->second.expired()) {
        if (it->second.format!=uv->format || it->second.stride!=uv->stride) it->second.format=VK_FORMAT_UNDEFINED;
        return;
    }
    if (proofs.size()>=2048) {
        std::erase_if(proofs,[](const auto &p){return p.second.expired();});
        if (proofs.size()>=2048) return;
    }
    proofs[uv->key]={p.slots.ib.data,p.slots.vb[1].data,p.cutout.data,uv->format,uv->stride};
}

bool has_mask_uv(const GraphicsPipeline &g,const Packet &p,const BatchDraw &draw) {
    auto uv=mesh(g,p,draw);
    if (!uv) return false;
    const auto &proofs=rt->desc.maskInputs;
    auto it=proofs.find(uv->key);
    if (it==proofs.end()) return false;
    const auto &proof=it->second;
    return proof.format==uv->format && proof.stride==uv->stride && !proof.expired();
}
} // namespace ef::vk
