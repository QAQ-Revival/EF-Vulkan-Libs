#pragma once
#include "efmi/resources.h"
#include <algorithm>
#include <cstring>
#include <map>

namespace ef {
// Copying a recording shares unchanged runs. Gaps have no implied contents.
// Adjacent writes form one readable range, including submeshes that straddle
// the boundary between a copy and a later update.
class IndexUploads {
    using Run=std::shared_ptr<Bytes>;
    std::map<size_t,Run> runs;
    size_t bytes{};
    auto first(size_t offset) {
        auto it=runs.lower_bound(offset);
        if (it!=runs.begin()) {
            auto prev=std::prev(it);
            if (prev->first+prev->second->size()>=offset) return prev;
        }
        return it;
    }
public:
    static constexpr size_t limit=64ull<<20;
    std::span<const unsigned char> read(size_t offset,size_t length) const {
        auto it=runs.upper_bound(offset);
        if (it==runs.begin()) return {};
        --it;
        const auto start=offset-it->first;
        if (start>=it->second->size() || length>it->second->size()-start) return {};
        return {it->second->data()+start,length};
    }
    void invalidate(size_t offset,size_t length) {
        if (!length) return;
        const auto end=offset+length;
        for (auto it=first(offset);it!=runs.end() && it->first<end;) {
            const auto start=it->first,last=start+it->second->size();
            if (last<=offset) {++it;continue;}
            const auto data=std::move(it->second);
            it=runs.erase(it);
            bytes-=std::min(end,last)-std::max(offset,start);
            if (start<offset)
                runs.emplace(start,std::make_shared<Bytes>(data->begin(),data->begin()+(offset-start)));
            if (last>end)
                runs.emplace(end,std::make_shared<Bytes>(data->begin()+(end-start),data->end()));
        }
    }
    void write(size_t offset,std::span<const unsigned char> data) {
        store(offset,data.size(),[&](unsigned char *dst){copy_mapped(dst,data.data(),data.size());});
    }
    void fill(size_t offset,size_t length,u32 pattern) {
        length&=~size_t(3);
        store(offset,length,[&](unsigned char *dst){
            for (size_t i=0;i<length;i+=4) std::memcpy(dst+i,&pattern,4);
        });
    }
private:
    void store(size_t offset,size_t length,auto put) {
        if (!length) return;
        const auto end=offset+length;
        if (length>limit) {invalidate(offset,length);return;}
        auto it=first(offset);
        if (it!=runs.end() && it->first<=offset && it->second.use_count()==1 &&
            (std::next(it)==runs.end() || std::next(it)->first>end)) {
            auto &dst=*it->second;
            const auto grow=std::max(dst.size(),end-it->first)-dst.size();
            if (bytes+grow<=limit) {
                dst.resize(dst.size()+grow);
                put(dst.data()+(offset-it->first));
                bytes+=grow;
                return;
            }
        }
        auto start=offset,last=end;
        auto after=it;
        while (after!=runs.end() && after->first<=last) {
            start=std::min(start,after->first);
            last=std::max(last,after->first+after->second->size());
            ++after;
        }
        if (last-start>limit) {invalidate(offset,length);return;}
        auto joined=std::make_shared<Bytes>(last-start);
        for (auto i=it;i!=after;++i) {
            if (i->first<offset || i->first+i->second->size()>end)
                std::memcpy(joined->data()+(i->first-start),i->second->data(),i->second->size());
            bytes-=i->second->size();
        }
        runs.erase(it,after);
        put(joined->data()+(offset-start));
        if (bytes+joined->size()>limit) {runs.clear();bytes=0;}
        bytes+=joined->size();
        runs.emplace(start,std::move(joined));
    }
};
}
