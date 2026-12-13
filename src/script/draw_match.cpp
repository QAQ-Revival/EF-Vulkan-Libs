#include "draw_match.h"
#include <charconv>

namespace ef::script {
DrawTest *DrawRange::field(std::string_view key) {
    if (key=="match_index_count") return &indices;
    if (key=="match_first_index") return &first;
    if (key=="match_first_vertex") return &base;
    if (key=="match_instance_count") return &instances;
    if (key=="match_first_instance") return &start;
    if (key=="match_vertex_count") return &vertices;
    return nullptr;
}

bool DrawTest::parse(std::string_view text,bool signedField) {
    auto take=[&](std::string_view token) {
        if (!text.starts_with(token)) return false;
        text.remove_prefix(token.size());
        return true;
    };
    if (take("<=")) op=LessEqual;
    else if (take(">=")) op=GreaterEqual;
    else if (take("!=") || take("!")) op=NotEqual;
    else if (take("<")) op=Less;
    else if (take(">")) op=Greater;
    else {if (!take("==")) take("=");op=Equal;}
    while (take(" ") || take("\t")) {}
    if (take("+") && text.starts_with('-')) return false;
    auto parse_number=[&](auto &v) {
        const auto end=text.data()+text.size();
        auto [p,ec]=std::from_chars(text.data(),end,v);
        return ec==std::errc{} && p==end;
    };
    // Vulkan vertex offsets are signed. Indices and instance IDs are
    // unsigned and can use values beyond the signed 32-bit range.
    if (!signedField) return parse_number(value);
    int vertex;
    if (!parse_number(vertex)) return false;
    value=u32(vertex);
    return true;
}
} // namespace ef::script
