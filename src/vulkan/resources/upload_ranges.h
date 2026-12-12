#pragma once
#include <algorithm>
#include <cstring>
#include <span>
#include <vector>

namespace ef {
// One history per mapped upload page. The command buffer owns it through
// completion. Consecutive reservations in a recording never overlap.
class UploadRanges {
    struct Range { size_t offset, size, written; bool mirrored; };
    std::vector<Range> previous;
    size_t next{};
public:
    void rewind() {
        if (next) previous.resize(next);
        next=0;
    }
    bool repeats(size_t offset,size_t size) const {
        return next<previous.size() && previous[next].offset==offset && previous[next].size==size;
    }
    size_t put(unsigned char *page,size_t offset,size_t size,std::span<const unsigned char> data,
               unsigned char *mirror=nullptr,size_t *saved=nullptr) {
        auto clearTo=size;
        if (next==previous.size()) previous.push_back({});
        auto &old=previous[next++];
        // Reuse the zero tail only at the very same range. On a different
        // packing, fully initialize the destination, including all padding.
        if (old.offset==offset && old.size==size) clearTo=old.written;
        size_t unchanged=0;
        if (mirror && old.mirrored && old.offset==offset && old.size==size) {
            // Never read a write-combined mapping. Compare exact CPU bytes,
            // then stream only changed blocks. Include every growing tail.
            constexpr size_t block=1024;
            for (size_t pos=0;pos<data.size();pos+=block) {
                const auto n=std::min(block,data.size()-pos);
                auto src=data.data()+pos;
                auto last=mirror+offset+pos;
                if (pos+n<=old.written && !std::memcmp(last,src,n)) {unchanged+=n;continue;}
                std::memcpy(page+offset+pos,src,n);
                std::memcpy(last,src,n);
            }
        } else if (!data.empty()) {
            std::memcpy(page+offset,data.data(),data.size());
            if (mirror) std::memcpy(mirror+offset,data.data(),data.size());
        }
        if (clearTo>data.size()) std::memset(page+offset+data.size(),0,clearTo-data.size());
        old={offset,size,data.size(),mirror!=nullptr};
        if (saved) *saved=unchanged;
        return std::max(data.size(),clearTo)-unchanged;
    }
};
}
