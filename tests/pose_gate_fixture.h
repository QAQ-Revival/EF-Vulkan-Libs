#pragma once
#include "vulkan/draw/packet.h"
#include <cstring>

namespace pose_fixture {
// Project the two late lanes onto one float in the fixture's vertex CB.
// A half-sized triangle covers 128 samples. Its original covers 512.
inline bool record(VkCommandBuffer cmd,VkQueryPool queries,ef::u32 first) {
    using namespace ef;
    using namespace ef::vk;
    auto &s=rt->commands.at(cmd);
    auto &layout=rt->pipelines.at(s.pipeline);
    auto row=[](float x) {
        View v{std::make_shared<Data>()};
        v.data->bytes=std::make_shared<Bytes>(16);
        std::memcpy(v.data->bytes->data(),&x,4);
        return v;
    };
    PoseGates pass;
    pass.begin(true);
    for (u32 i=0;i<4;++i) {
        auto target=row(0.f);
        auto token=std::make_shared<rig::PoseTicket>();
        rig::PoseWait wait{token,target.data->bytes,0,0,0,16,3};
        PoseUploads uploads({&wait,1});
        Slots slots;
        slots.vsCB[0]=target;
        DrawSlots packet(slots);
        std::vector<BatchDraw> batch(i==3?2:1);
        for (auto &draw:batch) {
            draw.draw={3,30,0};
            draw.instances=1;
            if (!prepare_sets(cmd,s,layout,packet,draw,&uploads)) return false;
        }
        auto game=uploads.arm(cmd,pass,{3,30,0,1},batch);
        if (!game) return false;
        vkCmdBeginQuery(cmd,queries,first+i,0);
        api.CmdDrawIndexedIndirect(cmd,game->buffer,game->offset,1,sizeof(VkDrawIndexedIndirectCommand));
        for (const auto &draw:batch) record_packet(cmd,s,layout,draw);
        vkCmdEndQuery(cmd,queries,first+i);
        pass.publish({{},{{token,row(.25f),1}}});
        if (i==1) pass.begin(true);
        if (i) pass.publish({{},{{token,row(.5f),2}}});
        if (target.read()[3]) return false;
    }
    return rt->metrics.poseDeferred==4 && rt->metrics.poseActivated==2;
}
} // namespace pose_fixture
