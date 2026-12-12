#include "fragment.h"
#include "rain.h"
#include <spirv/unified1/spirv.h>
#include <spirv-tools/libspirv.hpp>
#include <map>

namespace ef {
namespace {
using std::string;
using std::string_view;

static string substitute(const string &text,const std::map<string,string> &names) {
    string result;
    result.reserve(text.size());
    bool quoted=false;
    for(size_t i=0;i<text.size();) {
        if (text[i]=='"') quoted=!quoted;
        if (text[i]!='%' || quoted) {result+=text[i++];continue;}
        size_t end=i+1;
        while(end<text.size() && text[end]>='0' && text[end]<='9') ++end;
        auto id=text.substr(i,end-i);
        auto found=names.find(id);
        result+=found!=names.end()?found->second:id;
        i=end;
    }
    return result;
}
struct Module {
    std::map<string,string> names,locations,types;
    string declarations,decorations,inputs;
    bool glsl{},imageQuery{};
    void add(string name,string declaration) {
        if (types.contains(name)) return;
        types[name]=name;
        declarations+=name+" = "+declaration+"\n";
    }
    void collect(string_view source) {
        while (!source.empty()) {
            const auto end=source.find('\n');
            auto line=source.substr(0,end);
            source=end==source.npos?string_view{}:source.substr(end+1);
            auto fields=line;
            auto token=[&]() {
                const auto start=fields.find_first_not_of(" \t\r");
                if (start==fields.npos) return string{};
                fields.remove_prefix(start);
                const auto length=fields.find_first_of(" \t\r");
                string value(fields.substr(0,length));
                fields.remove_prefix(value.size());
                return value;
            };
            auto id=token(),op=token(),a=token();
            // All types, locations and interface variables are global.
            // Function bodies often account for most of the module.
            if (op=="=" && a=="OpFunction") break;
            if(id=="OpEntryPoint" && op=="Fragment") names[a]="%zz_main";
            if(id=="OpCapability" && op=="ImageQuery") imageQuery=true;
            if(id=="OpDecorate" && a=="Location") locations[op]=token();
            if(op!="=") continue;
            auto b=token(),c=token();
            string name;
            if(a=="OpExtInstImport" && b=="\"GLSL.std.450\"") {name="%zz_glsl";glsl=true;}
            else if(a=="OpTypeInt" && b=="32") name=c=="1"?"%zz_int":"%zz_uint";
            else if(a=="OpTypeFloat" && b=="32") name="%zz_float";
            else if(a=="OpTypeBool") name="%zz_bool";
            else if(a=="OpTypeVoid") name="%zz_void";
            else if(a=="OpTypeVector" && names.contains(b)) name="%zz_v"+c+names[b].substr(4);
            else if(a=="OpTypePointer" && names.contains(c)) name="%zz_ptr_"+b+"_"+names[c].substr(4);
            else if(a=="OpTypeImage" && names.contains(b) && names[b]=="%zz_float" && c=="2D" && line.ends_with(" 0 0 0 1 Unknown")) name="%zz_image2d_float";
            else if(a=="OpTypeSampler") name="%zz_sampler";
            else if(a=="OpVariable" && locations.contains(id) && (c=="Input" || c=="Output"))
                name=(c=="Input"?"%zz_in_loc":"%zz_out_loc")+locations[id];
            if (!name.empty() && !types.contains(name)) {names[id]=name;types[name]=id;}
        }
    }
    void prepare(u32 set,FragmentMode mode,bool rain) {
        add("%zz_int","OpTypeInt 32 1");add("%zz_uint","OpTypeInt 32 0");
        add("%zz_float","OpTypeFloat 32");add("%zz_bool","OpTypeBool");
        for(auto n:{"float","int","uint"}) for(int j=2;j<=4;++j)
            add("%zz_v"+std::to_string(j)+n,"OpTypeVector %zz_"+string(n)+" "+std::to_string(j));
        add("%zz_ptr_Uniform_v4float","OpTypePointer Uniform %zz_v4float");
        add("%zz_image2d_float","OpTypeImage %zz_float 2D 0 0 0 1 Unknown");
        add("%zz_ptr_UniformConstant_image2d_float","OpTypePointer UniformConstant %zz_image2d_float");
        if (rain) {
            decorations+="OpDecorate %ef_rain DescriptorSet "+std::to_string(set)+"\n"
                         "OpDecorate %ef_rain Binding 3\n";
            inputs+=" %ef_rain";
            if (mode==FragmentMode::Rain) return;
        }
        if (mode==FragmentMode::Cutout || mode==FragmentMode::MaskedGlow) {
            declarations+="%ef_cutout_map = OpVariable %zz_ptr_UniformConstant_image2d_float UniformConstant\n";
            decorations+="OpDecorate %ef_cutout_map DescriptorSet "+std::to_string(set)+"\n"
                         "OpDecorate %ef_cutout_map Binding 2\n";
            inputs+=" %ef_cutout_map";
            if (mode==FragmentMode::Cutout) return;
        }
        if (mode==FragmentMode::Glow || mode==FragmentMode::MaskedGlow) {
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
            inputs+=" %ef_glow_params %ef_glow_map";
            return;
        }
        inputs=" %IniParams %t60 %t61";
        declarations+=
            "%ef_len = OpConstant %zz_uint 256\n"
            "%ef_array = OpTypeArray %zz_v4float %ef_len\n"
            "%ef_struct = OpTypeStruct %ef_array\n"
            "%ef_ptr = OpTypePointer Uniform %ef_struct\n"
            "%IniParams = OpVariable %ef_ptr Uniform\n"
            "%t60 = OpVariable %zz_ptr_UniformConstant_image2d_float UniformConstant\n"
            "%t61 = OpVariable %zz_ptr_UniformConstant_image2d_float UniformConstant\n";
        decorations="OpDecorate %ef_array ArrayStride 16\nOpDecorate %ef_struct Block\nOpMemberDecorate %ef_struct 0 Offset 0\n";
        u32 index=0;
        for(auto name:{"%IniParams","%t60","%t61"}) {
            decorations+="OpDecorate "+string(name)+" DescriptorSet "+std::to_string(set)+"\n";
            decorations+="OpDecorate "+string(name)+" Binding "+std::to_string(index++)+"\n";
        }
    }
};
}

Patched rewrite_fragment(std::span<const u32> words,u32 set,FragmentMode mode,
        const std::function<Patched(string &)> &rewrite,string &error,bool rain) {
    if (words.size()<6) return {};
    const auto version=words[1];
    if (version<0x10000 || version>0x10600) return {};
    const spv_target_env envs[]={SPV_ENV_UNIVERSAL_1_0,SPV_ENV_UNIVERSAL_1_1,SPV_ENV_UNIVERSAL_1_2,
        SPV_ENV_UNIVERSAL_1_3,SPV_ENV_UNIVERSAL_1_4,SPV_ENV_UNIVERSAL_1_5,SPV_ENV_UNIVERSAL_1_6};
    spvtools::SpirvTools tools(envs[(version>>8)&255]);
    tools.SetMessageConsumer([&](auto,auto,auto pos,auto msg){error+="line "+std::to_string(pos.line)+" "+msg;});
    string text;
    if(!tools.Disassemble(words.data(),words.size(),&text,SPV_BINARY_TO_TEXT_OPTION_NO_HEADER)) return {};
    Module module;
    module.collect(text);
    module.prepare(set,mode,rain);
    text=substitute(text,module.names);
    auto globals=text.find(" = OpFunction ");
    if (globals==text.npos) return {};
    text.insert(text.rfind('\n',globals)+1,module.declarations+"@zz_globals\n");
    auto type=text.find(" = OpType");
    if (type==text.npos) return {};
    text.insert(text.rfind('\n',type)+1,module.decorations);
    if (!module.glsl) {
        auto memory=text.find("OpMemoryModel ");
        if(memory==text.npos) return {};
        text.insert(memory,"%zz_glsl = OpExtInstImport \"GLSL.std.450\"\n");
    }
    if (!module.imageQuery) text.insert(0,"OpCapability ImageQuery\n");
    if (version>=0x10400) {
        auto entry=text.find("OpEntryPoint Fragment ");
        if(entry==text.npos) return {};
        text.insert(text.find('\n',entry),module.inputs);
    }
    auto result=rewrite(text);
    if (!result.matched) return {};
    if(!tools.Assemble(text,&result.words)) return {};
    spvtools::SpirvTools check(version>=0x10600?SPV_ENV_VULKAN_1_3:version>=0x10400?SPV_ENV_VULKAN_1_2:
        version>=0x10100?SPV_ENV_VULKAN_1_1:SPV_ENV_VULKAN_1_0);
    const auto before=error.size();
    check.SetMessageConsumer([&](auto,auto,auto pos,auto msg){error+="word "+std::to_string(pos.index)+" "+msg;});
    if (!check.Validate(result.words)) {
        // A game using relaxed block layout can still ship SPIR-V 1.0.
        // Only retry if the original shader needs this exact allowance.
        // Keep strict validation for layouts introduced by a patch.
        if (version!=0x10000) return {};
        const auto failed=error.size();
        spvtools::ValidatorOptions options;
        options.SetRelaxBlockLayout(true);
        if (check.Validate(words.data(),words.size()) ||
            !check.Validate(words.data(),words.size(),options) ||
            !check.Validate(result.words.data(),result.words.size(),options)) {
            error.resize(failed);
            return {};
        }
        error.resize(before);
    }
    return result;
}

// A droplet shader reads the same game image again for a different
// channel. Substitute just the selected load, retaining the sampler and UV.
static bool redirect_sample(string &text,std::span<const u32> words,const RainSample &rain) {
    const size_t pos=rain.loadWord;
    if (pos+4>words.size() || (words[pos]&0xffff)!=SpvOpLoad || words[pos+3]!=rain.variable) return false;
    const auto load="\n%"+std::to_string(words[pos+2])+" = OpLoad ";
    const auto id="%"+std::to_string(rain.variable);
    auto at=text.find(load);
    if (at==string::npos) return false;
    const auto typeEnd=text.find(' ',at+load.size());
    if (typeEnd==string::npos) return false;
    at=typeEnd+1;
    if (text.compare(at,id.size(),id) || text.find_first_of(" \n",at)!=at+id.size()) return false;
    text.replace(at,id.size(),"%ef_rain");
    // Keep the original pointer type, including the OpTypeImage Depth
    // operand. The game can declare an unknown depth rather than zero.
    const auto declaration="\n"+id+" = OpVariable ";
    const auto var=text.find(declaration);
    if (var==string::npos) return false;
    auto from=var+declaration.size();
    auto to=text.find(' ',from);
    if (to==string::npos || !string_view(text).substr(to).starts_with(" UniformConstant\n")) return false;
    const auto marker=text.find("@zz_globals\n");
    if (marker==string::npos) return false;
    text.insert(marker,"%ef_rain = OpVariable "+text.substr(from,to-from)+" UniformConstant\n");
    return true;
}

Patched material_fragment(std::span<const u32> words,u32 set,FragmentMode mode,string &error,const RainSample *rain) {
    if (mode==FragmentMode::Script || (mode==FragmentMode::Rain && !rain)) return {};
    return rewrite_fragment(words,set,mode,[&](string &text)->Patched {
        if (rain && !redirect_sample(text,words,*rain)) return {};
        const bool cutout=mode==FragmentMode::Cutout || mode==FragmentMode::MaskedGlow;
        const bool glow=mode==FragmentMode::Glow || mode==FragmentMode::MaskedGlow;
        if (cutout && !add_cutout(text)) return {};
        if (glow && !add_emission(text)) return {};
        constexpr string_view marker="@zz_globals\n";
        if (auto pos=text.find(marker);pos!=text.npos) text.erase(pos,marker.size());
        return {{},1,glow,cutout};
    },error,rain!=nullptr);
}
}
