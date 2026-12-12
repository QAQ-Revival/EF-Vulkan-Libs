#include "vulkan/runtime_state.h"
#include <sstream>

int main() {
    using namespace ef::vk;
    using namespace std::chrono_literals;
    const auto dir=fs::path("ui-case");
    const auto marker=dir/"ef-vulkan-ui-probe.flag";
    fs::create_directories(dir/"Mods");
    std::ostringstream log;
    auto runtime=std::make_unique<Runtime>();
    rt=runtime.get();
    auto &probe=rt->uiProbe;
    probe.configure(dir/"missing",log);
    if (probe.enabled() || probe.sampling() || !log.str().empty()) return 1;

    // A synthetic range has priority even if later unrelated UI fills the
    // window. Never execute its script or update the normal IB hash memo.
    std::ofstream(dir/"Mods"/"ui.ini")<<"[TextureOverrideProbe]\nhash = 123abcde\n"
        "match_index_count = 12\nmatch_first_index = 0\nhandling = skip\n";
    rt->scripts.load(dir/"Mods");
    std::ofstream(marker)<<"never logged";
    probe.configure(dir,log);
    auto now=std::chrono::steady_clock::time_point{};
    probe.end_frame(0,log,now);
    if (!probe.sampling()) return 2;

    CommandState state;
    auto cmd=reinterpret_cast<VkCommandBuffer>(uintptr_t(12345678));
    state.pipeline=reinterpret_cast<VkPipeline>(uintptr_t(23456789));
    state.ib.buffer=reinterpret_cast<VkBuffer>(uintptr_t(34567890));
    state.type=VK_INDEX_TYPE_UINT16;
    auto &pipeline=rt->pipelines[state.pipeline];
    pipeline.targets.known=true;
    pipeline.targets.colors=1;
    pipeline.stride[0]=32;
    pipeline.ps.t.push_back({0,7,VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,0,0,false,true});
    pipeline.ps.sampled.push_back(0);
    auto &set=rt->desc.sets[state.sets[0].set];
    set.shape=std::make_shared<SetShape>();
    set.shape->bindings.push_back({7,VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,1,0});
    auto view=reinterpret_cast<VkImageView>(uintptr_t(45678901));
    auto texture=reinterpret_cast<VkImage>(uintptr_t(56789012));
    set.values[0].image.imageView=view;
    rt->desc.imageViews[view]={texture,61,0,67890123};
    rt->desc.images[texture]={128,64,1,61,0,78901234};
    auto &ib=rt->buffers[state.ib.buffer];
    const uint16_t quads[]={0,1,2,2,3,0,4,5,6,6,7,4};
    ib.size=sizeof(quads);
    rt->mapped[ib.memory]={reinterpret_cast<const unsigned char *>(quads),0,sizeof(quads)};
    probe.observe(cmd,state,12,1,0,0,0);
    for (int i=0;i<40;++i) probe.observe(cmd,state,6,1,0,0,0);
    auto &indices=index_commands(state);
    indices.writes.push_back({});
    probe.observe(cmd,state,6,1,0,0,0);
    probe.end_frame(1,log,now+10ms);
    if (!ib.regions.empty() || indices.applied || !indices.local.empty()) return 3;
    auto has=[&](const char *key){return log.view().find(key)!=std::string_view::npos;};
    if (!has("quadEnds=41 unknown=1 shown=32") ||
        !has("UI #1 cmd=1 pipe=1 ib=16q first=0 count=12 range=1") ||
        has("UI #2 ") || !has("UI #42 cmd=1 pipe=1 ib=16?")) return 4;
    if (!has("textures=1 image=1/128x64/61")) return 10;
    for (auto key:{"never logged","12345678","23456789","34567890","45678901","56789012","67890123","78901234","123abcde"})
        if (has(key)) return 5;

    state.indices.reset();
    state.type=VK_INDEX_TYPE_UINT32;
    const uint32_t trianglePair[]={6,7,8,8,7,9};
    rt->mapped[ib.memory]={reinterpret_cast<const unsigned char *>(trianglePair),0,sizeof(trianglePair)};
    probe.observe(cmd,state,6,1,0,0,0);
    probe.end_frame(2,log,now+20ms);
    if (probe.sampling() || !has("ib=32x")) return 6;
    for (auto time:{2s,4s}) {
        probe.end_frame(3,log,now+time);
        if (!probe.sampling()) return 7;
        for (int i=0;i<130;++i) probe.observe(cmd,state,6,1,0,0,0);
        probe.end_frame(4,log,now+time+10ms);
        if (!has("overBudget=2") || !has("UI #130 cmd=1 pipe=1 ib=32.")) return 11;
        probe.end_frame(5,log,now+time+20ms);
    }
    if (probe.enabled() || probe.sampling() || !has("samples=6 reason=complete")) return 8;
    probe.configure(dir,log);
    probe.end_frame(6,log,now);
    fs::remove(marker);
    probe.end_frame(7,log,now+10ms);
    if (probe.enabled() || probe.sampling() || !has("reason=disabled")) return 9;
    rt=nullptr;
}
