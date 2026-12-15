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
bool number(std::string_view text,u32 &value,int base) {
    if (base==16 && text.starts_with("0x")) text.remove_prefix(2);
    if (text.empty()) return false;
    const auto end=text.data()+text.size();
    auto result=std::from_chars(text.data(),end,value,base);
    return result.ec==std::errc{} && result.ptr==end;
}
}

DrawSelector DrawSelector::parse(std::string_view text) {
    DrawSelector result,invalid;
    invalid.valid=false;
    bool header=false,enabled=false,frames=false;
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
        } else if (name=="frames" && !frames) {
            if (!number(value,result.frames,10) || !result.frames || result.frames>4) return invalid;
            frames=true;
        } else {
            auto dst=name=="ib"?&result.ib:name=="vs"?&result.vs:name=="ps"?&result.ps:
                     name=="count"?&result.count:name=="first"?&result.first:name=="start"?&result.start:nullptr;
            u32 n{};
            if (!dst || *dst || !number(value,n,name=="ib" || name=="vs" || name=="ps"?16:10)) return invalid;
            *dst=n;
        }
    }
    return enabled?result:invalid;
}

void Hunting::configure(const std::filesystem::path &base,std::ostream &log) {
    filter={};previous=suppress=false;remaining=seen=recorded=dropped=0;rows.clear();plain.store(false);
    std::ifstream file(base/"ef-vulkan-hunting.ini",std::ios::binary);
    if (!file) return;
    char bytes[4097];
    file.read(bytes,sizeof(bytes));
    if (file.eof() && !file.bad()) filter=DrawSelector::parse({bytes,size_t(file.gcount())});
    else filter.valid=false;
    if (!filter.valid) log<<"Hunting disabled, invalid settings\n";
    else if (filter.enabled) log<<"Hunting enabled frames="<<filter.frames<<" canSkip="<<filter.specific()<<'\n';
}

void Hunting::advance(u32 frame,std::ostream &log,bool focused,bool capture,bool hide) {
    if (!filter.enabled) return;
    if (remaining) {
        if (focused) {
            log<<"hunt begin frame="<<frame<<" matches="<<seen<<" records="<<recorded<<" dropped="<<dropped<<'\n'
               <<rows<<"hunt end frame="<<frame<<std::endl;
            --remaining;
        } else remaining=0;
        rows.clear();seen=recorded=dropped=0;
    }
    if (focused && capture && !previous) remaining=filter.frames;
    previous=focused && capture;
    suppress=focused && hide && filter.specific();
    plain.store(active() && !filter.ib,std::memory_order_relaxed);
}

bool Hunting::consider(const CommandState &s,const DrawEvent &e) {
    if (!candidate(e.count,e.first,e.start) || (filter.ib && filter.ib!=e.hash)) return false;
    auto found=rt->pipelines.find(s.pipeline);
    if (found==rt->pipelines.end()) return false;
    const auto &p=found->second;
    if ((filter.vs && (!p.vs.stage || *filter.vs!=p.vs.fingerprint)) ||
        (filter.ps && (!p.ps.stage || *filter.ps!=p.ps.fingerprint))) return false;
    if (remaining) {
        ++seen;
        if (recorded>=4096 || rows.size()>=4u*1024*1024) ++dropped;
        else {
            try {append(s,p,e,suppress);++recorded;}
            catch (...) {++dropped;}
        }
    }
    return suppress;
}

void onCmdDraw(PFN_vkCmdDraw next,VkCommandBuffer cmd,u32 count,u32 instances,u32 first,u32 start) {
    if (active.load() && count && instances) {
        const bool watch=count==3 && instances==1 && !first && !start && rt->watchDepthCopy.load(std::memory_order_relaxed);
        const bool hunt=rt->hunting.nonindexed();
        const bool scripted=rt->watchVertices.load(std::memory_order_relaxed);
        if (!watch && !hunt && !scripted) {next(cmd,count,instances,first,start);return;}
        std::unique_lock lock(rt->guard);
        auto state=rt->commands.find(cmd);
        if (state!=rt->commands.end()) {
            if (hunt && rt->hunting.consider(state->second,{count,instances,first,start})) return;
            if (scripted && vertex_draw(cmd,state->second,count,instances,first,start)) return;
            if (watch) observe_depth_copy(cmd,state->second);
        }
    }
    next(cmd,count,instances,first,start);
}
} // namespace ef::vk
