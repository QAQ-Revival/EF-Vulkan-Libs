#include "custom_state.h"
#include <algorithm>
#include <sstream>

namespace ef::vk {
namespace {
bool boolean(const std::string &value,VkBool32 &dest) {
    if (value=="true" || value=="1") dest=VK_TRUE;
    else if (value=="false" || value=="0") dest=VK_FALSE;
    else return false;
    return true;
}
bool factor(const std::string &name,VkBlendFactor &dest) {
    static constexpr const char *names[]={"zero","one","src_color","inv_src_color","dest_color",
        "inv_dest_color","src_alpha","inv_src_alpha","dest_alpha","inv_dest_alpha"};
    for (unsigned i=0;i<std::size(names);++i) if (name==names[i]) {dest=VkBlendFactor(i);return true;}
    return false;
}
bool factors(VkPipelineColorBlendAttachmentState &b,const std::string &value,bool alpha) {
    std::istringstream in(value);
    std::string op,src,dst,more;
    if (!(in>>op>>src>>dst) || (in>>more) || op!="add") return false;
    if (!b.blendEnable) {
        b.srcColorBlendFactor=b.srcAlphaBlendFactor=VK_BLEND_FACTOR_ONE;
        b.dstColorBlendFactor=b.dstAlphaBlendFactor=VK_BLEND_FACTOR_ZERO;
        b.colorBlendOp=b.alphaBlendOp=VK_BLEND_OP_ADD;
    }
    b.blendEnable=true;
    if (alpha) {
        b.alphaBlendOp=VK_BLEND_OP_ADD;
        return factor(src,b.srcAlphaBlendFactor) && factor(dst,b.dstAlphaBlendFactor);
    }
    b.colorBlendOp=VK_BLEND_OP_ADD;
    return factor(src,b.srcColorBlendFactor) && factor(dst,b.dstColorBlendFactor);
}
}

bool CustomState::apply(VkGraphicsPipelineCreateInfo &info,const GraphicsPass &pass,const Interface &ps,
                        bool independentBlend,bool present) {
    auto dynamic=[&](VkDynamicState state) {
        const auto *d=info.pDynamicState;
        if (d) for (u32 i=0;i<d->dynamicStateCount;++i) if (d->pDynamicStates[i]==state) return true;
        return false;
    };
    if (!info.pRasterizationState || (!present && pass.redirected) || pass.unsupported) return false;
    raster=*info.pRasterizationState;
    info.pRasterizationState=&raster;
    if (info.pDepthStencilState) {depth=*info.pDepthStencilState;info.pDepthStencilState=&depth;}
    if (info.pMultisampleState) {samples=*info.pMultisampleState;info.pMultisampleState=&samples;}
    if (info.pColorBlendState) {
        blend=*info.pColorBlendState;
        if (blend.attachmentCount) colors.assign(blend.pAttachments,blend.pAttachments+blend.attachmentCount);
        blend.pAttachments=colors.data();
        info.pColorBlendState=&blend;
    }
    for (const auto &[key,value]:pass.states) {
        if (key=="topology") {
            if (dynamic(VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY) || !info.pInputAssemblyState) return false;
            assembly=*info.pInputAssemblyState;
            const auto mode=value=="triangle_strip"?VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP:
                            value=="triangle_list"?VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST:VK_PRIMITIVE_TOPOLOGY_MAX_ENUM;
            if (mode==VK_PRIMITIVE_TOPOLOGY_MAX_ENUM || (!present && mode!=assembly.topology)) return false;
            assembly.topology=mode;
            info.pInputAssemblyState=&assembly;
        } else if (key=="cull") {
            if (dynamic(VK_DYNAMIC_STATE_CULL_MODE)) return false;
            if (value=="front") raster.cullMode=VK_CULL_MODE_FRONT_BIT;
            else if (value=="back") raster.cullMode=VK_CULL_MODE_BACK_BIT;
            else if (value=="none") raster.cullMode=VK_CULL_MODE_NONE;
            else return false;
        } else if (key=="front") {
            if (dynamic(VK_DYNAMIC_STATE_FRONT_FACE)) return false;
            if (value=="clockwise") raster.frontFace=VK_FRONT_FACE_CLOCKWISE;
            else if (value=="counterclockwise") raster.frontFace=VK_FRONT_FACE_COUNTER_CLOCKWISE;
            else return false;
        } else if (key=="depth_clip_enable") {
            if (value!="true" && value!="1") return false;
            raster.depthClampEnable=false;
        } else if (key=="depth_enable") {
            if (dynamic(VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE) || !boolean(value,depth.depthTestEnable)) return false;
        } else if (key=="depth_write_mask") {
            if (dynamic(VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE) || (value!="zero" && value!="all")) return false;
            depth.depthWriteEnable=value=="all";
        } else if (key=="depth_func") {
            static constexpr std::string_view names[]={"never","less","equal","less_equal","greater","not_equal","greater_equal","always"};
            auto i=std::find(std::begin(names),std::end(names),value);
            if (dynamic(VK_DYNAMIC_STATE_DEPTH_COMPARE_OP) || i==std::end(names)) return false;
            depth.depthCompareOp=VkCompareOp(i-std::begin(names));
        } else if (key=="stencil_enable") {
            if (dynamic(VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE) || !boolean(value,depth.stencilTestEnable)) return false;
        } else if (key=="stencil_write_mask" && value=="0") {
            if (dynamic(VK_DYNAMIC_STATE_STENCIL_WRITE_MASK)) return false;
            depth.front.writeMask=depth.back.writeMask=0;
        } else if (key=="depth_stencil_state_merge" && value=="true") {
            continue;
        } else if (key=="alpha_to_coverage") {
            if (dynamic(VK_DYNAMIC_STATE_ALPHA_TO_COVERAGE_ENABLE_EXT) ||
                !boolean(value,samples.alphaToCoverageEnable)) return false;
        } else if (key=="blend" || key=="alpha") {
            if (dynamic(VK_DYNAMIC_STATE_COLOR_BLEND_ENABLE_EXT) || dynamic(VK_DYNAMIC_STATE_COLOR_BLEND_EQUATION_EXT) ||
                blend.logicOpEnable) return false;
            if (key=="blend" && value=="disable") {
                for (auto &color:colors) color.blendEnable=false;
            } else for (auto &color:colors) if (!factors(color,value,key=="alpha")) return false;
        } else if (key.starts_with("mask[") && key.size()==7 && key[6]==']') {
            if (dynamic(VK_DYNAMIC_STATE_COLOR_WRITE_MASK_EXT) || key[5]<'0' || key[5]>'7') return false;
            const auto slot=size_t(key[5]-'0');
            if (slot>=colors.size()) continue;
            int mask=-1;char extra{};
            std::istringstream in(value);
            if (!(in>>mask) || mask<0 || mask>15 || in>>extra) return false;
            colors[slot].colorWriteMask=mask;
        } else return false;
    }
    if (present && (depth.depthTestEnable || depth.stencilTestEnable)) return false;
    for (size_t i=0;i<colors.size();++i) {
        if (!independentBlend && colors[i].colorWriteMask!=colors[0].colorWriteMask) return false;
        if (pass.pixel.empty() || !colors[i].colorWriteMask) continue;
        if (i>=ps.outputFormat.size() || !ps.outputFormat[i]) return false;
    }
    return true;
}
} // namespace ef::vk
