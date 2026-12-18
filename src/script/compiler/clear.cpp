#include "compiler.h"
#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstdlib>

namespace ef::script {
// Keep exact integer literals alongside floating point channels. The
// destination format can depend on a binding made later by the script.
Instruction Compiler::clear_command(string text,bool window) {
    std::replace(text.begin(),text.end(),'\t',' ');
    ClearCommand command;
    command.window=window;
    size_t n=0;
    for (auto &token:split(text,' ')) {
        if (token.empty()) continue;
        if (token=="int") {command.integer=true;continue;}
        if (token=="depth") {command.depth=true;continue;}
        if (token=="stencil") {command.stencil=true;continue;}
        if (!command.dest.name && (token.starts_with("resource") || token.starts_with("pool") ||
            token=="this" || token=="ib" || token.starts_with("vb") || token.starts_with("vs-") ||
            token.starts_with("ps-") || token.starts_with("cs-") || token=="od" || slot(token,"o",8)>=0)) {
            command.dest=address(token,true);
            continue;
        }
        if (n>=4) throw Fault{"too many clear values"};
        if (token.starts_with("0x")) {
            const auto end=token.data()+token.size();
            auto parsed=std::from_chars(token.data()+2,end,command.bits[n],16);
            if (parsed.ec!=std::errc{} || parsed.ptr!=end) throw Fault{"invalid clear integer"};
            command.values[n]=std::bit_cast<float>(command.bits[n]);
            command.integer=true;
        } else {
            char *end=nullptr;
            const float value=std::strtof(token.c_str(),&end);
            if (end!=token.data()+token.size() || !std::isfinite(value)) throw Fault{"invalid clear value"};
            command.values[n]=value;
            if (value>=-2147483648.f && value<4294967296.f) command.bits[n]=u32(int64_t(value));
            else command.outsideInteger=true;
        }
        ++n;
    }
    if (!command.dest.name) throw Fault{"missing clear destination"};
    for (size_t j=n?n:1;j<4;++j) {
        command.values[j]=command.values[j-1];
        command.bits[j]=command.bits[j-1];
    }
    program.clears.push_back(command);
    return {Op::Clear,Id(program.clears.size()-1)};
}
} // namespace ef::script
