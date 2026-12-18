#include "compute/dispatch_cache.h"
#include <iostream>
using namespace ef;
#define CHECK(expr) do {if (!(expr)) {std::cerr<<"Failed line "<<__LINE__<<" "<<#expr<<"\n";return 1;}}while(0)

int main() {
    DispatchCache cache;
    const auto pipeline=reinterpret_cast<VkPipeline>(1);
    const auto file=reinterpret_cast<VkBuffer>(2);
    const auto scratch=reinterpret_cast<VkBuffer>(3);
    std::vector<VkDescriptorBufferInfo> bindings{{{},0,4096},{file,0,1024},{{},4096,32}};
    Bytes params(4096),initial(32),result(4128);
    initial[31]=result.back()=32;
    result[4097]=17;
    std::vector<DispatchInput> sources{{params},{},{initial}};
    ParameterReads reads{0,{12,28}};
    auto query=[&](u32 groups=1){
        return cache.direct(pipeline,{groups,1,1},bindings,sources,result.size(),2,reads);
    };
    auto hit=[&] {
        auto output=query();
        return output && output->bytes.size()==32 && output->bytes[1]==17 && output->bytes.back()==32;
    };
    auto first=query();
    CHECK(first && first->bytes.empty());
    cache.complete(pipeline,result.data());
    CHECK(hit() && !initial[1]);
    params[400]=5;
    CHECK(hit());
    params[28]=5;
    CHECK(query()->bytes.empty());
    params[28]=0;
    CHECK(query(2)->bytes.empty());
    initial[31]=0;
    CHECK(query()->bytes.empty());
    initial[31]=32;
    CHECK(hit());
    sources[0].mapped=true;
    CHECK(!query());
    sources[0].mapped=false;
    sources[2].packed=12;
    CHECK(!query());
    sources[2].packed=0;
    sources[2].bytes=sources[2].bytes.first(16);
    CHECK(!query());
    sources[2].bytes=initial;
    auto uploaded=bindings;
    uploaded[0].buffer=uploaded[2].buffer=scratch;
    Bytes page(result.size());
    page.back()=32;
    CHECK(cache.prepare(pipeline,{1,1,1},uploaded,scratch,page.data(),page.size(),2,reads) && page[4097]==17);
    cache.invalidate(file);
    CHECK(query()->bytes.empty());
    // A failed submission cannot publish the pending result. A later
    // staged dispatch can fill the same entry for a direct hit.
    page[4097]=0;
    CHECK(!cache.prepare(pipeline,{1,1,1},uploaded,scratch,page.data(),page.size(),2,reads));
    cache.complete(pipeline,result.data());
    CHECK(hit());
    cache.reset();
    CHECK(query()->bytes.empty());
    // Changes separated by a full block and a short tail form two runs.
    cache.reset();
    Bytes before(1040),after=before;
    std::vector<VkDescriptorBufferInfo> one{{{},0,before.size()}};
    std::array<DispatchInput,1> window{{{before}}};
    auto lookup=[&]{return cache.direct(pipeline,{1,1,1},one,window,before.size(),0);};
    CHECK(lookup()->bytes.empty());
    after[257]=3;after.back()=9;
    cache.complete(pipeline,after.data());
    const auto changed=lookup();
    CHECK(changed && changed->changed.size()==2);
    auto copy=before;
    size_t copied=0;
    for (auto [begin,length]:changed->changed) {
        std::memcpy(copy.data()+begin,changed->bytes.data()+begin,length);
        copied+=length;
    }
    CHECK(copy==after && copied==272);
    cache.reset();
    CHECK(lookup()->bytes.empty());
    cache.complete(pipeline,before.data());
    const auto same=lookup();
    CHECK(same && !same->bytes.empty() && same->changed.empty());
    std::cout<<"Direct cache hits preserve initial output, parameters, invalidation and staged reuse\n";
}
