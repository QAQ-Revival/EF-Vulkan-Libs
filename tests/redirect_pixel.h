#pragma once
#include "script/redirect.h"
#include <algorithm>
#include <array>
#include <iostream>

// A CPU reference for the order of target operations and attachment
// versions. Shader pixels are synthetic inputs to the compositing math.
namespace sample {
using namespace ef;
using Color=std::array<float,4>;
struct Face {
    std::shared_ptr<Data> color,depth;
    Color rgba{};
    float z{};
};
struct Pixel : RedirectBatch {
    std::array<Face,8> faces{};
    std::shared_ptr<Data> neutral;
    unsigned layers{},cleared{},reused{},stageDraws{},filled{},composites{};
    Color output{};
    bool enabled{},reject{};
    bool accept(const Input &in,const Output &ordinary,std::span<const TargetCommand> batch) noexcept override {
        if(!ordinary.draws.empty() || batch.empty())return false;
        if(!in.depth) return composite(in,batch);
        if(in.outputs!=3 || !ordinary.skip)return false;
        const bool load=layers>=4;
        const auto first=2*std::min(layers,3u);
        auto next=faces;
        auto mask=neutral;
        size_t at=0;
        if(!load) {
            if(batch.size()<4)return false;
            for(unsigned i=0;i<2;++i) {
                const auto &c=batch[at++],&d=batch[at++];
                if(c.packet || d.packet || c.color.data->format!="r16g16b16a16_float" ||
                   d.color.data->format!="dxgi40")return false;
                next[first+i]={c.color.data,d.color.data};
            }
        }
        if(!layers) {
            if (at==batch.size())return false;
            const auto &fill=batch[at++];
            if(!fill.packet || !fill.packet->nonIndexed || fill.packet->draw.count!=3 ||
               !fill.packet->graphics->target.viewport || !fill.packet->graphics->target.uncached ||
               fill.depth || fill.color.data->format!="r8g8_unorm")return false;
            mask=fill.color.data;
        }
        if(batch.size()!=at+6)return false;
        for(unsigned j=0;j<6;++j) {
            const auto &op=batch[at++];
            const bool front=(j&1)!=0;
            auto &face=next[first+unsigned(!front)];
            if(!op.packet || op.color.data!=face.color || op.depth.data!=face.depth || op.beforeDraw)return false;
            const auto &p=*op.packet;
            if(p.nonIndexed || p.draw.first!=12 || p.draw.count!=27 || p.draw.base ||
                !p.graphics->target.depth || p.graphics->target.viewport)return false;
            auto has=[&](std::string_view key,std::string_view value) {
                return std::any_of(p.graphics->states.begin(),p.graphics->states.end(),
                    [&](const auto &pair){return pair.first==key&&pair.second==value;});
            };
            if(!has("cull",front?"back":"front") || !has("front","counterclockwise") ||
               !has("mask[0]",j<4?"7":"8") || !has("depth_func",j<2?"greater_equal":"equal") ||
               !has("depth_write_mask",j<2?"all":"zero"))return false;
            const float z=front?.75f:.5f;
            if(j<2) {
                if(p.slots.get(DrawSlots::PixelViews,4).data!=mask || !has("blend","add one zero"))return false;
                if(z>=face.z) {
                    face.rgba={front?1.f:0.f,0.f,front?0.f:1.f,face.rgba[3]};
                    face.z=z;
                }
            } else {
                auto &t=p.slots.get(DrawSlots::PixelViews,100);
                if(!t.data || t.data->imageViewSerial!=(j<4?42u:41u))return false;
                if(j<4) {
                    if(!has("blend","add one inv_src_alpha"))return false;
                    if(z==face.z)face.rgba[1]+=.25f;
                } else {
                    auto &params=*p.params;
                    if(params[720]!=.5f || params[721]!=1 || params[722]!=3 || params[723]!=0)return false;
                    if(z==face.z)face.rgba[3]=params[720];
                }
            }
        }
        if(reject)return false;
        faces=std::move(next);neutral=std::move(mask);
        stageDraws+=6;cleared+=load?0u:4u;reused+=load;filled+=!layers;
        layers=std::min(layers+1,4u);
        return true;
    }
    bool composite(const Input &in,std::span<const TargetCommand> batch) {
        if(!layers || batch.size()!=1 || in.outputs!=1 || !batch[0].packet || batch[0].depth ||
           batch[0].color.original!=400 || batch[0].color.data->imageViewSerial!=20)return false;
        const auto &p=*batch[0].packet;
        auto get=[&](u32 slot){return p.slots.get(DrawSlots::PixelViews,slot).data;};
        if(!p.nonIndexed || p.draw.count!=3 || !p.graphics->target.viewport || !p.graphics->target.uncached ||
           (*p.params)[720]!=float(layers) || !get(116) || get(116)->imageViewSerial!=28)return false;
        Color bg{.125f,.25f,.375f,.625f};
        for(auto face:{1u,0u})for(unsigned l=0;l<layers;++l) {
            const auto i=2*l+face;
            const auto &f=faces[i];
            if(get(100+i)!=f.color || get(108+i)!=f.depth)return false;
            if(f.z<.25f)continue;
            for(unsigned c=0;c<3;++c)bg[c]=f.rgba[c]*f.rgba[3]+bg[c]*(1-f.rgba[3]);
        }
        if(reject)return false;
        output=bg;layers=0;++composites;
        return true;
    }
};
}
