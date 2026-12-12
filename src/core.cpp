#include "script.h"
#include "image_file.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <fstream>

namespace ef {
void Data::identify_game_view(uint64_t serial,uint64_t offset,uint64_t size) {
    // The game can rebind another slice of a shared buffer, or recycle a
    // handle. Its allocation serial and bound range identify the EFMI view.
    const uint64_t key[]={serial,offset,size};
    identity=0x20000000u | (crc32c(key,sizeof(key))&0x1fffffffu);
}
void Data::dimensions() {
    if (!image || file.empty() || fileInspected) return;
    fileInspected=true;
    ImageFile info;
    std::ifstream stream;
    if (!open_image(file,stream,info)) return;
    if (!width) width=info.width;
    if (!height) height=info.height;
    mips=info.mips;
    if (format.empty()) format="dxgi"+std::to_string(info.dxgi);
}
bool Data::load() {
    if (bytes) return !bytes->empty();
    if (file.empty() || image) return false;
    std::ifstream f(file, std::ios::binary | std::ios::ate);
    auto length = f.tellg();
    if (length <= 0 || length > 256ll*1024*1024) return false;
    bytes=std::make_shared<Bytes>(size_t(length));
    f.seekg(0);
    if (!f.read(reinterpret_cast<char *>(bytes->data()), length)) { bytes.reset(); return false; }
    return true;
}
size_t View::size() const {
    if (length) return length;
    if (!data || !data->load() || offset > data->bytes->size()) return 0;
    return data->bytes->size()-offset;
}
std::span<const unsigned char> View::read() const {
    if (data && data->mapped) {
        auto bytes=data->mapped();
        if (offset>bytes.size() || length>bytes.size()-offset) return {};
        return bytes.subspan(offset,length);
    }
    if (!data || !data->load() || offset>data->bytes->size() || length>data->bytes->size()-offset) return {};
    return {data->bytes->data()+offset,length?length:data->bytes->size()-offset};
}

std::span<const unsigned char> InstanceWindow::read(const View &v) {
    if (!v.data || !v.data->mapped || v.size()!=size) return v.read();
    if (source==v.data && offset==v.offset) return bytes;
    auto input=v.read();
    if (input.size()!=size) return {};
    copy_mapped(bytes.data(),input.data(),size);
    source=v.data;
    offset=v.offset;
    return bytes;
}

void Data::before_write() {
    zeroFrom=SIZE_MAX;
    recorded.reset();
    converted.clear();
    ++revision;
}
std::span<unsigned char> View::write() const {
    if (!data || data->mapped) return {};
    const auto n=read().size();
    if (!n) return {};
    data->before_write();
    if (data->bytes.use_count()>1) data->bytes=std::make_shared<Bytes>(*data->bytes);
    return {data->bytes->data()+offset,n};
}
View View::record() const {
    if (!data || data->mapped || original>=0) return *this;
    if (!data->recorded) {
        auto saved=std::make_shared<Data>(*data);
        saved->converted.clear();
        data->recorded=std::move(saved);
    }
    auto v=*this;
    v.data=data->recorded;
    return v;
}
DrawSlots::DrawSlots(const Slots &slots):ib(slots.ib.record()),wideBlend(slots.wideBlend) {
    for (size_t i=0;i<vb.size();++i) if (slots.vb[i].data) vb[i]=slots.vb[i].record();
    auto capture=[&](Stage stage,const auto &range) {
        for (u32 i=0;i<range.size();++i) if (range[i].data) {
            if (bindings.empty()) bindings.reserve(6);
            bindings.push_back({stage,i,range[i].record()});
        }
    };
    capture(VertexConstants,slots.vsCB);capture(PixelConstants,slots.psCB);
    capture(VertexViews,slots.vs);capture(PixelViews,slots.ps);
}
void DrawSlots::bind(Stage stage,u32 slot,const View &value) {
    for (auto &item:bindings) if (item.stage==stage && item.slot==slot) {
        item.view=value.record();
        return;
    }
    bindings.push_back({stage,slot,value.record()});
}
const View &DrawSlots::get(Stage stage,u32 slot) const {
    static const View empty;
    for (const auto &item:bindings) if (item.stage==stage && item.slot==slot) return item.view;
    return empty;
}
View View::repack(u32 stride) const {
    if (!data || !data->stride || !stride || stride>256 || !size() || size()%data->stride) return {};
    if (data->stride==stride) return *this;
    const auto source=read();
    if (source.empty()) return {};
    const auto count=source.size()/data->stride;
    if (count>256ull*1024*1024/stride) return {};
    bool cacheable=!offset && !length && !data->mapped;
    if (cacheable) {
        auto found=data->converted.find(stride);
        if (found!=data->converted.end() && found->second->revision==data->revision) return {found->second};
    }
    auto result=std::make_shared<Data>();
    result->revision=data->revision;result->stride=stride;result->sourceStride=data->stride;
    result->bytes=std::make_shared<Bytes>(count*stride);
    for (size_t i=0;i<count;++i)
        memcpy(result->bytes->data()+i*stride,source.data()+i*data->stride,std::min(stride,data->stride));
    if (cacheable) data->converted[stride]=result;
    return {result};
}
View View::copy() const {
    if (data && data->image) {
        auto clone=std::make_shared<Data>(*data);
        clone->recorded.reset();
        clone->identity=0;
        View result{std::move(clone)};
        result.viewFormat=viewFormat;
        return result;
    }
    auto src = read();
    if (src.empty()) return {};
    View result{std::make_shared<Data>()};
    if (data->mapped) {
        result.data->bytes=std::make_shared<Bytes>(src.size());
        copy_mapped(result.data->bytes->data(),src.data(),src.size());
    } else if (src.size()==data->bytes->size()) {
        result.data->bytes=data->bytes;
        result.data->zeroFrom=data->zeroFrom;
    }
    else result.data->bytes=std::make_shared<Bytes>(src.begin(),src.end());
    result.data->format = data->format;
    result.data->stride = data->stride;
    result.data->sourceStride = data->sourceStride ? data->sourceStride : data->stride;
    return result;
}

namespace {
struct Invalid {};
struct Buffer {
    const View &v;
    std::span<const unsigned char> bytes;
    std::span<unsigned char> output;
    explicit Buffer(const View &view, bool rw = false): v(view) {
        // ShapeKeyLoader accumulates several deltas into the same vertex.
        // Detach once before taking either span so reads see prior writes.
        if (rw) { output=v.write(); bytes=output; }
        else bytes=v.read();
    }
    Buffer(const View &view,InstanceWindow *window):v(view),bytes(window?window->read(view):view.read()) {}
    template<class T> T at(size_t i) const {
        if (i >= bytes.size()/sizeof(T)) throw Invalid{};
        T value;
        memcpy(&value,bytes.data()+i*sizeof(T),sizeof(T));
        return value;
    }
    template<class T> void put(size_t i, T value) {
        if (i>=output.size()/sizeof(T)) throw Invalid{};
        memcpy(output.data()+i*sizeof(T),&value,sizeof(T));
    }
    u32 index(size_t i) const {
        if (v.data && (v.data->format == "r16_uint" || v.data->stride == 2)) return at<uint16_t>(i);
        return at<u32>(i);
    }
    float delta(size_t i) const {
        if (v.data && v.data->format == "r16_float") {
            const u32 h = at<uint16_t>(i);
            const auto e = (h >> 10) & 31, m = h & 1023;
            if (e == 31) throw Invalid{};
            return (h & 32768 ? -1.f : 1.f) * std::ldexp(float(e ? 1024+m : m), e ? int(e)-25 : -24);
        }
        return at<float>(i);
    }
};

u32 positive(float x) {
    if (!(x >= 0 && x < 4294967296.0f)) throw Invalid{};
    return static_cast<u32>(x);
}
}

// Execute the small EFMI reference kernels directly on the mapped source
// data. The same byte layouts are used when publishing Vulkan buffers.
bool core_dispatch(const std::filesystem::path &source, Compute &c,InstanceWindow *window) {
    auto name = source.filename().wstring();
    std::transform(name.begin(),name.end(),name.begin(),::towlower);
    const auto &p = c.params;
    auto x = [&](size_t i){ return positive(p[i]); };
    try {
        if (!c.groups[0] || !c.groups[1] || !c.groups[2]) return true;
        if (name == L"mergedskeleton_bonedatainitializer.hlsl") {
            const auto prior=c.uav[0].data?c.uav[0].data->zeroFrom:SIZE_MAX;
            Buffer out(c.uav[0],true);
            const auto n = std::min<size_t>(size_t(c.groups[0])*64, out.bytes.size()/48);
            for (size_t i=0;i<n*12;++i) out.put<float>(i, (i%12)%5 == 0 ? 1.f : 0.f);
            if (n) out.v.data->zeroFrom=std::max(prior,out.v.offset+n*48);
        } else if (name == L"mergedskeleton_bonedataimporter_rollingbuffer.hlsl" ||
                   name == L"mergedskeleton_bonedataimporter_constantbuffer.hlsl") {
            const bool rolling = name.find(L"rollingbuffer") != std::wstring::npos;
            auto written=c.uav[0].data?c.uav[0].data->zeroFrom:SIZE_MAX;
            Buffer config(c.cb[0],rolling?window:nullptr), src(rolling ? c.inputs[0] : c.cb[0]), remap(c.inputs[1]), dst(c.uav[0],true);
            const size_t configIndex = size_t(x(4))*4;
            const auto n=std::min<size_t>(x(1),size_t(c.groups[0])*64);
            const bool remapped=x(2)!=0;
            for (size_t side=0;side<2;++side) {
                auto from = rolling ? config.at<u32>(configIndex+side) : positive(config.at<float>(configIndex+side+1));
                if ((rolling && from < 1536) || (!rolling && side && from == positive(config.at<float>(configIndex+1)))) continue;
                if (!n) continue;
                const size_t input=(size_t(from)+(rolling?3:4))*16;
                const size_t output=(size_t(x(5))+side*x(6)+size_t(x(0))*3)*16;
                if (output+n*48>dst.output.size()) throw Invalid{};
                written=std::max(written,dst.v.offset+output+n*48);
                auto *target=dst.output.data()+output;
                // Fetch whole runs of adjacent matrices from device-mapped
                // memory. Scaling each scalar directly there serializes reads.
                for (size_t i=0;i<n;) {
                    const size_t bone=remapped?remap.index(i):i;
                    size_t end=remapped?i+1:n;
                    while (end<n && remap.index(end)==bone+(end-i)) ++end;
                    const size_t start=input+bone*48, length=(end-i)*48;
                    if (start+length>src.bytes.size()) throw Invalid{};
                    copy_mapped(target+i*48,src.bytes.data()+start,length);
                    i=end;
                }
                if (p[3]!=1.f) for (size_t i=0;i<n*48;i+=16) {
                    float row[4];
                    memcpy(row,target+i,16);
                    for (float &v:row) v*=p[3];
                    memcpy(target+i,row,16);
                }
            }
            if (!dst.output.empty()) dst.v.data->zeroFrom=written;
        } else if (name == L"mergedskeleton_instanceconfigoverrider_rollingbuffer.hlsl" ||
                   name == L"mergedskeleton_instanceconfigoverrider_constantbuffer.hlsl") {
            const bool rolling = name.find(L"rollingbuffer") != std::wstring::npos;
            Buffer config(c.cb[0],rolling?window:nullptr), dst(c.uav[0],true);
            const size_t first=size_t(x(1))*16, length=rolling?256:64;
            if (config.bytes.size()<first+length || dst.output.size()<length) throw Invalid{};
            copy_mapped(dst.output.data(),config.bytes.data()+first,length);
            if (rolling) for (size_t i=0;i<2;++i) {
                u32 value = dst.at<u32>(20+i);
                if (value >= 1536) value = x(0)+(i?x(3):0);
                dst.put<u32>(size_t(x(2))*4+20+i,value);
            }
        } else if (name == L"skapekeysetter.hlsl" || name == L"shapekeysetter.hlsl") {
            Buffer values(c.uav[3],true);
            values.put<float>(size_t(x(0))+x(0)/127,p[1]);
        } else if (name == L"shapekeyloader.hlsl") {
            Buffer config(c.inputs[0]), ids(c.inputs[1]), offsets(c.inputs[2]), values(c.uav[3]), dst(c.uav[0],true);
            size_t batch=x(0), base=(2+batch*33)*4, start=config.at<u32>(base);
            size_t idStride=ids.v.data ? std::max(1u,ids.v.data->stride/4) : 1;
            size_t deltaStride=offsets.v.data ? std::max(1u,offsets.v.data->stride/4) : 1;
            for (size_t i=0;i<127;++i) {
                auto value=values.at<float>(batch*128+i);
                if (!value) continue;
                const auto begin=config.at<u32>(base+4+i);
                auto end=std::min<size_t>(config.at<u32>(base+5+i),size_t(c.groups[0])*32);
                for (size_t j=begin;j<end;++j) {
                    size_t index=ids.index((start+j)*idStride);
                    for (size_t k=0;k<3;++k) {
                        float delta=offsets.delta(((start+j)*3+k)*deltaStride)*value*config.at<float>(k);
                        if (!(delta >= -2147483648.f && delta < 2147483648.f)) throw Invalid{};
                        auto quantized = int32_t(std::nearbyint(delta));
                        dst.put<u32>(index*3+k,dst.at<u32>(index*3+k)+static_cast<u32>(quantized));
                    }
                }
            }
        } else if (name == L"shapekeydequantizer.hlsl" || name == L"shapekeyedpositioncopier.hlsl") {
            bool convert = name == L"shapekeydequantizer.hlsl";
            Buffer positions(c.inputs[convert?1:0]), cfg(c.inputs[0]), deltas(c.uav[0]), dst(c.uav[convert?2:0],true);
            size_t n=std::min<size_t>(x(1),size_t(c.groups[0])*64);
            if (x(2)<3 || x(3)<3 || n>dst.bytes.size()/12) throw Invalid{};
            for (size_t i=x(0);i<size_t(x(0))+n;++i) for (size_t k=0;k<3;++k) {
                float v=positions.at<float>(i*x(2)+k);
                if (convert) v+=float(deltas.at<int32_t>(i*3+k))*cfg.at<float>(4+k);
                dst.put<float>(i*x(3)+k,v);
            }
        } else return false;
        return true;
    } catch (Invalid) { return false; }
}
}
