#pragma once
#include "scripts.h"

namespace ef::script {
struct DrawTest {
    enum Comparison : uint8_t {Any,Equal,NotEqual,Less,LessEqual,Greater,GreaterEqual};
    Comparison op=Any;
    u32 value{};
    bool operator==(const DrawTest &) const=default;
    bool parse(std::string_view text,bool signedField);
    template<class T> bool matches(T actual) const {
        const T rhs=static_cast<T>(value);
        switch (op) {
        case Any:return true;
        case Equal:return actual==rhs;
        case NotEqual:return actual!=rhs;
        case Less:return actual<rhs;
        case LessEqual:return actual<=rhs;
        case Greater:return actual>rhs;
        case GreaterEqual:return actual>=rhs;
        }
        return false;
    }
};

struct DrawRange {
    DrawTest indices,first,base,instances,start,vertices;
    bool operator==(const DrawRange &) const=default;
    DrawTest *field(std::string_view key);
    bool matches(const DrawArgs &draw) const {
        return indices.matches(draw.count) && first.matches(draw.first) && base.matches(draw.base) &&
               instances.matches(draw.instances) && start.matches(draw.start) && vertices.matches(draw.vertices);
    }
};
} // namespace ef::script
