struct BatchDraw {
    int64_t maxVertex=-1;
    Bound ib{};
    VkIndexType type{};
    std::array<Bound,16> vb{};
    std::array<VkDeviceSize,16> stride{};
    VkPipeline pipeline{};
    VkDescriptorSet extra{};
    ef::Draw draw{};
    u32 instances{},start{};
    struct Set { u32 slot; VkDescriptorSet original, replacement; std::vector<u32> offsets; };
    std::vector<Set> sets;
};

int slot_of(std::string_view name,std::string_view prefix) {
    if (!name.starts_with(prefix)) return -1;
    int n=0;
    for(char c:name.substr(prefix.size())) {
        if (c<'0' || c>'9' || n>127) return -1;
        n=n*10+c-'0';
    }
    return n;
}

ef::View game_view(Bound b,VkDeviceSize length,u32 stride,int id) {
    auto buf=rt->buffers.find(b.buffer);
    if (buf==rt->buffers.end() || b.offset>=buf->second.size) return {};
    length=std::min(length,buf->second.size-b.offset);
    auto data=std::make_shared<ef::Data>();
    data->stride=stride;
    const auto serial=buf->second.serial;
    data->bufferSerial=serial;data->bindingOffset=b.offset;
    data->identify_game_view(serial,b.offset,length);
    data->mapped=[b,length,serial] {
        auto current=rt->buffers.find(b.buffer);
        if (current==rt->buffers.end() || current->second.serial!=serial) return std::span<const unsigned char>{};
        return mapped_bytes(b,length);
    };
    return {data,0,size_t(length),int16_t(id)};
}

#include "sets.inl"
static std::shared_ptr<Upload> mesh_upload(const ef::Data &source) {
    auto buffer=std::shared_ptr<Upload>(new Upload{},[](Upload *p){release(*p);delete p;});
    if (!source.bytes || !upload(*source.bytes,*buffer)) return {};
    return buffer;
}
Bound geometry(VkCommandBuffer cmd,const ef::View &v,Upload **cached=nullptr) {
    if (!v.data) return {};
    std::shared_ptr<Upload> gpu;
    auto &cache=rt->meshes;
    if (!v.data->file.empty() && !v.data->revision) {
        auto &file=rt->uploads[v.data->file];
        if (!file && v.data->load()) file=mesh_upload(*v.data);
        if (!file) return {};
        gpu=file;
    } else gpu=cache.find(v,rt->frame,mesh_upload);
    if (!gpu) {
        const auto before=rt->streamBytes;
        auto result=snapshot(cmd,v);
        cache.streamed+=rt->streamBytes-before;
        return result;
    }
    if (gpu->bytes<=v.offset) return {};
    if (cached) *cached=gpu.get();
    rt->recordings[cmd].pins.push_back(gpu);
    return {gpu->buffer,v.offset};
}

