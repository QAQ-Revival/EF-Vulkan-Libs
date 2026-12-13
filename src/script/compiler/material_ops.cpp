#include "compiler.h"

namespace ef::script {
namespace {
bool remove(std::string &body,SV block,size_t count) {
    for (size_t i=0;i<count;++i) {
        auto at=body.find(block);
        if (at==string::npos) return false;
        body.erase(at,block.size());
    }
    return true;
}
}

// The register decoder validates the operands. Consume the corresponding
// instructions here so an extra operation never rides along unnoticed.
bool material_operations(const Section &replacement,const MaterialRule &rule,size_t checks,size_t redirects) {
    string ops;
    for (auto &line:replacement.lines) {
        if (line.empty()) continue;
        if (line.front()=='$' || line.front()=='}') {
            if (line.find("\\n")!=string::npos) return false;
            continue;
        }
        if (!line.ends_with("\\n") || line.find("\\n")!=line.size()-2) return false;
        auto instruction=SV(line).substr(0,line.find_first_of("( \t\\"));
        if (instruction.ends_with("_indexable")) instruction.remove_suffix(10);
        ops+=instruction;
        ops+=' ';
    }
    constexpr SV gate="ld if_z endif ";
    constexpr SV cut="if_nz resinfo add if_nz mul mov ftoi ld_aoffimmi if_z sample endif lt if_nz discard_z endif endif ";
    constexpr SV glow="resinfo add if_nz mul mov ftoi ld_aoffimmi ld dp4 if_z sample endif if_nz mov "
        "mov mov mov mov mov lt movc lt mov mov mov movc min add mad add div add add ge frc movc ge mov movc "
        "add frc mad add_sat add add add min max div add max mad mul mul endif endif ";
    if (rule.fade>=0 && !remove(ops,gate,1)) return false;
    if (!remove(ops,"ld ne ",1) || !remove(ops,"resinfo and add ",checks) ||
        !remove(ops,"if_nz else endif ",redirects)) return false;
    if (rule.glow>=0) {
        if (rule.cutout<0 || !remove(ops,glow,1) || !remove(ops,"if_nz mul else endif ",2)) return false;
    }
    if (rule.cutout>=0) {
        if (!remove(ops,cut,1)) return false;
        if (ops!=(rule.glow>=0?"mov ld mov endif ":"mov ld endif ")) return false;
        return true;
    }
    return ops.empty();
}
} // namespace ef::script
