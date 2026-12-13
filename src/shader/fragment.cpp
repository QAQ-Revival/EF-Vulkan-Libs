#include "fragment.h"
#include <spirv/unified1/spirv.h>

namespace ef {
namespace {
using std::string;
using std::string_view;
using Words=std::span<const u32>;

constexpr spv_target_env envs[]={SPV_ENV_UNIVERSAL_1_0,SPV_ENV_UNIVERSAL_1_1,SPV_ENV_UNIVERSAL_1_2,
    SPV_ENV_UNIVERSAL_1_3,SPV_ENV_UNIVERSAL_1_4,SPV_ENV_UNIVERSAL_1_5,SPV_ENV_UNIVERSAL_1_6};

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
}

bool fragment_header(Words words) {
    return words.size()>=6 && words[0]==SpvMagicNumber && words[1]>=0x10000 && words[1]<=0x10600;
}

FragmentSource::FragmentSource(Words words,string &error):tools(envs[(words[1]>>8)&255]) {
    tools.SetMessageConsumer([&](auto,auto,auto pos,auto msg){error+="line "+std::to_string(pos.line)+" "+msg;});
    if (!tools.Disassemble(words.data(),words.size(),&text,SPV_BINARY_TO_TEXT_OPTION_NO_HEADER)) return;
    std::map<string,string> locations;
    string_view source(text);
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
        if (!name.empty() && types.insert(name).second) names[id]=name;
    }
    text=substitute(text,names);
}

string fragment_types(const std::set<string> &defined) {
    string declarations;
    auto add=[&](const string &name,const string &declaration) {
        if (!defined.contains(name)) declarations+=name+" = "+declaration+"\n";
    };
    add("%zz_int","OpTypeInt 32 1");add("%zz_uint","OpTypeInt 32 0");
    add("%zz_float","OpTypeFloat 32");add("%zz_bool","OpTypeBool");
    for(auto n:{"float","int","uint"}) for(int j=2;j<=4;++j)
        add("%zz_v"+std::to_string(j)+n,"OpTypeVector %zz_"+string(n)+" "+std::to_string(j));
    add("%zz_ptr_Uniform_v4float","OpTypePointer Uniform %zz_v4float");
    add("%zz_image2d_float","OpTypeImage %zz_float 2D 0 0 0 1 Unknown");
    add("%zz_ptr_UniformConstant_image2d_float","OpTypePointer UniformConstant %zz_image2d_float");
    return declarations;
}

Patched validate_fragment(Words words,Patched result,string &error) {
    const auto version=words[1];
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
Patched rewrite_fragment(Words words,u32 set,const std::function<Patched(string &)> &rewrite,string &error,bool maskBinding) {
    if (!fragment_header(words)) return {};
    FragmentSource module(words,error);
    auto &text=module.text;
    if (text.empty()) return {};
    auto declarations=fragment_types(module.types)+
        "%ef_len = OpConstant %zz_uint "+(maskBinding?"257\n":"256\n")+
        "%ef_array = OpTypeArray %zz_v4float %ef_len\n"
        "%ef_struct = OpTypeStruct %ef_array\n"
        "%ef_ptr = OpTypePointer Uniform %ef_struct\n"
        "%IniParams = OpVariable %ef_ptr Uniform\n"
        "%t60 = OpVariable %zz_ptr_UniformConstant_image2d_float UniformConstant\n"
        "%t61 = OpVariable %zz_ptr_UniformConstant_image2d_float UniformConstant\n";
    if (maskBinding)
        declarations+="%ef_mask = OpVariable %zz_ptr_UniformConstant_image2d_float UniformConstant\n";
    string decorations="OpDecorate %ef_array ArrayStride 16\nOpDecorate %ef_struct Block\nOpMemberDecorate %ef_struct 0 Offset 0\n";
    u32 index=0;
    for(auto name:{"%IniParams","%t60","%t61"}) {
        decorations+="OpDecorate "+string(name)+" DescriptorSet "+std::to_string(set)+"\n";
        decorations+="OpDecorate "+string(name)+" Binding "+std::to_string(index++)+"\n";
    }
    if (maskBinding) decorations+="OpDecorate %ef_mask DescriptorSet "+std::to_string(set)+"\nOpDecorate %ef_mask Binding 3\n";
    auto globals=text.find(" = OpFunction ");
    if (globals==text.npos) return {};
    text.insert(text.rfind('\n',globals)+1,declarations+"@zz_globals\n");
    auto type=text.find(" = OpType");
    if (type==text.npos) return {};
    text.insert(text.rfind('\n',type)+1,decorations);
    if (!module.glsl) {
        auto memory=text.find("OpMemoryModel ");
        if(memory==text.npos) return {};
        text.insert(memory,"%zz_glsl = OpExtInstImport \"GLSL.std.450\"\n");
    }
    if (!module.imageQuery) text.insert(0,"OpCapability ImageQuery\n");
    if (words[1]>=0x10400) {
        auto entry=text.find("OpEntryPoint Fragment ");
        if(entry==text.npos) return {};
        text.insert(text.find('\n',entry),maskBinding?" %IniParams %t60 %t61 %ef_mask":" %IniParams %t60 %t61");
    }
    auto result=rewrite(text);
    if (!result.matched) return {};
    if(!module.tools.Assemble(text,&result.words)) return {};
    return validate_fragment(words,std::move(result),error);
}
}
