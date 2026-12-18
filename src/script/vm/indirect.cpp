#include "machine.h"
#include <cmath>

namespace ef::script {
// A command consumes a single little-endian D3D argument record. Avoid
// floating-point conversions of the buffer words, including signed base vertex.
std::array<u32,5> Machine::indirect_arguments(const Instruction &i) {
    const auto value=eval(i.b);
    if (!(value>=0 && value<4294967296.f) || std::trunc(value)!=value || (u32(value)&3))
        throw Fault{"indirect argument byte offset"};
    const auto &address=program.indirectSources.at(i.a);
    const auto v=source(address);
    std::array<u32,5> words{};
    if (!v.data) {
        if (address.offset || v.original>=0) throw Fault{"invalid indirect argument view"};
        return words; // An explicitly unbound source issues no command.
    }
    if (v.data->image || (v.data->bufferSerial && !v.data->argumentSource))
        throw Fault{"unavailable indirect argument buffer"};
    const auto bytes=v.read();
    const size_t offset=u32(value);
    const size_t count=i.op==Op::DispatchIndirect?3:i.op==Op::RenderIndirect?4:5;
    const auto length=count*sizeof(u32);
    if ((v.offset&3) || offset>bytes.size() || length>bytes.size()-offset)
        throw Fault{"indirect argument range"};
    copy_mapped(words.data(),bytes.data()+offset,length);
    if (i.op==Op::DispatchIndirect) {
        if (words[0]>65535 || words[1]>65535 || words[2]>65535)
            throw Fault{"indirect dispatch dimensions"};
    } else if (words[0] && words[1]) {
        if (words[0]-1>UINT32_MAX-words[2] || words[1]-1>UINT32_MAX-words[count-1])
            throw Fault{"indirect draw range"};
    }
    return words;
}
} // namespace ef::script
