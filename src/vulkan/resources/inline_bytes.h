#pragma once
#include "index_tracking.h"

namespace ef::vk {
// A known range is immutable for this command recording. An overlapping
// but unresolved write must also shadow any older host-visible contents.
struct InlineBytes {
    std::shared_ptr<const Bytes> data;
    size_t offset{};
    bool touched{};
};
InlineBytes inline_bytes(std::span<const IndexWrite> writes,Bound source,
                         uint64_t serial,VkDeviceSize size);
}
