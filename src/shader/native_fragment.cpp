#include "fragment.h"
#include "rain.h"
#include <spirv/unified1/spirv.h>

namespace ef {
namespace {
using std::string;
using std::string_view;
using Words=std::span<const u32>;

struct Resources {
    string declarations,decorations;
    std::vector<string> inputs;
    Resources(u32 set,bool rain,bool cutout,bool glow) {
        if (rain) {
            decorations+="OpDecorate %ef_rain DescriptorSet "+std::to_string(set)+"\n"
                         "OpDecorate %ef_rain Binding 3\n";
            inputs.emplace_back("%ef_rain");
        }
        if (cutout) {
            declarations+="%ef_cutout_map = OpVariable %zz_ptr_UniformConstant_image2d_float UniformConstant\n";
            decorations+="OpDecorate %ef_cutout_map DescriptorSet "+std::to_string(set)+"\n"
                         "OpDecorate %ef_cutout_map Binding 2\n";
            inputs.emplace_back("%ef_cutout_map");
        }
        if (glow) {
            // Only the shader stages that use native emission see this block.
            declarations+=
                "%ef_surface = OpTypeStruct %zz_v4float\n"
                "%ef_uniform = OpTypePointer Uniform %ef_surface\n"
                "%ef_glow_params = OpVariable %ef_uniform Uniform\n"
                "%ef_glow_map = OpVariable %zz_ptr_UniformConstant_image2d_float UniformConstant\n";
            decorations+="OpDecorate %ef_surface Block\nOpMemberDecorate %ef_surface 0 Offset 0\n";
            for (auto name:{"%ef_glow_params","%ef_glow_map"})
                decorations+="OpDecorate "+string(name)+" DescriptorSet "+std::to_string(set)+"\n";
            decorations+="OpDecorate %ef_glow_params Binding 0\nOpDecorate %ef_glow_map Binding 1\n";
            inputs.emplace_back("%ef_glow_params");
            inputs.emplace_back("%ef_glow_map");
        }
        // Reuse the original rain pointer, including the image's Depth operand.
        if (rain) declarations+="%ef_rain = OpVariable %rain_ptr UniformConstant\n";
    }
};

// Native effects need only the shader interface and a few insertion sites.
// Leave the game's constants, debug information and function bodies binary.
struct Layout {
    struct Edit {
        size_t at;
        FragmentMode mode;
    };
    size_t memory{},entry{},types{},functions{};
    u32 signature{},rainPointer{},fragCoord{};
    std::vector<Edit> edits;
    std::vector<u32> interfaceWords;
    bool scan(Words words,const RainSample *rain,bool cutout,bool glow) {
        interfaceWords.assign(words.begin(),words.begin()+5);
        u32 main=0;
        bool inside=false,locals=false,loaded=false,returns=false;
        bool needCutout=cutout;
        for (size_t i=5;i<words.size();) {
            const auto p=words.data()+i;
            u32 n=p[0]>>16,op=p[0]&65535;
            if (!n || n>words.size()-i) return false;
            if (op==SpvOpFunction) {
                if (n!=5) return false;
                if (!functions) functions=i;
                inside=p[2]==main;
                if (inside) signature=p[4];
            }
            if (!functions) {
                if (op==SpvOpMemoryModel) memory=i;
                if (op==SpvOpDecorate && n==4 && p[2]==SpvDecorationBuiltIn && p[3]==SpvBuiltInFragCoord)
                    fragCoord=p[1];
                if (op==SpvOpEntryPoint && n>=4 && p[1]==SpvExecutionModelFragment) {
                    if (entry) return false;
                    entry=i;main=p[2];
                }
                // A discard cannot undo forced early depth/stencil writes.
                if (cutout && op==SpvOpExecutionMode && n>=3 && p[1]==main && p[2]==SpvExecutionModeEarlyFragmentTests)
                    return false;
                if (!types && op>=SpvOpTypeVoid && op<=SpvOpTypeForwardPointer) types=i;
                if (rain && op==SpvOpVariable && n==4 && p[2]==rain->variable && p[3]==SpvStorageClassUniformConstant)
                    rainPointer=p[1];
                if (op==SpvOpCapability || op==SpvOpExtInstImport || op==SpvOpEntryPoint ||
                    (op==SpvOpDecorate && n==4 && p[2]==SpvDecorationLocation) ||
                    (op>=SpvOpTypeVoid && op<=SpvOpTypeSampler) || op==SpvOpTypePointer ||
                    (op==SpvOpVariable && n>=4 && (p[3]==SpvStorageClassInput || p[3]==SpvStorageClassOutput)))
                    interfaceWords.insert(interfaceWords.end(),p,p+n);
            } else if (inside) {
                if (needCutout && op==SpvOpLabel) locals=true;
                else if (locals && op!=SpvOpVariable && op!=SpvOpLine && op!=SpvOpNoLine) {
                    edits.push_back({i,FragmentMode::Cutout});
                    locals=needCutout=false;
                }
                if (glow && op==SpvOpReturn) {
                    edits.push_back({i,FragmentMode::Glow});
                    returns=true;
                }
                if (op==SpvOpFunctionEnd) inside=false;
            }
            if (rain && i==rain->loadWord) {
                if (!functions || op!=SpvOpLoad || n<4 || p[3]!=rain->variable) return false;
                edits.push_back({i+3,FragmentMode::Rain});
                loaded=true;
            }
            i+=n;
        }
        return memory && entry>memory && types>entry && functions>types && signature &&
               !needCutout && (!glow || returns) && (!rain || (rainPointer && loaded));
    }
};

// Resolve the helper's symbolic IDs against the original module. New IDs
// start at its bound even when the game left gaps in the ID space.
struct Symbols {
    u32 next;
    std::map<string,u32> ids;
    string encode(string_view code) {
        string out;
        while (!code.empty()) {
            auto at=code.find('%');
            out+=code.substr(0,at);
            if (at==code.npos) break;
            code.remove_prefix(at);
            auto end=code.find_first_of(" \t\r\n");
            auto [it,added]=ids.try_emplace(string(code.substr(0,end)),next);
            if (added) ++next;
            out+='%';out+=std::to_string(it->second);
            code.remove_prefix(it->first.size());
        }
        return out;
    }
};

std::vector<u32> merge(Words words,Words patch,const Layout &layout,const FragmentSource &game,
                       const Resources &resources,Symbols &symbols) {
    std::vector<u32> out;
    out.reserve(words.size()+patch.size()+16);
    size_t cursor=0;
    auto copy=[&](size_t to) {
        out.insert(out.end(),words.data()+cursor,words.data()+to);
        cursor=to;
    };
    copy(5);
    if (!game.imageQuery) out.insert(out.end(),{(2u<<16)|SpvOpCapability,SpvCapabilityImageQuery});
    copy(layout.memory);
    size_t pos=5;
    auto append=[&]() {
        auto count=patch[pos]>>16;
        out.insert(out.end(),patch.data()+pos,patch.data()+pos+count);
        pos+=count;
    };
    if (game.glsl) pos+=patch[pos]>>16;
    else append();
    const bool addPosition=symbols.ids.contains("%shadow_position") && !layout.fragCoord;
    if (words[1]>=0x10400 || addPosition) {
        copy(layout.entry);
        auto entry=out.size();
        copy(layout.entry+(words[layout.entry]>>16));
        if (addPosition) {
            out.push_back(symbols.ids.at("%shadow_position"));
            out[entry]+=1u<<16;
        }
        if (words[1]>=0x10400) for (const auto &name:resources.inputs) {
            out.push_back(symbols.ids.at(name));
            out[entry]+=1u<<16;
        }
    }
    copy(layout.types);
    while (pos<patch.size() && ((patch[pos]&65535)==SpvOpDecorate || (patch[pos]&65535)==SpvOpMemberDecorate)) append();
    copy(layout.functions);
    while (pos<patch.size() && (patch[pos]&65535)!=SpvOpFunction) {
        auto op=patch[pos]&65535;
        if (op>=SpvOpTypeVoid && op<=SpvOpTypeForwardPointer && patch[pos+1]<words[3]) pos+=patch[pos]>>16;
        else append();
    }
    // Insert calls only in the entry point. Preserve original block IDs,
    // OpPhi predecessors, helper returns and early discards.
    for (auto [at,mode]:layout.edits) {
        copy(at);
        if (mode==FragmentMode::Rain) {
            out.push_back(symbols.ids.at("%ef_rain"));
            ++cursor;
        } else {
            auto function=mode==FragmentMode::Cutout?"%cut_test":"%emission";
            out.insert(out.end(),{(4u<<16)|SpvOpFunctionCall,symbols.ids.at("%zz_void"),
                symbols.next++,symbols.ids.at(function)});
        }
    }
    copy(words.size());
    out.insert(out.end(),patch.data()+pos,patch.data()+patch.size());
    out[3]=symbols.next;
    return out;
}
}

Patched material_fragment(Words words,u32 set,FragmentMode mode,string &error,const RainSample *rain) {
    if (mode==FragmentMode::Script || mode==FragmentMode::NoFade || (mode==FragmentMode::Rain && !rain) ||
        !fragment_header(words) || words[3]>kDefaultMaxIdBound) return {};
    const bool shadow=mode==FragmentMode::TranslucentShadow;
    const bool cutout=shadow || mode==FragmentMode::Cutout || mode==FragmentMode::MaskedGlow;
    const bool glow=mode==FragmentMode::Glow || mode==FragmentMode::MaskedGlow;
    Layout layout;
    if (!layout.scan(words,rain,cutout,glow)) return {};
    FragmentSource game(layout.interfaceWords,error);
    const auto &header=game.text;
    if (header.empty()) return {};
    const bool two=header.find("%zz_in_loc0 = OpVariable %zz_ptr_Input_v2float Input")!=header.npos;
    if ((cutout || glow) && !two && header.find("%zz_in_loc0 = OpVariable %zz_ptr_Input_v4float Input")==header.npos) return {};
    if (glow && header.find("%zz_out_loc0 = OpVariable %zz_ptr_Output_v4float Output")==header.npos) return {};

    Resources added(set,rain!=nullptr,cutout,glow || shadow);
    if (shadow && !layout.fragCoord) {
        added.decorations+="OpDecorate %shadow_position BuiltIn FragCoord\n";
        added.declarations+="%zz_ptr_Input_v4float = OpTypePointer Input %zz_v4float\n"
                            "%shadow_position = OpVariable %zz_ptr_Input_v4float Input\n";
    }
    MaterialCode code;
    if (cutout) add_cutout(code,two,shadow);
    if (glow) add_emission(code,two);
    Symbols symbols{words[3]};
    for (auto &[id,name]:game.names) symbols.ids[name]=std::stoul(id.substr(1));
    symbols.ids["%signature"]=layout.signature;
    symbols.ids["%rain_ptr"]=layout.rainPointer;
    if (shadow && layout.fragCoord) symbols.ids["%shadow_position"]=layout.fragCoord;
    // The assembler needs the import and scalar types to parse literals and
    // extended instructions. Omit declarations already present when merging.
    auto source=symbols.encode("%zz_glsl = OpExtInstImport \"GLSL.std.450\"\n"+
        added.decorations+fragment_types()+added.declarations+code.globals+code.functions);
    std::vector<u32> patch;
    if (!game.tools.Assemble(source,&patch,SPV_TEXT_TO_BINARY_OPTION_PRESERVE_NUMERIC_IDS)) return {};
    return validate_fragment(words,{merge(words,patch,layout,game,added,symbols),1,glow,cutout},error);
}
}
