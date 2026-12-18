#include "script/redirect.h"

namespace ef {
namespace {
bool writable(const View &v,bool allowScene) {
    if (!v.data || !v.data->image || !v.data->width || !v.data->height || v.offset || v.length ||
        !v.data->file.empty() || v.data->mapped) return false;
    if (v.original>=0 || v.data->gamePixels || v.data->imageViewSerial)
        return allowScene && v.original==400 && v.data->imageViewSerial;
    return true;
}
bool aliases(const View &a,const View &b) {
    // Different views of one game allocation can still alias. Its compact
    // identity may veto a match but must never prove eligibility.
    return a.data && b.data && (a.data==b.data ||
        (a.data->imageViewSerial && a.data->imageViewSerial==b.data->imageViewSerial) ||
        ((a.data->identity&0x20000000u) && a.data->identity==b.data->identity));
}
bool attachment(const View &v,const char *format,u32 width,u32 height) {
    return v.data && v.data->image && v.data->imageViewSerial && v.data->format==format &&
           v.data->width==width && v.data->height==height;
}
}

bool RedirectBatch::capture(const Input &in,u32 frame) {
    if (!active || !in.resolve || !in.depth || in.targetWidth<=0 || in.targetHeight<=0) return false;
    const auto color=in.resolve("o0"),depth=in.resolve("od");
    const u32 w=u32(in.targetWidth),h=u32(in.targetHeight);
    if (!attachment(color,"dxgi26",w,h) || !attachment(depth,"dxgi40",w,h) ||
        color.original!=400 || depth.original!=408 || aliases(color,depth)) return false;
    const Scene current{frame,w,h,color.data->imageViewSerial,depth.data->imageViewSerial};
    if ((stagedScene.color && stagedScene!=current) ||
        (pendingScene.color && pendingScene.frame==frame && pendingScene!=current)) return false;
    stagedScene=current;
    return true;
}

bool RedirectBatch::matchesCopy(const Input &copy,u32 frame) const {
    if (!pendingScene.color || pendingScene.frame!=frame || commands.size()!=1 || !copy.resolve ||
        copy.targetWidth!=int(pendingScene.width) || copy.targetHeight!=int(pendingScene.height)) return false;
    const auto &cmd=commands.front();
    if (!cmd.packet || !cmd.packet->nonIndexed || cmd.packet->draw.count!=3 || cmd.packet->draw.first ||
        cmd.packet->instances!=1 || cmd.packet->start || cmd.depth || cmd.color.original!=400 ||
        !cmd.packet->graphics->target.viewport || !cmd.packet->graphics->target.uncached) return false;
    const auto &depth=cmd.packet->slots.get(DrawSlots::PixelViews,116);
    const auto dst=copy.resolve("o0"),src=copy.resolve("ps-t0");
    const auto w=pendingScene.width,h=pendingScene.height;
    // An exact registered view is a conservative proof. Different views of
    // a common image require a renderer-side subresource check before use.
    return attachment(dst,"dxgi41",w,h) && dst.original==400 && attachment(src,"dxgi40",w,h) &&
           attachment(cmd.color,"dxgi26",w,h) && attachment(depth,"dxgi40",w,h) && depth.original==408 &&
           cmd.color.data->imageViewSerial==pendingScene.color && depth.data->imageViewSerial==pendingScene.depth &&
           src.data->imageViewSerial==pendingScene.depth && !aliases(dst,src) && !aliases(dst,cmd.color);
}

bool RedirectBatch::finish(const Input &in,const Output &ordinary,u32 frame) {
    if (ordinary.failed || ordinary.missingTexture) return false;
    if (in.redirectAfterCopy) {
        if (!matchesCopy(in,frame)) return false;
    } else {
        for (const auto &cmd:commands) if (cmd.color.original>=0) return false;
    }
    if (!accept(in,ordinary,commands)) return false;
    if (in.redirectAfterCopy) pendingScene={};
    else if (stagedScene.color) pendingScene=stagedScene;
    return true;
}

bool RedirectBatch::clear(size_t before,const View &image,const std::array<float,4> &color) {
    if (!active || before+commands.size()>=1024 || !writable(image,false)) return false;
    if (!privateOnly && color!=std::array<float,4>{}) return false;
    commands.push_back({before,image.record(),{},{},color});
    return true;
}

bool RedirectBatch::stage(size_t before,const std::array<View,9> &targets,std::unique_ptr<Packet> packet) {
    if (!active || before+commands.size()>=1024 || !packet || !packet->graphics) return false;
    const auto &pass=*packet->graphics;
    if (pass.unsupported || pass.target.route!=TargetRoute::Resource ||
        pass.target.secondaryMask || (pass.target.references&0xfeu)) return false;
    // UnbindAllRenderTargets must have really removed the other outputs.
    // An unmaterialized caller slot (-1) is not proof of unbinding (-2).
    for (unsigned i=1;i<8;++i) if (targets[i] || targets[i].original!=-2) return false;
    if (!writable(targets[0],packet->nonIndexed && pass.target.viewport && !pass.target.depth)) return false;
    if (pass.target.depth) {
        if (!writable(targets[8],false) || targets[8].data->width!=targets[0].data->width ||
            targets[8].data->height!=targets[0].data->height) return false;
    } else if (targets[8] || targets[8].original!=-2) return false;
    const auto color=targets[0].record(),depth=targets[8].record();
    if (aliases(color,depth)) return false;
    for (const auto &b:packet->slots.bindings)
        if (aliases(color,b.view) || aliases(depth,b.view)) return false;
    commands.push_back({before,color,depth,std::move(packet)});
    return true;
}
}
