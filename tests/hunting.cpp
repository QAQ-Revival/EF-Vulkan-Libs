#include "vulkan/runtime_state.h"
#include <iostream>
#include <sstream>
using namespace ef::vk;
#define CHECK(x) do {if (!(x)) {std::cerr<<"Failed at "<<__LINE__<<": "<<#x<<"\n";return 1;}} while(0)
int main() {
    auto runtime=std::make_unique<Runtime>();
    rt=runtime.get();
    auto &h=rt->hunting;
    std::ostringstream log;
    h.configure("no-such-hunt-dir",log);
    CHECK(!h.enabled() && !h.nonindexed() && log.str().empty());
    CHECK(!DrawSelector::parse("[hunting]\nenabled=1\nframes=5").valid);
    CHECK(!DrawSelector::parse("[hunting]\nenabled=1\nib=x").valid);
    CHECK(!DrawSelector::parse("[hunting]\nenabled=1\ncount=8\ncount=7").valid);
    CHECK(!DrawSelector::parse("[hunting]\nenabled=1\ncount=8").specific());

    const auto root=fs::path("hunting-case");
    fs::create_directories(root);
    const auto file=root/"ef-vulkan-hunting.ini";
    std::ofstream(file)<<"[hunting]\nenabled=1\nframes=2\nib=0x100abc\nfirst=0\ncount=9\n";
    h.configure(root,log);
    CHECK(h.enabled() && !h.active());
    CommandState s;
    s.pipeline=reinterpret_cast<VkPipeline>(1010101);
    auto &p=rt->pipelines[s.pipeline];
    p.vs.stage=VK_SHADER_STAGE_VERTEX_BIT;p.vs.fingerprint=0xa1;
    p.ps.stage=VK_SHADER_STAGE_FRAGMENT_BIT;p.ps.fingerprint=0xe2;
    auto view=reinterpret_cast<VkImageView>(12121212);
    auto img=reinterpret_cast<VkImage>(23232323);
    rt->desc.images[img]={128,64,2,10,0xa3,55};
    rt->desc.imageViews[view]={img,10,1,57,2,1,1,{}};
    s.dynamicTargets.known=true;
    s.dynamicTargets.slots[0]={0,10};
    s.dynamicViews[0]=view;
    auto &set=rt->desc.sets[s.sets[0].set];
    set.shape=std::make_shared<SetShape>();
    set.shape->bindings.push_back({7,VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,1,0});
    set.values[0].image.imageView=view;
    p.ps.bindings.push_back({0,7,VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE});
    DrawEvent draw{9,2,0,1,-3,true,0x100abc};
    h.advance(1,log,true,true,true);
    CHECK(h.active() && !h.nonindexed());
    CHECK(h.consider(s,draw));
    CHECK(!h.consider(s,{9,2,0,1,-3,true,0x100abe}));
    CHECK(!h.consider(s,{9,2,0,1,-3,true,{}}));
    h.advance(2,log,true,true,false);
    CHECK(h.active() && !h.consider(s,draw));
    h.advance(3,log,true,true,false);
    CHECK(!h.active());
    auto text=log.str();
    CHECK(text.find("target0=i55/64x32/10/1/2/a3")!=text.npos);
    CHECK(text.find("pst0.7=i55/64x32/10/1/2/a3")!=text.npos);
    CHECK(text.find("12121212")==text.npos && text.find("23232323")==text.npos);
    CHECK(text.find("suppressed=1")!=text.npos && text.find("suppressed=0")!=text.npos);
    std::ofstream(file)<<"[hunting]\nenabled=1\nvs=a1\nps=e2\ncount=3\n";
    h.configure(root,log);
    h.advance(4,log,true,false,true);
    CHECK(h.nonindexed() && h.consider(s,{3,1,0,0}));
    h.advance(5,log,false,false,true);
    CHECK(!h.active() && !h.nonindexed());
    std::ofstream(file)<<"[hunting]\nenabled=1\n";
    h.configure(root,log);
    h.advance(6,log,true,false,true);
    CHECK(!h.active());
    h.advance(7,log,true,true,false);
    CHECK(!h.consider(s,{3,1,0,0}));
    h.advance(8,log,false,false,false);
    CHECK(!h.active() && log.str().find("hunt end frame=8")==text.npos);
    return 0;
}
