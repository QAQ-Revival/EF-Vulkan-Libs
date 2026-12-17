#include "machine.h"
#include "script/redirect.h"
#include "efmi/core_kernels.h"
#include <algorithm>
#include <bit>
#include <chrono>
#include <cstring>

namespace ef::script {
void Machine::check_texture(int i,unsigned depth,Id phase) {
    if (!input || i<0 || i>=128 || !input->imageHashes[i]) return;
    const auto it=program.triggers.find(input->imageHashes[i]);
    if (it==program.triggers.end()) return;
    struct Restore {
        int &slot,previous;
        ~Restore(){slot=previous;}
    } restore{textureSlot,std::exchange(textureSlot,i)};
    const auto draw=input->arguments();
    if (phase!=PostOnly)
        for (auto &t:it->second) if (!t.indexRule && !t.vertexRule && t.range.matches(draw)) run(t.command,depth+1);
    if (phase!=Inherit)
        for (auto &t:it->second) if (!t.indexRule && !t.vertexRule && t.post && t.range.matches(draw)) run(t.post,depth+1);
}
void Machine::dispatch_shader(const List &list,Id arguments) {
    auto &values=program.args[arguments];
    for (size_t j=0;j<3;++j) cs.groups[j]=positive(eval(values[j]));
    const auto &path=list.shader;
    ++program.stats.dispatches;
    std::string_view coreReason;
    if (list.core) {
        const auto start=std::chrono::steady_clock::now();
        const bool done=core_dispatch(list.kernel,cs,input?&instance:nullptr,&coreReason);
        program.stats.coreNs+=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-start).count();
        if (done) return;
    }
    if (list.textLayout && dispatch) {
        // The formatter reads to the first zero. Vulkan texel buffer
        // reads past the declared length need not return zero.
        auto source=cs.inputs[113].read();
        if (source.empty()) return;
        auto data=std::make_shared<Data>();
        data->stride=1;data->format="r8_uint";
        data->bytes=std::make_shared<Bytes>(source.begin(),source.end());
        data->bytes->push_back(0);
        auto saved=std::exchange(cs.inputs[113],View{std::move(data)});
        const bool ok=dispatch(path,cs);
        cs.inputs[113]=std::move(saved);
        if (ok) return;
        throw Fault{"text layout"};
    }
    if (!(dispatch && dispatch(path,cs)) && !omit_unavailable_texture()) {
        auto message="compute "+utf(path.filename());
        if (!coreReason.empty()) {
            message+=" [CPU ";
            message+=coreReason;
            message+=']';
        }
        throw Fault{std::move(message)};
    }
}

