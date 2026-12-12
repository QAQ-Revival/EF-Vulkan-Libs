VkResult VKAPI_CALL onCreateShaderModule(VkDevice d,const VkShaderModuleCreateInfo *ci,const VkAllocationCallbacks *a,VkShaderModule *out) {
    auto result=api.CreateShaderModule(d,ci,a,out);
    if (result==VK_SUCCESS && d==active.load()) {
        try {
            auto reflected=ef::reflect({ci->pCode,ci->codeSize/4});
            std::unique_lock lock(rt->guard);
            if ((reflected.outputs==3 || reflected.outputs==31) && !rt->scripts.shader_rules().empty() && rt->fxLayout)
                rt->desc.fragments[*out].original.assign(ci->pCode,ci->pCode+ci->codeSize/4);
            rt->desc.shaders[*out]=std::move(reflected);
        } catch (...) { ++rt->unavailable; }
    }
    return result;
}
void VKAPI_CALL onDestroyShaderModule(VkDevice d,VkShaderModule m,const VkAllocationCallbacks *a) {
    if (d==active.load()) {
        std::unique_lock lock(rt->guard);
        auto it=rt->desc.fragments.find(m);
        if (it!=rt->desc.fragments.end()) {
            for (auto &[_,module]:it->second.variants) if (module) api.DestroyShaderModule(d,module,nullptr);
            rt->desc.fragments.erase(it);
        }
        rt->desc.shaders.erase(m);
    }
    api.DestroyShaderModule(d,m,a);
}
VkResult VKAPI_CALL onCreatePipelineLayout(VkDevice d,const VkPipelineLayoutCreateInfo *ci,const VkAllocationCallbacks *a,VkPipelineLayout *out) {
    auto result=api.CreatePipelineLayout(d,ci,a,out);
    if (result==VK_SUCCESS && d==active.load()) {
        auto clone=std::make_shared<PipelineLayout>();
        clone->d=d;
        if (api.CreatePipelineLayout(d,ci,nullptr,&clone->layout)==VK_SUCCESS) {
            if (rt->fxLayout && !ci->flags && ci->setLayoutCount && ci->setLayoutCount<rt->maxSets) {
                auto more=*ci;
                std::vector<VkDescriptorSetLayout> sets(ci->pSetLayouts,ci->pSetLayouts+ci->setLayoutCount);
                sets.push_back(rt->fxLayout);
                more.setLayoutCount=u32(sets.size());more.pSetLayouts=sets.data();
                clone->extras=ci->setLayoutCount;
                if (api.CreatePipelineLayout(d,&more,nullptr,&clone->extended)!=VK_SUCCESS) clone->extended=nullptr;
            }
            std::unique_lock lock(rt->guard);
            rt->layouts[*out]=clone;
        }
    }
    return result;
}
void VKAPI_CALL onDestroyPipelineLayout(VkDevice d,VkPipelineLayout layout,const VkAllocationCallbacks *a) {
    if (d==active.load()) {std::unique_lock lock(rt->guard);rt->layouts.erase(layout);}
    api.DestroyPipelineLayout(d,layout,a);
}
static bool dynamic(VkDescriptorType t) {
    return t==VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC || t==VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC;
}
static bool buffer_type(VkDescriptorType t) {
    return dynamic(t) || t==VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER || t==VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
}
static bool image_type(VkDescriptorType t) {
    return t<=VK_DESCRIPTOR_TYPE_STORAGE_IMAGE || t==VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT;
}
VkResult VKAPI_CALL onCreateDescriptorSetLayout(VkDevice d,const VkDescriptorSetLayoutCreateInfo *ci,const VkAllocationCallbacks *a,VkDescriptorSetLayout *out) {
    auto result=api.CreateDescriptorSetLayout(d,ci,a,out);
    if (result==VK_SUCCESS && d==active.load() && ci->bindingCount && !ci->flags) {
        auto shape=std::make_shared<SetShape>();
        shape->device=d;
        shape->bindings.reserve(ci->bindingCount);
        for(u32 i=0;i<ci->bindingCount;++i) {
            const auto &b=ci->pBindings[i];
            if (b.descriptorType>VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT || b.descriptorCount>4096) return result;
            if (b.descriptorCount) shape->bindings.push_back({b.binding,b.descriptorType,b.descriptorCount});
        }
        std::sort(shape->bindings.begin(),shape->bindings.end(),[](auto &x,auto &y){return x.binding<y.binding;});
        u32 first=0;
        for(auto &b:shape->bindings) {
            b.first=first;
            first+=b.descriptorCount;
            b.dynamicFirst=shape->dynamicCount;
            if (dynamic(b.descriptorType)) shape->dynamicCount+=b.descriptorCount;
        }
        if (api.CreateDescriptorSetLayout(d,ci,nullptr,&shape->replica)==VK_SUCCESS) {
            std::unique_lock lock(rt->guard);
            rt->desc.shapes[*out]=shape;
        }
    }
    return result;
}
void VKAPI_CALL onDestroyDescriptorSetLayout(VkDevice d,VkDescriptorSetLayout layout,const VkAllocationCallbacks *a) {
    if (d==active.load()) {std::unique_lock lock(rt->guard);rt->desc.shapes.erase(layout);}
    api.DestroyDescriptorSetLayout(d,layout,a);
}
VkResult VKAPI_CALL onAllocateDescriptorSets(VkDevice d,const VkDescriptorSetAllocateInfo *ci,VkDescriptorSet *sets) {
    auto r=api.AllocateDescriptorSets(d,ci,sets);
    if (r==VK_SUCCESS && d==active.load()) {
        std::unique_lock lock(rt->guard);
        for(u32 i=0;i<ci->descriptorSetCount;++i) {
            auto it=rt->desc.shapes.find(ci->pSetLayouts[i]);
            if (it!=rt->desc.shapes.end()) rt->desc.sets[sets[i]]={ci->descriptorPool,it->second,++rt->desc.nextVersion};
        }
    }
    return r;
}
VkResult VKAPI_CALL onFreeDescriptorSets(VkDevice d,VkDescriptorPool pool,u32 n,const VkDescriptorSet *sets) {
    if (d==active.load()) {
        std::unique_lock lock(rt->guard);
        for (u32 i=0;i<n;++i) rt->desc.sets.erase(sets[i]);
    }
    return api.FreeDescriptorSets(d,pool,n,sets);
}
void discard_pool(VkDevice d,VkDescriptorPool pool) {
    if (d==active.load()) {
        std::unique_lock lock(rt->guard);
        std::erase_if(rt->desc.sets,[&](auto &v){return v.second.pool==pool;});
    }
}
VkResult VKAPI_CALL onResetDescriptorPool(VkDevice d,VkDescriptorPool pool,VkDescriptorPoolResetFlags flags) {
    discard_pool(d,pool);
    return api.ResetDescriptorPool(d,pool,flags);
}
void VKAPI_CALL onDestroyDescriptorPool(VkDevice d,VkDescriptorPool pool,const VkAllocationCallbacks *a) {
    discard_pool(d,pool);
    api.DestroyDescriptorPool(d,pool,a);
}