bool prepare_packet(VkCommandBuffer cmd,const State &s,const Layout &layout,
    const ef::Input &in,const ef::Packet &packet,BatchDraw &draw) {
    draw.draw=packet.draw;draw.instances=packet.instances;draw.start=packet.start;
    if (!draw.instances || !draw.draw.count) return false;
    const auto &slots=packet.slots;
    if (slots.wideBlend && layout.wide) draw.pipeline=layout.wide;
    if (slots.ib.original==-2) return false;
    if (slots.ib.data && (slots.ib.original!=16 || slots.ib.offset)) {
        const auto width=slots.ib.index_width();
        if (!width) return false;
        auto data=slots.ib.read();
        if ((uint64_t(draw.draw.first)+draw.draw.count)*width>data.size()) return false;
        Upload *cached{};
        draw.ib=geometry(cmd,slots.ib,&cached);
        if (!draw.ib.buffer || draw.ib.offset%width!=0) return false;
        draw.type=width==2?VK_INDEX_TYPE_UINT16:VK_INDEX_TYPE_UINT32;
        u32 largest=0,smallest=UINT32_MAX;
        const auto key=std::make_tuple(slots.ib.offset+size_t(draw.draw.first)*width,draw.draw.count,width);
        if (cached && cached->bounds.contains(key)) {
            std::tie(smallest,largest)=cached->bounds.at(key);
            ++rt->meshes.indexHits;
        } else {
            for (size_t i=draw.draw.first;i<uint64_t(draw.draw.first)+draw.draw.count;++i) {
                const auto idx=index_at(data.data(),i,width);
                largest=std::max(largest,idx);smallest=std::min(smallest,idx);
            }
            if (cached && cached->bounds.size()<1024) cached->bounds.emplace(key,std::pair{smallest,largest});
            ++rt->meshes.indexChecks;
        }
        if (int64_t(smallest)+draw.draw.base<0) return false;
        draw.maxVertex=int64_t(largest)+draw.draw.base;
    } else if (draw.draw.first<in.first || uint64_t(draw.draw.first)+draw.draw.count>uint64_t(in.first)+in.count ||
               draw.draw.base!=in.base) return false;
    const auto strideAt=[&](size_t j){return layout.dynamicStride?u32(s.strides[j]):layout.stride[j];};
    for (size_t j=0;j<16;++j) {
        if (!layout.perVertex[j]) continue;
        auto v=slots.vb[j];
        const auto gameStride=strideAt(j);
        if (!gameStride && !v.data) continue;
        if (!s.vb[j].buffer) return false;
        if (!v.data || (v.original==int(j) && !v.offset)) continue;
        if (layout.dynamicStride && (!s.dynamicStride[j] || !s.bindVertices2)) return false;
        auto stride=j==2 && draw.pipeline?(gameStride==4?8u:16u):gameStride;
        auto src=v.data->sourceStride?v.data->sourceStride:v.data->stride;
        if (layout.dynamicStride && src>4) stride=src;
        if (src && src!=stride && src!=4) {
            if (j!=1 && j!=2) return false;
            v=v.repack(stride);
            if (!v) return false;
        }
        if (!stride || draw.maxVertex>=int64_t(v.size()/stride)) return false;
        if (layout.dynamicStride) draw.stride[j]=stride;
        if (v.original>=0 && size_t(v.original)<s.vb.size() && v.data->bufferSerial) {
            // Keep the reference on the original stream, including its
            // bound offset. Do not upload an entire mapped game buffer.
            const auto source=s.vb[v.original];
            auto found=rt->buffers.find(source.buffer);
            if (found==rt->buffers.end() || found->second.serial!=v.data->bufferSerial ||
                source.offset!=v.data->bindingOffset || source.offset+v.offset>=found->second.size) return false;
            draw.vb[j]={source.buffer,source.offset+v.offset};
        } else draw.vb[j]=geometry(cmd,v);
        if (!draw.vb[j].buffer) return false;
    }
    // Some passes split attributes of the same stream across bindings.
    // Resolve explicit replacements first, including higher numbered slots.
    for (size_t j=0;j<draw.vb.size();++j) {
        if (!layout.perVertex[j] || draw.vb[j].buffer || !strideAt(j)) continue;
        for (size_t k=0;k<draw.vb.size();++k) {
            if (!draw.vb[k].buffer || s.vb[j].buffer!=s.vb[k].buffer ||
                s.vb[j].offset!=s.vb[k].offset || strideAt(j)!=strideAt(k)) continue;
            if (draw.stride[k] && !s.dynamicStride[j]) return false;
            draw.vb[j]=draw.vb[k];
            draw.stride[j]=draw.stride[k];
            ++rt->aliasBindings;
            break;
        }
        if (draw.vb[j].buffer || !draw.ib.buffer) continue;
        auto original=rt->buffers.find(s.vb[j].buffer);
        if (original==rt->buffers.end() || s.vb[j].offset>=original->second.size) return false;
        auto available=original->second.size-s.vb[j].offset;
        if (s.sized[j]) available=std::min(available,s.sizes[j]);
        if (uint64_t(draw.maxVertex)>=available/strideAt(j)) return false;
    }
    if (packet.params && (draw.pipeline?layout.wideFx:layout.fx))
        prepare_fx(cmd,layout,packet,draw);
    return prepare_sets(cmd,s,layout,slots,draw);
}

