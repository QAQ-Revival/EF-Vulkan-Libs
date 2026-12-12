#pragma once
#include "efmi/resources.h"

namespace ef {
// Track versions, not filenames. A frequently rewritten mesh stays on the
// streaming path even if it is drawn many times during the same frame.
template<class Upload>
struct MeshCache {
    struct Item {
        std::weak_ptr<Data> owner;
        uint64_t revision{};
        u32 frame{};
        std::shared_ptr<Upload> gpu;
    };
    std::unordered_map<const Data *,Item> items;
    size_t bytes{};
    uint64_t hits{},uploaded{},indexHits{},indexChecks{},streamed{};

    std::shared_ptr<Upload> find(const View &v,u32 frame,auto create) {
        if (!v.data->bytes || v.data->mapped || v.data->bytes->size()<32768) return {};
        auto &item=items[v.data.get()];
        if (item.owner.expired() || item.revision!=v.data->revision) {
            if (item.gpu) bytes-=item.gpu->bytes;
            item={v.data,v.data->revision,frame};
            return {};
        }
        if (item.gpu) ++hits;
        else if (item.frame!=frame && bytes+v.data->bytes->size()<=(256ull<<20)) {
            item.gpu=create(*v.data);
            if (item.gpu) {bytes+=item.gpu->bytes;uploaded+=item.gpu->bytes;}
        }
        item.frame=frame;
        return item.gpu;
    }
    void expire(u32 frame) {
        std::erase_if(items,[&](const auto &entry){
            const auto &item=entry.second;
            if (!item.owner.expired() && frame-item.frame<120) return false;
            if (item.gpu) bytes-=item.gpu->bytes;
            return true;
        });
    }
};
}