void Machine::run(Id id,unsigned depth) {
    // Abort terminates the current call chain without rolling back the work
    // already done. A later independent top-level invocation starts fresh.
    if (!depth) aborted=false;
    else if (aborted) return;
    if (menuTransaction && program.symbols[id].alias) throw Fault{"aliased menu command"};
    id=target(id);
    if (!id) return;
    auto list=program.lists.find(id);
    if (list==program.lists.end()) throw Fault{"missing "+program.symbols[id].name};
    if (menuTransaction && !list->second.nativeCommand) throw Fault{"ambiguous menu command"};
    if (depth>128) throw Fault{"command recursion"};
    struct Restore {
        const List *&target;
        const List *before;
        std::array<View,9> &outputs;
        std::optional<std::array<View,9>> saved;
        ~Restore(){if (saved) outputs=std::move(*saved);target=before;}
    } restore{drawing,drawing,targets};
    if (list->second.custom) {
        auto &shader=list->second;
        if (!shader.executions.acquire(frameNo)) return;
        if (const auto &g=shader.graphics;g && (g->redirected || g->target.secondaryMask)) {
            if (g->redirected) {
                if (!out && g->target.route!=TargetRoute::BackBuffer) return;
                if (out && (g->target.route!=TargetRoute::Resource || !input || !input->redirect))
                    throw KeepOriginal{};
            }
            restore.saved=targets;
        }
        drawing=&shader;
    }
    auto &commands=list->second.code;
    for (size_t pc=0;!aborted && pc<commands.size();) {
        if (!budget) throw Fault{"command limit"};
        --budget;
        ++program.stats.instructions;
        auto &i=commands[pc++];
        switch(i.op) {
        case Op::Abort: aborted=true;return;
        case Op::ResetLimit: {
            const auto resolved=target(i.a);
            if (auto it=program.lists.find(resolved);it!=program.lists.end() && it->second.custom)
                it->second.executions.used=0;
            else if (auto copy=program.copyLimits.find(resolved);copy!=program.copyLimits.end())
                copy->second.used=0;
            else if (!program.declarations.contains(resolved)) throw Fault{"unknown reset target"};
            break;
        }
        case Op::Branch:
            if (i.c) throw Fault{program.symbols[i.c].name};
            if (!eval(i.a)) pc=i.b;
            break;
        case Op::Jump: pc=i.a;break;
        case Op::Set: set(i.a,eval(i.b)); break;
        case Op::FillPool: fill_pool(i.a,eval(i.b));break;
        case Op::Preset:
            if (!program.presets.contains(i.a)) throw Fault{"unknown preset"};
            presetEvents.push_back(&i);
            break;
        case Op::SetPool: {
            Id pool=target(i.a);
            int key=pool_index(pool,eval(i.c),true);
            program.pools[pool].values[key]=eval(i.b);
            break;
        }
        case Op::Alias:
            remember_value(i.a);
            program.symbols[i.a].alias=i.b?target(i.b):0;
            if (program.symbols[i.a].alias==i.a) program.symbols[i.a].alias=0;
            break;
        case Op::Call: {
            const auto &name=program.symbols[i.a].name;
            if (name=="snapshotinitialtextures") { snapshots.push_back(slots.ps);break; }
            if (name=="restoreinitialtextures") {
                if (!snapshots.empty()) { slots.ps=std::move(snapshots.back());snapshots.pop_back(); }
                break;
            }
            if (name=="builtincommandlistunbindallrendertargets") {
                for (auto &v:targets) {v={};v.original=-2;}
                break;
            }
            if (i.c!=Inherit) {
                const auto resolved=target(i.a);
                if (!resolved) break;
                auto callee=program.lists.find(resolved);
                if (i.c==Together) run(i.a,depth+1);
                if (callee!=program.lists.end() && callee->second.post)
                    run(callee->second.post,depth+1);
                break;
            }
            if (i.b && dispatch && !program.symbols[i.a].alias && !program.symbols[commands[pc].a].alias) {
                const auto &step=program.iterations.at(i.b-1);
                if (budget>=step.instructions+program.lists.at(i.a).code.size()) {
                    struct Clear {Compute &cs;~Clear(){cs.iterations={};}} clear{cs};
                    cs.iterations={step.count,step.input,step.output};
                    run(i.a,depth+1);
                    if (cs.iterations.completed) {
                        pc+=step.count-1;
                        budget-=step.instructions;
                        program.stats.instructions+=step.instructions;
                        program.stats.dispatches+=step.count-1;
                    }
                    break;
                }
            }
            run(i.a,depth+1);
            break;
        }
        case Op::Bind: bind(program.transfers[i.a]);break;
        case Op::BindBackBuffer:
            // Present owns the actual swapchain image. Make o0 visible to
            // conditionals without fabricating a readable texture.
            if (out || !drawing || !drawing->graphics ||
                drawing->graphics->target.route!=TargetRoute::BackBuffer) throw Fault{"backbuffer outside Present"};
            targets[0]={nullptr,0,0,400};
            break;
        case Op::MaterialTexture: case Op::ApplyTextures: case Op::ClearMaterial:
        case Op::GlowTexture: case Op::GlowParameter: case Op::ApplyEffects:
        case Op::CutoutTexture: case Op::RainTexture: case Op::ClearTextures: case Op::ClearEffects:
        case Op::SaveMaterial: case Op::RestoreMaterial: case Op::DiscardTexture:
        case Op::ActiveTexture: case Op::ActiveParameter: case Op::NoFade:
            set_material(i);break;
        case Op::Store: {
            auto &src=view(i.b);
            auto data=src.read();
            const size_t at=positive(eval(i.c))*4ull;
            if (at+4>data.size()) throw Fault{"store bounds"};
            float v;memcpy(&v,data.data()+at,4);
            set(i.a,v);
            break;
        }
        case Op::ClearZero:
            if (out && input) {
                const auto &v=view(i.a,i.b);
                if (v.data && v.data->image) {
                    if (!input->redirect || !input->redirect->zero(out->draws.size(),v)) throw KeepOriginal{};
                    break;
                }
            }
            [[fallthrough]];
        case Op::Clear: clear_resource({i.a,i.b,0,0,i.c});break;
        case Op::Skip:
            if (out && !(input->uidControlled&i.a)) out->skip=true;
            break;
        case Op::Wide: slots.wideBlend=true;break;
        case Op::CaptureOrOpaque: {
            if (!input || !out || !input->redirect || input->redirectAfterCopy || !input->depth ||
                (input->outputs!=1 && input->outputs!=3) || read(program.translucency.kind)!=1 ||
                target(i.a)!=i.a || target(i.b)!=i.b) {
                run(i.a,depth+1);
                break;
            }
            if (!input->redirect->capture(*input,frameNo)) throw KeepOriginal{};
            const auto &commandsForTarget=input->redirect->commands;
            const auto first=commandsForTarget.size();
            run(i.b,depth+1);
            if (aborted || commandsForTarget.size()==first || !commandsForTarget.back().packet ||
                commandsForTarget.back().packet->nonIndexed) throw KeepOriginal{};
            break;
        }
        case Op::ImportSkeleton: import_skeleton(i.a);break;
        case Op::IdentityQuery: query_identity(i.a);break;
        case Op::RequirePose: require_pose(i.a,i.b);break;
        case Op::Shape: apply_shape(i.a);break;
        case Op::Proportions: apply_proportions(i.a);break;
        case Op::Translucent: case Op::Draw: case Op::Instanced: case Op::Caller: case Op::AutoIndexed: case Op::AutoInstanced:
            emit(i);break;
        case Op::Dispatch: dispatch_shader(list->second,i.a);break;
        case Op::Check: check_texture(slot(program.symbols[indexed_slot(i.a,i.b)].name,"ps-t",128),depth,i.c);break;
        case Op::CheckRange: {
            const auto range=resolve_range(program.textureChecks.at(i.a));
            for (u32 n=0;n<range.count && !aborted;++n) check_texture(range.first+int(n),depth,i.c);
            break;
        }
        case Op::Render:
            if (out) {emit(i);break;}
            if (drawing && !drawing->vertex.empty() && !drawing->pixel.empty() && menu.size()<4096) {
                auto &a=program.args[i.a];
                const auto count=positive(eval(a[0])),start=positive(eval(a[i.b?2:1]));
                if (drawing->textDraw) {draw_text(count,start);break;}
                const u32 instances=i.b?positive(eval(a[1])):1;
                const u32 first=i.b?positive(eval(a[3])):0;
                if (!count || count>65536 || !instances || count-1>UINT32_MAX-start ||
                    instances-1>UINT32_MAX-first) break;
                auto &item=menu.emplace_back(drawing->vertex,drawing->pixel,slots.ps[100].record(),cs.params,count,start);
                item.instances=instances;item.firstInstance=first;
                auto bind=[&](DrawSlots::Stage stage,const auto &views) {
                    for (u32 n=0;n<views.size();++n) {
                        if (!views[n].data || (stage==DrawSlots::PixelViews && n==100)) continue;
                        item.textures.push_back({DrawSlots::source_slot(stage,n),views[n].record()});
                    }
                };
                bind(DrawSlots::VertexViews,slots.vs);
                bind(DrawSlots::PixelViews,slots.ps);
            }
            break;
        case Op::Invalid: throw Fault{program.symbols[i.a].name};
        }
    }
}
} // namespace ef::script
