#include "hunting.h"
#include "vulkan/runtime_state.h"
#include "vulkan/hooks.h"
#include "vulkan/draw/packet.h"
#include <charconv>
#include <fstream>

namespace ef::vk {
namespace {
std::string_view trim(std::string_view s) {
    auto first=s.find_first_not_of(" \t\r");
    return first==s.npos?std::string_view{}:s.substr(first,s.find_last_not_of(" \t\r")-first+1);
}
template<class T> bool number(std::string_view text,T &value,int base) {
    if (base==16 && (text.starts_with("0x") || text.starts_with("0X"))) text.remove_prefix(2);
    if (text.empty()) return false;
    const auto end=text.data()+text.size();
    auto result=std::from_chars(text.data(),end,value,base);
    return result.ec==std::errc{} && result.ptr==end;
}
}

DrawSelector DrawSelector::parse(std::string_view text) {
    DrawSelector result,invalid;
    invalid.valid=false;
    bool header=false,enabled=false,frames=false,arguments=false,luminance=false,shaders=false;
    if (text.starts_with("\xef\xbb\xbf")) text.remove_prefix(3);
    while (!text.empty()) {
        auto end=text.find('\n');
        auto line=trim(text.substr(0,end));
        text.remove_prefix(end==text.npos?text.size():end+1);
        if (line.empty() || line.starts_with(';') || line.starts_with('#')) continue;
        if (!header && line=="[hunting]") {header=true;continue;}
        auto sep=line.find('=');
        if (!header || sep==line.npos) return invalid;
        auto name=trim(line.substr(0,sep)),value=trim(line.substr(sep+1));
        if (name=="enabled" && !enabled && (value=="0" || value=="1")) {
            result.enabled=value=="1";
            enabled=true;
        } else if (name=="temporary" && !result.temporary && value=="1") {
            result.temporary=true;
        } else if (name=="arguments" && !arguments && (value=="0" || value=="1")) {
            result.readArguments=value=="1";
            arguments=true;
        } else if (name=="luminance" && !luminance && (value=="0" || value=="1")) {
            result.luminance=value=="1";
            luminance=true;
        } else if (name=="shaders" && !shaders && (value=="0" || value=="1")) {
            result.shaders=value=="1";
            shaders=true;
        } else if (name=="frames" && !frames) {
            if (!number(value,result.frames,10) || !result.frames || result.frames>4) return invalid;
            frames=true;
        } else if (name=="kind" && !result.indexed && (value=="indexed" || value=="direct")) {
            result.indexed=value=="indexed";
        } else if (name=="base" && !result.base) {
            int base{};
            if (!number(value,base,10)) return invalid;
            result.base=base;
        } else {
            auto dst=name=="ib"?&result.ib:name=="vs"?&result.vs:name=="ps"?&result.ps:
                     name=="instances"?&result.instances:name=="outputs"?&result.outputs:
                     name=="width"?&result.width:name=="height"?&result.height:
                     name=="count"?&result.count:name=="first"?&result.first:name=="start"?&result.start:nullptr;
            u32 n{};
            if (!dst || *dst || !number(value,n,name=="ib" || name=="vs" || name=="ps"?16:10)) return invalid;
            *dst=n;
        }
    }
    if (result.indexed==false && (result.ib || result.base)) return invalid;
    if (result.temporary && (!result.enabled || !frames || result.frames!=1 ||
        result.readArguments || result.luminance || result.shaders || result.filtered())) return invalid;
    if (result.instances==0 || result.width==0 || result.height==0 || result.outputs>255u) return invalid;
    return enabled?result:invalid;
}

bool keep_capture_log(const std::filesystem::path &base) noexcept {
    try {
        namespace fs=std::filesystem;
        std::error_code failed;
        const auto current=base/"ef-vulkan.log";
        if (!fs::is_regular_file(base/"ef-vulkan-hunting.ini",failed) || !fs::is_regular_file(current,failed)) return false;
        std::ifstream file(current,std::ios::binary);
        bool captured=false;
        for (std::string line;!captured && std::getline(file,line);) captured=line.starts_with("hunt begin ");
        file.close();
        if (!captured) return false;
        for (unsigned i=1;i<100;++i) {
            const auto kept=base/("ef-vulkan-capture-"+std::to_string(i)+".log");
            if (fs::exists(kept,failed) || failed) continue;
            fs::rename(current,kept,failed);
            return !failed;
        }
    } catch (...) {}
    return false;
}

void Hunting::configure(const std::filesystem::path &base,std::ostream &log) {
    snapshot.store(false,std::memory_order_relaxed);
    measure.store(false,std::memory_order_relaxed);
    sampled=measured=0;
    filter={};previous=suppress=false;remaining=seen=recorded=dropped=0;pending=0;rows.clear();plain.store(false);
    remarks.clear();
    inspected=unresolved=0;uninspected=0;
    request={};
    const auto path=base/"ef-vulkan-hunting.ini";
    std::ifstream file(path,std::ios::binary);
    if (!file) return;
    char bytes[4097];
    file.read(bytes,sizeof(bytes));
    if (file.eof() && !file.bad()) filter=DrawSelector::parse({bytes,size_t(file.gcount())});
    else filter.valid=false;
    if (filter.temporary) {
        const auto count=size_t(file.gcount());
        file.close();
        previous=true; // Wait for the first release after launch or F10.
        if (!request.arm(path,{bytes,count})) {filter={};filter.valid=false;}
    }
    snapshot.store(filter.valid && filter.enabled && filter.readArguments,std::memory_order_relaxed);
    measure.store(filter.valid && filter.enabled && filter.luminance,std::memory_order_relaxed);
    if (!filter.valid) log<<"Hunting disabled, invalid settings\n";
    else if (filter.enabled) log<<"Hunting enabled frames="<<filter.frames<<" canSkip="<<filter.specific()
                                <<" luminance="<<filter.luminance<<" shaders="<<filter.shaders<<'\n';
}

void Hunting::advance(u32 frame,std::ostream &log,bool focused,bool capture,bool hide) {
    if (!filter.enabled) return;
    pending=0;
    if (remaining) {
        if (focused) {
            log<<"hunt begin frame="<<frame<<" matches="<<seen<<" records="<<recorded<<" dropped="<<dropped
               <<" unresolvedIndirect="<<unresolved<<" uninspected="<<uninspected<<" filtered="<<filter.filtered()<<'\n'
               <<rows<<remarks<<"hunt end frame="<<frame<<std::endl;
            --remaining;
            if (filter.temporary) {
                filter.enabled=false;
                plain.store(false,std::memory_order_relaxed);
                rows.clear();remarks.clear();
                const bool removed=log.good() && request.consume();
                request={};
                log<<"Hunting single frame finished, temporary settings "<<(removed?"removed":"retained")<<std::endl;
                return;
            }
        } else remaining=0;
        rows.clear();remarks.clear();seen=recorded=dropped=0;
        inspected=unresolved=sampled=measured=0;uninspected=0;
    }
    if (focused && capture && !previous) remaining=filter.frames;
    previous=filter.temporary?!focused || capture:focused && capture;
    suppress=focused && hide && filter.specific();
    plain.store(active() && !filter.ib && !filter.base && filter.indexed!=true,std::memory_order_relaxed);
}

u32 Hunting::reserve_arguments(u32 count) {
    const auto n=std::min(count,256u-sampled);
    sampled+=n;
    return n;
}

u32 Hunting::indirect_limit(u32 count) {
    if (!remaining) return 0;
    const auto n=std::min(count,8192u-inspected);
    inspected+=n;
    uninspected+=count-n;
    return n;
}

bool DrawSelector::matches(const CommandState &s,const GraphicsPipeline &p) const {
    if ((vs && (!p.vs.stage || *vs!=p.vs.fingerprint)) || (ps && (!p.ps.stage || *ps!=p.ps.fingerprint))) return false;
    const auto &targets=s.dynamicTargets.known?s.dynamicTargets:p.targets;
    if (outputs && (!targets.known || targets.colors!=*outputs)) return false;
    const auto extent=s.dynamicTargets.known?s.dynamicExtent:s.framebuffer?s.framebuffer->extent:VkExtent2D{};
    return (!width || *width==extent.width) && (!height || *height==extent.height);
}

bool Hunting::consider(const CommandState &s,const DrawEvent &e,uint64_t *receipt,VkCommandBuffer cmd) {
    if (receipt) *receipt=0;
    if (!candidate(e.count,e.first,e.start) || (filter.ib && filter.ib!=e.hash)) return false;
    if ((filter.instances && *filter.instances!=e.instances) || (filter.indexed && *filter.indexed!=e.indexed) ||
        (filter.base && (!e.indexed || *filter.base!=e.base))) return false;
    auto found=rt->pipelines.find(s.pipeline);
    if (found==rt->pipelines.end()) return false;
    const auto &p=found->second;
    if (!filter.matches(s,p)) return false;
    const bool skip=suppress && !e.preserved;
    if (remaining) {
        pending=0;
        ++seen;
        if (recorded>=4096 || rows.size()>=limit) ++dropped;
        else {
            try {
                if (!append(s,p,e,skip)) {++dropped;return skip;}
                ++recorded;
                if (receipt && !skip) *receipt=pending=++sequence;
                if (cmd && !skip && filter.luminance) request_luminance(cmd,s,p,e,seen);
                if (cmd && !skip && filter.shaders) save_fragment(p,e);
            }
            catch (...) {++dropped;}
        }
    }
    return skip;
}

void onCmdDraw(PFN_vkCmdDraw next,VkCommandBuffer cmd,u32 count,u32 instances,u32 first,u32 start) {
    dispatch_vertices(next,cmd,count,instances,first,start,0);
}

void dispatch_vertices(PFN_vkCmdDraw next,VkCommandBuffer cmd,u32 count,u32 instances,u32 first,u32 start,u32 indirect) {
    if (active.load() && count && instances) {
        const bool watch=count==3 && instances==1 && !first && !start && rt->watchDepthCopy.load(std::memory_order_relaxed);
        const bool hunt=rt->hunting.nonindexed();
        const bool scripted=rt->watchVertices.load(std::memory_order_relaxed);
        if (!watch && !hunt && !scripted) {next(cmd,count,instances,first,start);return;}
        std::unique_lock lock(rt->guard);
        auto state=rt->commands.find(cmd);
        if (state!=rt->commands.end()) {
            uint64_t receipt{};
            if (hunt && rt->hunting.consider(state->second,{count,instances,first,start,0,false,{},indirect},&receipt,cmd)) return;
            if (scripted && vertex_draw(cmd,state->second,count,instances,first,start,receipt,indirect!=0)) return;
            if (receipt) rt->hunting.resolve(receipt,{"original"});
            if (watch) observe_depth_copy(cmd,state->second);
        }
    }
    next(cmd,count,instances,first,start);
}
} // namespace ef::vk