void record_packet(VkCommandBuffer cmd, const State &s, const Layout &layout, const BatchDraw &draw) {
    for (auto &set:draw.sets) api.CmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,
        layout.layout->layout,set.slot,1,&set.replacement,u32(set.offsets.size()),set.offsets.data());
    if (draw.pipeline) api.CmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,draw.pipeline);
    if (draw.extra) api.CmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,
        layout.layout->extended,layout.layout->extras,1,&draw.extra,0,nullptr);
    for (u32 i=0;i<draw.vb.size();++i) if (draw.vb[i].buffer) {
        if (draw.stride[i]) s.bindVertices2(cmd,i,1,&draw.vb[i].buffer,&draw.vb[i].offset,nullptr,&draw.stride[i]);
        else api.CmdBindVertexBuffers(cmd,i,1,&draw.vb[i].buffer,&draw.vb[i].offset);
    }
    if (draw.ib.buffer) api.CmdBindIndexBuffer(cmd,draw.ib.buffer,draw.ib.offset,draw.type);
    api.CmdDrawIndexed(cmd,draw.draw.count,draw.instances,draw.draw.first,draw.draw.base,draw.start);
    if (draw.ib.buffer) {
        if (s.indexSize) s.bindIndex2(cmd,s.ib.buffer,s.ib.offset,s.indexSize,s.type);
        else api.CmdBindIndexBuffer(cmd,s.ib.buffer,s.ib.offset,s.type);
    }
    for (u32 i=0;i<draw.vb.size();++i) if (draw.vb[i].buffer) {
        if (s.sized[i] || draw.stride[i]) s.bindVertices2(cmd,i,1,&s.vb[i].buffer,&s.vb[i].offset,
            s.sized[i]?&s.sizes[i]:nullptr,draw.stride[i]?&s.strides[i]:nullptr);
        else api.CmdBindVertexBuffers(cmd,i,1,&s.vb[i].buffer,&s.vb[i].offset);
    }
    if (draw.pipeline) api.CmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,s.pipeline);
    for (auto &set:draw.sets) {
        auto &offsets=s.sets[set.slot].offsets;
        api.CmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,layout.layout->layout,set.slot,
            1,&set.original,u32(offsets.size()),offsets.data());
    }
}