static void track_write(GameSet &set,u32 index,VkDescriptorType type,const void *data) {
    if (!data) return;
    auto &entry=set.values[index];
    if (buffer_type(type)) memcpy(&entry.buffer,data,sizeof(entry.buffer));
    else if (image_type(type)) memcpy(&entry.image,data,sizeof(entry.image));
    else if (type==VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER || type==VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER)
        memcpy(&entry.texel,data,sizeof(entry.texel));
}
void VKAPI_CALL onUpdateDescriptorSets(VkDevice d,u32 writes,const VkWriteDescriptorSet *w,u32 copies,const VkCopyDescriptorSet *c) {
    if (d==active.load()) {
        std::unique_lock lock(rt->guard);
        auto &sets=rt->desc.sets;
        for(u32 i=0;i<writes;++i) {
            auto found=sets.find(w[i].dstSet);
            if (found==sets.end()) continue;
            found->second.version=++rt->desc.nextVersion;
            auto binding=found->second.shape->find(w[i].dstBinding);
            if (!binding) continue;
            if (w[i].dstArrayElement+w[i].descriptorCount>binding->descriptorCount) ++rt->desc.spanningWrites;
            auto type=w[i].descriptorType;
            for(u32 j=0;j<w[i].descriptorCount;++j) {
                const void *src=nullptr;
                if (buffer_type(type)) src=w[i].pBufferInfo+j;
                else if (image_type(type)) src=w[i].pImageInfo+j;
                else if (type==VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER || type==VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER)
                    src=w[i].pTexelBufferView+j;
                track_write(found->second,binding->first+w[i].dstArrayElement+j,type,src);
            }
        }
        for(u32 i=0;i<copies;++i) {
            auto from=sets.find(c[i].srcSet),to=sets.find(c[i].dstSet);
            if (to==sets.end()) continue;
            to->second.version=++rt->desc.nextVersion;
            auto dst=to->second.shape->find(c[i].dstBinding);
            if (!dst) continue;
            auto src=from==sets.end()?nullptr:from->second.shape->find(c[i].srcBinding);
            if (c[i].dstArrayElement+c[i].descriptorCount>dst->descriptorCount ||
                (src && c[i].srcArrayElement+c[i].descriptorCount>src->descriptorCount)) ++rt->desc.spanningCopies;
            for(u32 j=0;j<c[i].descriptorCount;++j) {
                auto key=dst->first+c[i].dstArrayElement+j;
                if (src) {
                    auto original=from->second.values.find(src->first+c[i].srcArrayElement+j);
                    if (original!=from->second.values.end()) {to->second.values[key]=original->second;continue;}
                }
                to->second.values.erase(key);
            }
        }
    }
    api.UpdateDescriptorSets(d,writes,w,copies,c);
}

