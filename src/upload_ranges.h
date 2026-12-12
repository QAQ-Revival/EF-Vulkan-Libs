#pragma once
#include <algorithm>
#include <cstring>
#include <span>
#include <vector>

namespace ef {
// One history per mapped upload page. The command buffer owns it through
// completion. Consecutive reservations in a recording never overlap.
class UploadRanges {
    struct Range { size_t offset, size, written; };
    std::vector<Range> previous;
    size_t next{};
public:
    void rewind() {
        if (next) previous.resize(next);
        next=0;
    }
    size_t put(unsigned char *page,size_t offset,size_t size,std::span<const unsigned char> data) {
        auto clearTo=size;
        if (next==previous.size()) previous.push_back({});
        auto &old=previous[next++];
        // Reuse the zero tail only at the very same range. On a different
        // packing, fully initialize the destination, including all padding.
        if (old.offset==offset && old.size==size) clearTo=old.written;
        if (!data.empty()) std::memcpy(page+offset,data.data(),data.size());
        if (clearTo>data.size()) std::memset(page+offset+data.size(),0,clearTo-data.size());
        old={offset,size,data.size()};
        return std::max(data.size(),clearTo);
    }
};
}