// Compare two adjacent game frames using mapped data and bindings. Never
// issue a GPU readback or log raw transforms and coordinates.
static void sample_draw(State &s,const Layout &layout,const ef::Input &in,const ef::Output &out,
    std::span<const BatchDraw> batch={}) {
    const auto start=rt->sampleStart.load();
    const u32 sample=rt->frame-start;
    if (!start || sample>=2 || rt->samples.size()>=384) return;
    std::ostringstream row;
    row<<std::hex<<in.hash<<std::dec<<"["<<in.first<<"+"<<in.count<<"]"
       <<" i="<<in.start<<"+"<<in.instances<<" outputs="<<in.outputs
       <<" "<<(out.failed?"error":out.skip?"skip":"game")<<"+"<<out.draws.size();
    if (!out.draws.empty()) {
        auto &packet=out.draws.front();
        const auto &slots=packet.slots;
        row<<" index="<<packet.draw.count<<" vb=";
        for (u32 i=0;i<4;++i) {
            const auto &v=slots.vb[i];
            if (i) row<<",";
            row<<(layout.dynamicStride?s.strides[i]:layout.stride[i])<<"/"<<(v.data?v.data->stride:0);
        }
        row<<" wide="<<slots.wideBlend<<"/"<<bool(layout.wide)
           <<" t0="<<in.vertex.stride[0]<<"/"<<bool(slots.get(ef::DrawSlots::VertexViews,0).data)
           <<" cb=";
        for (u32 i=0;i<5;++i) {
            if (i) row<<",";
            row<<in.vsSize[i];
            const auto &v=slots.get(ef::DrawSlots::VertexConstants,i);
            if (v.data && (v.original<0 || v.offset)) row<<"*";
        }
        row<<" materials=";
        for (auto i:in.materials) {
            row<<i;
            if (i>=0) {
                const auto &v=slots.get(ef::DrawSlots::PixelViews,i);
                if (v.data && v.original<0) row<<"*";
            }
            row<<",";
        }
        row<<" fx="<<bool(packet.params)<<"/"<<bool(slots.wideBlend && layout.wide?layout.wideFx:layout.fx);
        const auto &targets=s.dynamicTargets.known?s.dynamicTargets:layout.targets;
        const auto extent=s.dynamicTargets.known?s.dynamicExtent:s.framebuffer?s.framebuffer->extent:VkExtent2D{};
        row<<" extent="<<extent.width<<"x"<<extent.height<<" depth="<<in.depth;
        if (in.depth) {
            auto depth=target_view(s,targets,8);
            if (depth.data) row<<"@"<<std::hex<<depth.data->identity<<std::dec;
            auto found=rt->desc.imageViews.find(attachment_view(s,targets,8));
            if (found!=rt->desc.imageViews.end()) {
                auto &view=found->second;
                row<<" mip="<<view.level<<" layer="<<view.layer<<"+"<<view.layers;
            }
            using D=ef::SampledDepth;
            row<<" test="<<s.depth.get(start,layout.dynamicDepth,D::Test,layout.depthTest)
               <<" write="<<s.depth.get(start,layout.dynamicDepth,D::Write,layout.depthWrite)
               <<" cmp="<<s.depth.get(start,layout.dynamicDepth,D::Compare,int(layout.depthCompare))
               <<" stencil="<<s.depth.get(start,layout.dynamicDepth,D::Stencil,layout.stencil);
            if (layout.dynamicDepth) row<<" dynamic="<<layout.dynamicDepth;
        }
        for (auto index:{2,1,3}) {
            if (in.vsSize[index]<4000) continue;
            const auto &reg=layout.vs.cb[index];
            u32 offset=0;
            const auto *entry=descriptor(s,reg,offset);
            row<<" block="<<reg.set<<"."<<reg.binding<<"/"<<reg.size<<" range=";
            if (!entry || !entry->buffer.buffer) row<<"missing";
            else if (entry->buffer.range==VK_WHOLE_SIZE) row<<"whole";
            else row<<entry->buffer.range;
            auto window=binding_view(s,layout,"vs-cb"+std::to_string(index));
            row<<" window="<<index<<"/"<<window.size();
            if (in.outputs && !batch.empty()) {
                ef::PoseSample pose;
                ef::PoseSample::CallerIndices caller;
                u32 native=0,shared=0,separate=0;
                for (size_t i=0;i<batch.size();++i) {
                    const auto &draw=batch[i];
                    if (!draw.ib.buffer && !caller.width) {
                        const auto width=s.type==VK_INDEX_TYPE_UINT16?2u:4u;
                        const auto offset=s.ib.offset+uint64_t(in.first)*width;
                        const auto local=local_indices(s);
                        const auto bytes=uint64_t(in.count)*width;
                        caller={local?local->read(offset,bytes):mapped_bytes({s.ib.buffer,offset},bytes),width,in.first};
                    }
                    const auto a=draw.vb[0],b=draw.vb[3];
                    const bool same=b.buffer && b.buffer==a.buffer && b.offset==a.offset;
                    if (layout.perVertex[3]) {
                        if (!b.buffer) ++native;
                        else if (same) ++shared;
                        else ++separate;
                    }
                    pose.add(out.draws[i],index,layout.wide?layout.blendOffset:UINT32_MAX,caller,same);
                }
                if (layout.perVertex[3]) row<<" vb3="<<native<<"/"<<shared<<"/"<<separate;
                if (pose.configs || pose.vertices) {
                    row<<" config="<<std::hex<<pose.config<<" pos="<<pose.positions<<"/"<<pose.history
                       <<" blend="<<pose.blend<<" bones="<<pose.current<<"/"<<pose.previous<<std::dec
                       <<" sampled="<<pose.configs<<","<<pose.vertices<<","<<pose.oldVertices<<","
                       <<pose.matrices<<","<<pose.oldMatrices;
                }
            }
            if (window.size()<256 || !window.data || !window.data->mapped) continue;
            window.length=256;
            auto bytes=window.read();
            if (bytes.size()!=256) {row<<" unmapped";break;}
            alignas(64) std::array<unsigned char,256> data;
            ef::copy_mapped(data.data(),bytes.data(),data.size());
            auto digest=ef::crc32c(data.data(),data.size());
            row<<" root="<<std::hex<<ef::crc32c(data.data()+48,12)<<" header="<<digest<<std::dec;
            row<<" instance="<<rt->scripts.value("$\\efmiv1\\draw_call_has_modded_instance")
               <<"/"<<rt->scripts.value("$\\efmiv1\\draw_call_has_unknown_instance");
            if (s.instances.size()<512) s.instances.push_back({window,in.hash,digest});
            break;
        }
    }
    ++rt->samples[row.str()][sample];
}

