#include "vulkan/runtime_state.h"
#include "vulkan/hooks.h"
#include "packet.h"
#include "pose_sample.h"
#include "uid/service.h"
#include "vulkan/slot.h"
#include "vulkan/frame/frame.h"
#include <algorithm>

namespace ef::vk {
static bool scripted_draw(VkCommandBuffer cmd,CommandState &s,u32 hash,u32 count,u32 instances,u32 first,int base,u32 start) {
    auto found=rt->pipelines.find(s.pipeline);
    if (found==rt->pipelines.end()) return false;
    auto &layout=found->second;
    ef::Input in{hash,count,first,instances,start};
    if (rt->scripts.stats().uidLegacy) {
        const auto labels=uid::confirmed();
        in.uidControlled=labels.controlled;
        in.uidHidden=labels.hidden;
    }
    in.base=base;in.width=rt->windowW;in.height=rt->windowH;
    const auto &targets=s.dynamicTargets.known?s.dynamicTargets:layout.targets;
    in.outputs=targets.known?targets.colors:layout.ps.outputs;
    in.depth=targets.depth;
    if (targets.known) {
        const auto extent=s.dynamicTargets.known?s.dynamicExtent:s.framebuffer?s.framebuffer->extent:VkExtent2D{};
        in.targetWidth=(targets.colors&1)?int(extent.width):-1;
        in.targetHeight=(targets.colors&1)?int(extent.height):-1;
    }
    material_bindings(s,layout,in);
    if (rt->scripts.stats().shaderPredicates) {
        if (!layout.shaderMatches) {
            const auto &rules=rt->scripts.shader_predicates();
            std::span<const TextureSample> samples;
            if (auto source=layout.pixelSource;source && !layout.ps.sampled.empty() &&
                std::any_of(rules.begin(),rules.end(),[](const auto &r){return !r.samples.empty();})) {
                if (!source->samples) source->samples=direct_samples(source->original,layout.ps);
                samples=*source->samples;
            }
            layout.shaderMatches=match_declarations(layout.vs,layout.ps,rules,samples);
        }
        const auto &matched=*layout.shaderMatches;
        in.shaderCommands=matched.commands;
        if (matched.vertex) in.vertexFilter=*matched.vertex;
        if (matched.pixel && in.pixelFilter==-1.f) in.pixelFilter=*matched.pixel;
    }
    auto declare=[](auto &shader,auto &sizes,auto &stage) {
        for(size_t i=0;i<shader.cb.size() && i<sizes.size();++i) {
            auto &r=shader.cb[i];
            sizes[i]=(r.used+15)/16;
            stage.cbType[i]=r.used?(r.indexed?2:1):0;
        }
        for(size_t i=0;i<shader.t.size() && i<stage.type.size();++i) {
            auto &r=shader.t[i];
            const bool structured=r.type==VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            stage.type[i]=structured?2:1;
            stage.dimension[i]=r.sampled2D?4:1;
            stage.stride[i]=structured?r.stride:0;
        }
    };
    declare(layout.vs,in.vsSize,in.vertex);
    declare(layout.ps,in.psSize,in.pixel);
    in.resolve=[&](std::string_view name)->ef::View {
        if (name=="od") return target_view(s,targets,8);
        if (auto i=slot_of(name,"o");i>=0 && i<8) return target_view(s,targets,i);
        if (auto i=slot_of(name,"vb");i>=0 && i<16) {
            auto stride=layout.dynamicStride?u32(s.strides[i]):layout.stride[i];
            auto v=game_view(s.vb[i],s.sized[i]?s.sizes[i]:VK_WHOLE_SIZE,stride,i,&s);
            if (v && stride && base>=0) {
                v.data->filterLookup=[binding=s.vb[i],stride,base,count,first] {
                    const auto pos=binding.offset+uint64_t(base)*stride;
                    auto bytes=mapped_bytes({binding.buffer,pos},uint64_t(stride)*((3ull*count+10)/20+3));
                    if (bytes.empty()) return 0.f;
                    auto hash=region_crc(rt->buffers.at(binding.buffer),pos,bytes);
                    return rt->scripts.filter(hash,count,first);
                };
            }
            return v;
        }
        if (name=="ib") {
            auto v=game_view(s.ib,s.indexSize?s.indexSize:VK_WHOLE_SIZE,s.type==VK_INDEX_TYPE_UINT16?2:4,16);
            if (v.data) {
                v.data->format=s.type==VK_INDEX_TYPE_UINT16?"r16_uint":"r32_uint";
                if (auto local=local_indices(s))
                    v.data->mapped=[local,offset=s.ib.offset,size=v.length] {return local->read(offset,size);};
            }
            v.filter=rt->scripts.filter(hash,count,first);
            return v;
        }
        auto v=binding_view(s,layout,name);
        if (auto i=slot_of(name,"ps-t");i>=0 && i<128 && v.data && v.data->image) {
            auto fmt=v.data->format.starts_with("dxgi")?std::atoi(v.data->format.c_str()+4):0;
            v.filter=rt->scripts.filter(in.imageHashes[i],count,first,fmt);
        }
        return v;
    };
    auto result=[&]{ Timing::Measure timer{rt->metrics.scriptCost};return rt->scripts.execute(in); }();
    if (rt->metrics.sampleStart && (result.failed || result.draws.empty())) sample_draw(s,layout,in,result);
    Timing::Measure bindTimer{rt->metrics.bindCost};
    ++rt->metrics.scripted;
    if (result.failed) {++rt->metrics.fallback;return false;}
    if (result.draws.empty()) {
        if (result.skip) ++rt->metrics.skipped;
        return result.skip;
    }
    if (!layout.fixed) {++rt->metrics.unavailable;return false;}
    std::vector<BatchDraw> batch(result.draws.size());
    for (size_t i=0;i<batch.size();++i) if (!prepare_packet(cmd,s,layout,in,result.draws[i],batch[i])) {
        if (rt->metrics.reasons.size()<512) {
            std::ostringstream msg;
            msg<<"ib="<<std::hex<<hash<<std::dec<<" count="<<count<<" draw="<<i<<" strides(game/mod)";
            for (size_t j=0;j<layout.stride.size();++j) if (layout.perVertex[j]) {
                const auto &v=result.draws[i].slots.vb[j];
                msg<<" vb"<<j<<"="<<layout.stride[j]<<"/"<<(v.data?v.data->stride:0);
            }
            msg<<" wide="<<result.draws[i].slots.wideBlend<<" variant="<<bool(layout.wide)
               <<" step="<<batch[i].step<<" outputs="<<in.outputs<<" custom="<<bool(result.draws[i].graphics)
               <<" vs="<<std::hex<<layout.vs.fingerprint<<" ps="<<layout.ps.fingerprint;
            ++rt->metrics.reasons[msg.str()];
        }
        ++rt->metrics.fallback;
        return false;
    }
    // Compare only CPU-resident replacement records. Shadows and outlines
    // use different shader families and need not share the colour config.
    if (in.depth && (in.outputs==3 || in.outputs==31) && in.materials[0]>=0 &&
        in.instances==1 && result.draws.front().slots.wideBlend) {
        using D=ef::SampledDepth;
        const auto compare=s.depth.get(rt->metrics.sampleStart.load(),layout.dynamicDepth,D::Compare,int(layout.depthCompare));
        const auto stencil=s.depth.get(rt->metrics.sampleStart.load(),layout.dynamicDepth,D::Stencil,layout.stencil);
        const bool colour=in.outputs==3;
        if (colour?(compare==VK_COMPARE_OP_EQUAL && !stencil):compare==VK_COMPARE_OP_GREATER_OR_EQUAL) {
            const auto &part=result.draws.front();
            const auto view=rt->desc.imageViews.find(attachment_view(s,targets,8));
            if (view!=rt->desc.imageViews.end()) for (auto i:{2,1,3}) {
                if (in.vsSize[i]<4000) continue;
                const auto cb=ef::PoseSample::resident(part.slots.get(ef::DrawSlots::VertexConstants,i));
                if (cb.size()<ef::InstanceWindow::size) continue;
                const u32 region[]={in.first,in.count,in.start,part.draw.first,part.draw.count,part.start};
                rt->transitions.pass(view->second.serial,in.hash,ef::crc32c(region,sizeof(region)),
                    ef::crc32c(cb.data(),ef::InstanceWindow::size),colour);
                break;
            }
        }
    }
    if (rt->metrics.sampleStart) sample_draw(s,layout,in,result,batch);
    if (result.nativeOnly) rt->metrics.nativeDraws+=batch.size();
    if (in.rainSlot>=0 && !in.singleRainSample)
        for (const auto &packet:result.draws)
            if (packet.namedMaterial && packet.slots.get(ef::DrawSlots::PixelViews,in.rainSlot).data) ++rt->metrics.rainMaps;
    if (in.discardSlot>=0)
        for (const auto &packet:result.draws)
            if (packet.namedMaterial && packet.slots.get(ef::DrawSlots::PixelViews,in.discardSlot).data) ++rt->metrics.discardMaps;
    for (size_t i=0;i<batch.size();++i) {
        record_packet(cmd,s,layout,batch[i]);
        if (result.draws[i].opacity) observe_translucent(s,layout,result.draws[i],batch[i]);
        if (batch[i].noFade) ++rt->metrics.noFade;
        if (batch[i].keptMesh) ++rt->metrics.customKept;
        else if (result.draws[i].graphics) ++rt->metrics.customDraws;
    }
    ++rt->metrics.replaced;
    return result.skip;
}

static bool replace(VkCommandBuffer cmd, u32 count, u32 instances, u32 first, int base, u32 start) {
    std::unique_lock lock(rt->guard,std::try_to_lock);
    if (!lock) {
        const auto waiting=std::chrono::steady_clock::now();
        lock.lock();
        const auto ns=uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now()-waiting).count());
        ++rt->metrics.lockStalls;
        rt->metrics.lockWait.ns+=ns;
        rt->metrics.longestLockNs=std::max(rt->metrics.longestLockNs,ns);
    }
    sample_menu_key(GetTickCount64());
    rt->clock.drew=true;
    auto found = rt->commands.find(cmd);
    if (found == rt->commands.end()) return false;
    ++found->second.indexed;
    if (rt->uiProbe.sampling()) rt->uiProbe.observe(cmd,found->second,count,instances,first,base,start);
    const bool wanted=rt->scripts.wants_draw(count,first,base);
    if (!wanted && !rt->hunting.candidate(count,first,start)) return false;
    auto &s = found->second;
    auto inspect=[&](std::optional<u32> hash={}) {
        return rt->hunting.active() && rt->hunting.consider(s,{count,instances,first,start,base,true,hash});
    };
    const u32 width = s.type == VK_INDEX_TYPE_UINT16 ? 2 : s.type == VK_INDEX_TYPE_UINT32 ? 4 : 0;
    auto ib = rt->buffers.find(s.ib.buffer);
    if (!width || ib == rt->buffers.end()) return inspect();
    const auto offset=s.ib.offset+uint64_t(first)*width, bytes=uint64_t(count)*width;
    if (s.indexSize && (uint64_t(first)+count)*width>s.indexSize) return inspect();
    const auto local=local_indices(s);
    const auto data=local?local->read(offset,bytes):mapped_bytes({s.ib.buffer,offset},bytes);
    if (data.size()!=bytes) {if (wanted) ++rt->metrics.unmapped;return inspect();}
    if (wanted) ++rt->metrics.tested;
    // Unsubmitted contents must never populate the shared per-frame memo.
    const auto hash=(local || !wanted)?ef::crc32c(data.data(),data.size()):region_crc(ib->second,offset,data);
    if (inspect(hash)) return true;
    if (wanted && rt->scripts.interested(hash,count,first,base)) {
        if (rt->clock.before_script(GetTickCount64())) end_frame('D');
        s.lastScript=rt->clock.lastScript;
        try { return scripted_draw(cmd,s,hash,count,instances,first,base,start); }
        catch (...) { ++rt->metrics.fallback;return false; }
    }
    return false;
}
void VKAPI_CALL onCmdDrawIndexed(VkCommandBuffer cmd, u32 count, u32 instances, u32 first, int base, u32 start) {
    ++rt->metrics.draws;
    if (!count || !instances || !active.load() || !replace(cmd, count, instances, first, base, start))
        api.CmdDrawIndexed(cmd, count, instances, first, base, start);
}
} // namespace ef::vk
