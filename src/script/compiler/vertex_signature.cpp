#include "compiler.h"

namespace ef::script {
// Project a DXBC declaration sequence onto Vulkan locations. Position
// occupies a numbered DXBC register but no Vulkan varying location.
// Only a contiguous, explicitly numbered sequence can be translated.
std::optional<VertexSignature> vertex_signature(SV text) {
    auto take=[&](SV prefix) {
        if (!text.starts_with(prefix)) return false;
        text.remove_prefix(prefix.size());
        return true;
    };
    if (!take(R"rx(^vs_5_0\n)rx")) return {};
    take(R"rx((?:dcl_globalFlags[^\n]*\n)?)rx");
    VertexSignature result;
    while (take("dcl_constantbuffer CB")) {
        if (!take(std::to_string(result.indexed.size())) || !take(R"rx(\[\d+\], )rx")) return {};
        if (take(R"rx(immediateIndexed\n)rx")) result.indexed.push_back(false);
        else if (take(R"rx(dynamicIndexed\n)rx")) result.indexed.push_back(true);
        else return {};
    }
    if (result.indexed.empty()) {
        if (!take(R"rx((?:dcl_constantbuffer[^\n]*\n)+)rx")) return {};
        result.allowMore=true;
    } else result.allowMore=take(R"rx((?:dcl_constantbuffer[^\n]*\n)*)rx");
    if (!take(R"rx(dcl_resource_structured t\d+, \d+\n)rx")
        || !take(R"rx((?:dcl_(?:resource|sampler)[^\n]*\n)*)rx")
        || !take(R"rx((?:dcl_input v\d+\.[xyzw]+\n)+)rx")
        || !take(R"rx(dcl_input_sgv v\d+\.x, instance_id\n)rx")) return {};
    bool position=false;
    for (unsigned i=0;!text.empty();++i) {
        if (i>16) return {};
        if (take("dcl_output_siv o")) {
            if (position || !take(std::to_string(i)) || !take(R"rx(\.xyzw, position\n)rx")) return {};
            position=true;
            continue;
        }
        if (!take("dcl_output o") || !take(std::to_string(i)) || !take(R"(\.)")) return {};
        const auto length=text.find(R"(\n)");
        if (!length || length>4 || text.substr(0,length)!=SV("xyzw").substr(0,length)) return {};
        result.widths.push_back(unsigned(length));
        text.remove_prefix(length+2);
    }
    if (!position || result.widths.empty()) return {};
    return result;
}
} // namespace ef::script