VkResult onCreateDescriptorUpdateTemplate(PFN_vkCreateDescriptorUpdateTemplate next,VkDevice d,const VkDescriptorUpdateTemplateCreateInfo *ci,
        const VkAllocationCallbacks *a,VkDescriptorUpdateTemplate *out) {
    auto r=next(d,ci,a,out);
    if (r==VK_SUCCESS && d==active.load() && ci->templateType==VK_DESCRIPTOR_UPDATE_TEMPLATE_TYPE_DESCRIPTOR_SET) {
        std::unique_lock lock(rt->guard);
        rt->desc.templates[*out].assign(ci->pDescriptorUpdateEntries,ci->pDescriptorUpdateEntries+ci->descriptorUpdateEntryCount);
    }
    return r;
}
void onDestroyDescriptorUpdateTemplate(PFN_vkDestroyDescriptorUpdateTemplate next,VkDevice d,VkDescriptorUpdateTemplate t,const VkAllocationCallbacks *a) {
    if (d==active.load()) {std::unique_lock lock(rt->guard);rt->desc.templates.erase(t);}
    next(d,t,a);
}
void onUpdateDescriptorSetWithTemplate(PFN_vkUpdateDescriptorSetWithTemplate next,VkDevice d,VkDescriptorSet set,VkDescriptorUpdateTemplate t,const void *data) {
    if (d==active.load()) {
        std::unique_lock lock(rt->guard);
        auto &registry=rt->desc;
        auto found=registry.sets.find(set);
        auto pattern=registry.templates.find(t);
        if (found!=registry.sets.end()) found->second.version=++registry.nextVersion;
        if (found!=registry.sets.end() && pattern!=registry.templates.end()) {
            for(auto &e:pattern->second) {
                auto binding=found->second.shape->find(e.dstBinding);
                if (!binding) continue;
                if (e.dstArrayElement+e.descriptorCount>binding->descriptorCount) ++registry.spanningTemplates;
                for(u32 j=0;j<e.descriptorCount;++j)
                    track_write(found->second,binding->first+e.dstArrayElement+j,e.descriptorType,
                        static_cast<const unsigned char *>(data)+e.offset+e.stride*j);
            }
        }
    }
    next(d,set,t,data);
}
static void track_sets(VkCommandBuffer cmd,u32 first,u32 n,const VkDescriptorSet *sets,u32 m,const u32 *offsets) {
    if (active.load()) {
        std::unique_lock lock(rt->guard);
        auto &state=rt->commands[cmd];
        u32 pos=0;
        for(u32 i=0;i<n && first+i<state.sets.size();++i) {
            auto &binding=state.sets[first+i];
            binding={sets[i]};
            auto it=rt->desc.sets.find(sets[i]);
            if (it==rt->desc.sets.end()) {if(m) pos=m; continue;}
            auto count=it->second.shape->dynamicCount;
            if (count && count<=m-pos) {
                binding.offsets.assign(offsets+pos,offsets+pos+count);
                pos+=count;
            }
        }
    }
}
void VKAPI_CALL onCmdBindDescriptorSets(VkCommandBuffer cmd,VkPipelineBindPoint point,VkPipelineLayout layout,
        u32 first,u32 n,const VkDescriptorSet *sets,u32 m,const u32 *offsets) {
    if (point==VK_PIPELINE_BIND_POINT_GRAPHICS) track_sets(cmd,first,n,sets,m,offsets);
    api.CmdBindDescriptorSets(cmd,point,layout,first,n,sets,m,offsets);
}
void onCmdBindDescriptorSets2(PFN_vkCmdBindDescriptorSets2 next,VkCommandBuffer cmd,const VkBindDescriptorSetsInfo *i) {
    if (i->stageFlags&VK_SHADER_STAGE_ALL_GRAPHICS)
        track_sets(cmd,i->firstSet,i->descriptorSetCount,i->pDescriptorSets,i->dynamicOffsetCount,i->pDynamicOffsets);
    next(cmd,i);
}

