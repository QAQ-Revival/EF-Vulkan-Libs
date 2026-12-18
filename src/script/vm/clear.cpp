#include "machine.h"
#include "script/redirect.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

namespace ef::script {
namespace {
struct Pattern {
    std::array<unsigned char,16> bytes{};
    size_t width{};
};

// Round a finite float to binary16, including subnormals and ties to even.
uint16_t half(float value) {
    const u32 bits=std::bit_cast<u32>(value);
    const auto sign=u32(bits>>16)&0x8000;
    const int exponent=int((bits>>23)&255)-127;
    if (exponent< -25) return uint16_t(sign);
    if (exponent>15) return uint16_t(sign|0x7c00);
    const u32 mantissa=(bits&0x7fffff)|0x800000;
    const auto shift=13+std::max(-14-exponent,0);
    const auto rounded=(mantissa+((1u<<(shift-1))-1)+((mantissa>>shift)&1))>>shift;
    return uint16_t(sign|((std::max(exponent+14,0)<<10)+rounded));
}

Pattern pattern(const View &view,const ClearCommand &c) {
    Pattern p;
    if (c.depth || c.stencil) throw Fault{"depth or stencil clear on a buffer"};
    if (std::all_of(c.values.begin(),c.values.end(),[](float x){return std::bit_cast<u32>(x)==0;}))
        return p;
    // A typed REF alias carries its own format. Clearing via the alias
    // writes the shared allocation in that format without changing the owner.
    const auto &data=*view.data;
    SV format=view.viewFormat?format_name(view.viewFormat):SV(data.format);
    if (view.viewFormat && format.empty()) throw Fault{"unknown clear view"};
    // A structured or raw UAV repeats just the first word.
    if (!view.viewFormat && (data.structured || format.empty() || format=="r32_typeless")) {
        if (c.outsideInteger) throw Fault{"clear value outside integer range"};
        std::memcpy(p.bytes.data(),c.bits.data(),4);
        p.width=4;
        return p;
    }
    const auto end=format.find('_');
    if (end==SV::npos) throw Fault{"unknown clear format"};
    const auto kind=format.substr(end+1);
    const bool integer=c.integer || kind=="uint" || kind=="sint";
    if (integer && c.outsideInteger) throw Fault{"clear value outside integer range"};
    auto components=format.substr(0,end);
    for (size_t i=0;!components.empty();++i) {
        if (i>=4 || components.front()!=SV("rgba")[i]) throw Fault{"unsupported clear channels"};
        components.remove_prefix(1);
        const auto digits=components.find_first_not_of("0123456789");
        const int bits=number(components.substr(0,digits));
        if (bits!=8 && bits!=16 && bits!=32) throw Fault{"unsupported clear width"};
        components=digits==SV::npos?SV{}:components.substr(digits);
        const auto f=c.values[i];
        u32 value=c.bits[i];
        if (!integer) {
            if (kind=="float" && bits==32) value=std::bit_cast<u32>(f);
            else if (kind=="float" && bits==16) value=half(f);
            else if (kind=="unorm" && bits<=16)
                value=u32(std::nearbyint(double(std::clamp(f,0.f,1.f))*((1u<<bits)-1)));
            else if (kind=="snorm" && bits<=16)
                value=u32(int(std::nearbyint(double(std::clamp(f,-1.f,1.f))*((1u<<(bits-1))-1))));
            else throw Fault{"unsupported clear format"};
        }
        std::memcpy(p.bytes.data()+p.width,&value,bits/8);
        p.width+=bits/8;
    }
    if (!p.width) throw Fault{"empty clear format"};
    return p;
}

struct Fill {
    View view;
    Pattern value;
    void apply() const {
        const auto prior=view.data->zeroFrom;
        auto output=view.write();
        const auto end=view.offset+output.size();
        if (!value.width) {
            std::memset(output.data(),0,output.size());
            view.data->zeroFrom=end>=std::min(prior,view.data->bytes->size())?std::min(prior,view.offset):prior;
            return;
        }
        std::memcpy(output.data(),value.bytes.data(),value.width);
        for (size_t n=value.width;n<output.size();n*=2)
            std::memcpy(output.data()+n,output.data(),std::min(n,output.size()-n));
        view.data->zeroFrom=std::max(prior,end);
    }
};
}

void Machine::clear_resource(const ClearCommand &c) {
    const auto &a=c.dest;
    auto prepare=[&](View v) {
        if (!v.data || v.data->image || v.data->mapped || v.read().empty()) throw Fault{"clear target"};
        const auto p=pattern(v,c);
        if (p.width && (v.offset%p.width || v.size()%p.width)) throw Fault{"partial clear element"};
        return Fill{std::move(v),p};
    };
    if (!a.last) {
        auto &dest=view(a.name,a.index);
        if (&dest==&program.symbols[none].resource) return;
        if (dest.data && dest.data->image) {
            if (a.offset || c.integer || c.stencil || c.depth) throw Fault{"unsupported image clear"};
            if (!out) {
                if (!clear_overlay(dest,c.values)) throw Fault{"unsupported overlay clear"};
                return;
            }
            if (!input || !input->redirect ||
                !input->redirect->clear(out->draws.size(),dest,c.values)) throw KeepOriginal{};
            return;
        }
        auto window=dest;
        if (!select_region(window,a,false)) throw Fault{"clear range"};
        prepare(std::move(window)).apply();
        return;
    }
    const auto range=resolve_range(a);
    if (budget<range.count) throw Fault{"command limit"};
    budget-=range.count;
    std::vector<Fill> fills;
    fills.reserve(range.count);
    for (u32 i=0;i<range.count;++i) fills.push_back(prepare(range_view(range,i)));
    for (auto &fill:fills) fill.apply();
}
} // namespace ef::script