bool scripted_draw(VkCommandBuffer cmd,State &s,u32 hash,u32 count,u32 instances,u32 first,int base,u32 start) {
    auto found=rt->pipelines.find(s.pipeline);
    if (found==rt->pipelines.end()) return false;
    auto &layout=found->second;
    ef::Input in{hash,count,first,instances,start};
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
            auto v=game_view(s.vb[i],s.sized[i]?s.sizes[i]:VK_WHOLE_SIZE,stride,i);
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
    auto result=[&]{ Timing::Measure timer{rt->scriptCost};return rt->scripts.execute(in); }();
    if (rt->sampleStart && (result.failed || result.draws.empty())) sample_draw(s,layout,in,result);
    Timing::Measure bindTimer{rt->bindCost};
    ++rt->scripted;
    if (result.failed) {++rt->fallback;return false;}
    if (result.draws.empty()) {
        if (result.skip) ++rt->skipped;
        return result.skip;
    }
    if (!layout.fixed) {++rt->unavailable;return false;}
    std::vector<BatchDraw> batch(result.draws.size());
    for (size_t i=0;i<batch.size();++i) if (!prepare_packet(cmd,s,layout,in,result.draws[i],batch[i])) {
        if (rt->reasons.size()<512) {
            std::ostringstream msg;
            msg<<"ib="<<std::hex<<hash<<std::dec<<" count="<<count<<" draw="<<i<<" strides(game/mod)";
            for (size_t j=0;j<layout.stride.size();++j) if (layout.perVertex[j]) {
                const auto &v=result.draws[i].slots.vb[j];
                msg<<" vb"<<j<<"="<<layout.stride[j]<<"/"<<(v.data?v.data->stride:0);
            }
            msg<<" wide="<<result.draws[i].slots.wideBlend<<" variant="<<bool(layout.wide);
            ++rt->reasons[msg.str()];
        }
        ++rt->fallback;
        return false;
    }
    // Compare only CPU-resident replacement records. Shadows and outlines
    // use different shader families and need not share the colour config.
    if (in.depth && (in.outputs==3 || in.outputs==31) && in.materials[0]>=0 &&
        in.instances==1 && result.draws.front().slots.wideBlend) {
        using D=ef::SampledDepth;
        const auto compare=s.depth.get(rt->sampleStart.load(),layout.dynamicDepth,D::Compare,int(layout.depthCompare));
        const auto stencil=s.depth.get(rt->sampleStart.load(),layout.dynamicDepth,D::Stencil,layout.stencil);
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
    if (rt->sampleStart) sample_draw(s,layout,in,result,batch);
    for(auto &item:batch) record_packet(cmd,s,layout,item);
    ++rt->replaced;
    return result.skip;
}
