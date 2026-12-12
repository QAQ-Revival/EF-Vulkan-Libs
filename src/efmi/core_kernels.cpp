#include "core_kernels.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

namespace ef {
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

// Validate both poses and the entire remap before acquiring the writable
// view. The compute fallback and subsequent draws share this palette.
bool import_bones(Compute &c,InstanceWindow *window,bool rolling) {
    constexpr size_t row=16,matrix=3*row;
    auto param=[&](size_t i){return size_t(positive(c.params[i]));};
    const auto n=std::min(param(1),size_t(c.groups[0])*64);
    if (!n) return true;

    Buffer config(c.cb[0],rolling?window:nullptr);
    const size_t index=param(4)*4;
    struct Pose {size_t input,output;};
    std::array<Pose,2> poses;
    size_t count=0;
    for (size_t side=0;side<2;++side) {
        const auto from=rolling?config.at<u32>(index+side):positive(config.at<float>(index+side+1));
        if (rolling && from<1536) continue;
        const auto input=(size_t(from)+(rolling?3:4))*row;
        if (!rolling && side && input==poses[0].input) continue;
        poses[count++]={input,(param(5)+side*param(6)+param(0)*3)*row};
    }
    if (!count) return true;
    const auto &dst=c.uav[0];
    const auto end=poses[count-1].output+n*matrix;
    if (!dst.data || dst.data->mapped || end>dst.read().size()) return false;
    const auto src=rolling?c.inputs[0].read():config.bytes;
    const auto base=std::max(poses[0].input,poses[count-1].input);
    if (base>src.size()) return false;
    const auto available=(src.size()-base)/matrix;

    // Resolve adjacent runs once for both sides. The ordinary sequential
    // case needs no allocation or access to an unbound remap.
    struct Run {size_t start,length;};
    Run direct{0,n*matrix};
    std::span<const Run> runs(&direct,1);
    std::vector<Run> mapped;
    if (param(2)) {
        Buffer remap(c.inputs[1]);
        const bool bytes=remap.v.data && remap.v.data->format=="r8_uint";
        for (size_t i=0;i<n;++i) {
            const size_t bone=bytes?remap.at<uint8_t>(i):remap.index(i);
            if (bone>=available) return false;
            if (!mapped.empty() && mapped.back().start+mapped.back().length==bone*matrix)
                mapped.back().length+=matrix;
            else mapped.push_back({bone*matrix,matrix});
        }
        runs=mapped;
    } else if (n>available) return false;

    const auto written=std::max(dst.data->zeroFrom,dst.offset+end);
    auto output=dst.write();
    for (size_t side=0;side<count;++side) {
        const auto pose=poses[side];
        auto *target=output.data()+pose.output;
        size_t copied=0;
        for (const auto &run:runs) {
            copy_mapped(target+copied,src.data()+pose.input+run.start,run.length);
            copied+=run.length;
        }
        if (c.params[3]!=1.f) for (size_t i=0;i<copied;i+=row) {
            float values[4];
            memcpy(values,target+i,row);
            for (float &v:values) v*=c.params[3];
            memcpy(target+i,values,row);
        }
    }
    dst.data->zeroFrom=written;
    return true;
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
            return import_bones(c,window,name.find(L"rollingbuffer")!=std::wstring::npos);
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
} // namespace ef