static const Descriptor *descriptor(const State &s,const ef::Register &slot,u32 &offset) {
    if (slot.set>=s.sets.size()) return nullptr;
    auto &use=s.sets[slot.set];
    auto set=rt->desc.sets.find(use.set);
    if (set==rt->desc.sets.end()) return nullptr;
    auto b=set->second.shape->find(slot.binding);
    if (!b) return nullptr;
    auto elem=set->second.values.find(b->first);
    if (elem==set->second.values.end()) return nullptr;
    if (dynamic(b->descriptorType)) {
        if (b->dynamicFirst>=use.offsets.size()) return nullptr;
        offset=use.offsets[b->dynamicFirst];
    }
    return &elem->second;
}

void make_fx_pipeline(const VkGraphicsPipelineCreateInfo &original,VkPipelineCache cache,
                      const Layout &layout,VkPipeline &out) {
    if (!layout.layout || !layout.layout->extended || (layout.ps.outputs!=3 && layout.ps.outputs!=31) ||
        !layout.perVertex[0] || !layout.perVertex[2] || (original.flags&VK_PIPELINE_CREATE_DERIVATIVE_BIT)) return;
    for(u32 i=0;i<original.stageCount;++i) {
        if (original.pStages[i].stage!=VK_SHADER_STAGE_FRAGMENT_BIT) continue;
        auto entry=rt->desc.fragments.find(original.pStages[i].module);
        if(entry==rt->desc.fragments.end()) return;
        auto &fragment=entry->second;
        auto [it,created]=fragment.variants.try_emplace(layout.layout->extras);
        if (created) {
            std::string error;
            auto patch=[&] {
                Timing::Measure timer{rt->patchCost};
                return ef::patch_fragment(fragment.original,layout.ps,layout.layout->extras,
                                          rt->scripts.shader_rules(),error);
            }();
            if (patch.words.empty()) {
                if (!error.empty() && ++rt->patchFailed<=10) rt->log<<"ShaderRegex: "<<error.substr(0,220)<<std::endl;
                return;
            }
            VkShaderModuleCreateInfo shader{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
            shader.codeSize=patch.words.size()*4;shader.pCode=patch.words.data();
            if (api.CreateShaderModule(rt->device,&shader,nullptr,&it->second)!=VK_SUCCESS) {
                it->second=nullptr;return;
            }
            ++rt->patched;
        }
        if (!it->second) return;
        auto variant=original;
        auto stages=std::vector(original.pStages,original.pStages+original.stageCount);
        stages[i].module=it->second;
        variant.pStages=stages.data();
        variant.layout=layout.layout->extended;
        if (api.CreateGraphicsPipelines(rt->device,cache,1,&variant,nullptr,&out)!=VK_SUCCESS) out=nullptr;
        return;
    }
}
