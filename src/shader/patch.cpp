#include "patch.h"
#include <spirv-tools/libspirv.hpp>
#include <algorithm>
#include <sstream>
#include <map>
#include <charconv>
#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>

namespace ef {
namespace {
using std::string;
using std::string_view;

bool replace(string &text,const string &pattern,const string &replacement) {
    if (pattern.empty()) return true;
    int error=0;
    PCRE2_SIZE pos=0;
    using Regex=std::unique_ptr<pcre2_code,decltype(&pcre2_code_free)>;
    using MatchContext=std::unique_ptr<pcre2_match_context,decltype(&pcre2_match_context_free)>;
    auto normalized="(*LF)"+pattern;
    Regex re(pcre2_compile(reinterpret_cast<PCRE2_SPTR>(normalized.data()),normalized.size(),PCRE2_MULTILINE,&error,&pos,nullptr),pcre2_code_free);
    if (!re) return false;
    MatchContext ctx(pcre2_match_context_create(nullptr),pcre2_match_context_free);
    if (!ctx) return false;
    pcre2_set_match_limit(ctx.get(),1000000);
    pcre2_set_depth_limit(ctx.get(),30000);
    if (replacement.empty()) {
        // A pattern without a replacement is a predicate. A zero return
        // means the captures did not fit, but the match still succeeded.
        std::unique_ptr<pcre2_match_data,decltype(&pcre2_match_data_free)> match(
            pcre2_match_data_create(1,nullptr),pcre2_match_data_free);
        return match && pcre2_match(re.get(),reinterpret_cast<PCRE2_SPTR>(text.data()),
            text.size(),0,0,match.get(),ctx.get())>=0;
    }
    auto flags=PCRE2_SUBSTITUTE_EXTENDED|PCRE2_SUBSTITUTE_UNSET_EMPTY;
    string output(text.size()+3*replacement.size()+4096,'\0');
    size_t length=output.size();
    auto n=pcre2_substitute(re.get(),reinterpret_cast<PCRE2_SPTR>(text.data()),text.size(),0,flags,nullptr,ctx.get(),
        reinterpret_cast<PCRE2_SPTR>(replacement.data()),replacement.size(),reinterpret_cast<PCRE2_UCHAR *>(output.data()),&length);
    if (n<=0) return false;
    output.resize(length);text=std::move(output);
    return true;
}
static void replace_all(string &s,string_view from,string_view to) {
    size_t i=0;
    while ((i=s.find(from,i))!=s.npos) {
        s.replace(i,from.size(),to);i+=to.size();
    }
}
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
    string declarations,decorations;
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
    void prepare(u32 set) {
        add("%zz_int","OpTypeInt 32 1");add("%zz_uint","OpTypeInt 32 0");
        add("%zz_float","OpTypeFloat 32");add("%zz_bool","OpTypeBool");
        for(auto n:{"float","int","uint"}) for(int j=2;j<=4;++j)
            add("%zz_v"+std::to_string(j)+n,"OpTypeVector %zz_"+string(n)+" "+std::to_string(j));
        add("%zz_ptr_Uniform_v4float","OpTypePointer Uniform %zz_v4float");
        add("%zz_image2d_float","OpTypeImage %zz_float 2D 0 0 0 1 Unknown");
        add("%zz_ptr_UniformConstant_image2d_float","OpTypePointer UniformConstant %zz_image2d_float");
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

static string declarations(const Interface &interface) {
    string result;
    for(size_t i=0;i<interface.t.size();++i) {
        auto type=interface.t[i].type;
        if (type==VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE || type==VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER)
            result+="dcl_resource_texture2d (float,float,float,float) t"+std::to_string(i)+"\n";
    }
    for(unsigned i=0;i<8;++i) if (interface.outputs&(1u<<i))
        result+="dcl_output o"+std::to_string(i)+".xyzw\n";
    return result+"dcl_temps 1\n";
}
}

Patched patch_fragment(std::span<const u32> words,const Interface &interface,u32 set,
                       const std::vector<ShaderRule> &rules,string &error) {
    if (rules.empty() || words.size()<6 || !interface.outputs) return {};
    const auto version=words[1];
    if (version<0x10000 || version>0x10600) return {};
    auto desc=declarations(interface);
    std::vector<size_t> candidates;
    for (size_t i=0;i<rules.size();++i)
        if (replace(desc,rules[i].pattern,"")) candidates.push_back(i);
    if (candidates.empty()) return {};
    const spv_target_env envs[]={SPV_ENV_UNIVERSAL_1_0,SPV_ENV_UNIVERSAL_1_1,SPV_ENV_UNIVERSAL_1_2,
        SPV_ENV_UNIVERSAL_1_3,SPV_ENV_UNIVERSAL_1_4,SPV_ENV_UNIVERSAL_1_5,SPV_ENV_UNIVERSAL_1_6};
    spvtools::SpirvTools tools(envs[(version>>8)&255]);
    tools.SetMessageConsumer([&](auto,auto,auto pos,auto msg){error+="line "+std::to_string(pos.line)+" "+msg;});
    string text;
    if(!tools.Disassemble(words.data(),words.size(),&text,SPV_BINARY_TO_TEXT_OPTION_NO_HEADER)) return {};
    Module module;
    module.collect(text);
    module.prepare(set);
    text=substitute(text,module.names);
    const auto function=text.find("%zz_main = OpFunction ");
    if (function==text.npos) return {};
    auto label=text.find(" = OpLabel\n",function);
    if (label==text.npos) return {};
    auto first=text.find('\n',label)+1;
    while(first<text.size()) {
        auto end=text.find('\n',first);
        auto line=text.substr(first,end-first);
        if (line.find(" = OpVariable ")==line.npos && !line.starts_with("OpLine ") && line!="OpNoLine") break;
        if (end==text.npos) return {};
        first=end+1;
    }
    // Preserve the original block ID for instructions that precede an
    // outgoing edge. Successor OpPhi pairs still refer to that ID.
    auto labelStart=text.rfind('\n',label)+1;
    auto originalLabel=text.substr(labelStart,label-labelStart);
    text.insert(first,"@zz_entry\nOpBranch "+originalLabel+"\n"+originalLabel+" = OpLabel\n");
    text.replace(labelStart,label-labelStart,"%ef_prologue");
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
        text.insert(text.find('\n',entry)," %IniParams %t60 %t61");
    }
    Patched result;
    for (auto index:candidates) {
        const auto &rule=rules[index];
        const auto group=index+1;
        string work;
        bool match=true,changed=false;
        for (auto &step:rule.steps) {
            auto value=step.replace;
            if (!value.empty()) {
                if (!changed) work=text;
                std::istringstream names(rule.temporaries);
                for(string name;names>>name;) replace_all(value,"${"+name+"}","%ef"+std::to_string(group)+"_"+name);
                changed=true;
            }
            if (!replace(changed?work:text,step.search,value)) {match=false;break;}
        }
        if (match && changed) {
            text=std::move(work);
            ++result.matched;
            result.glow|=rule.declarations.find("t60")!=string::npos;
            result.mask|=rule.declarations.find("t61")!=string::npos;
        }
    }
    if (!result.matched) return {};
    replace_all(text,"@zz_entry\n","");
    replace_all(text,"@zz_globals\n","");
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
}
