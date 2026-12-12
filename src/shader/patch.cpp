#include "fragment.h"
#include <algorithm>
#include <sstream>
#include <memory>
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

static Patched apply_rules(string &text,const std::vector<ShaderRule> &rules,const std::vector<size_t> &candidates) {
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
    return result;
}

Patched patch_fragment(std::span<const u32> words,const Interface &interface,u32 set,
                       const std::vector<ShaderRule> &rules,string &error) {
    if (rules.empty() || words.size()<6 || !interface.outputs) return {};
    auto desc=declarations(interface);
    std::vector<size_t> candidates;
    for (size_t i=0;i<rules.size();++i)
        if (replace(desc,rules[i].pattern,"")) candidates.push_back(i);
    if (candidates.empty()) return {};
    return rewrite_fragment(words,set,FragmentMode::Script,[&](string &text) {
        return apply_rules(text,rules,candidates);
    },error);
}
}
