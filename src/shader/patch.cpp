#include "fragment.h"
#include <algorithm>
#include <sstream>
#include "regex.h"
#include "mask_patch.h"

namespace ef {
namespace {
using std::string;
using std::string_view;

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
        if (rule.mask) {
            if (insert_mask(text,*rule.mask,group)) {
                ++result.matched;
                result.mask=true;
            }
            continue;
        }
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
            if (!apply_pattern(changed?work:text,step.search,value)) {match=false;break;}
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
    if (rules.empty() || words.size()<6) return {};
    auto desc=declarations(interface);
    std::vector<size_t> candidates;
    bool masks=false;
    for (size_t i=0;i<rules.size();++i) {
        if (rules[i].mask) {
            if (!mask_matches(words,interface,rules[i])) continue;
            masks=true;
        } else if (!interface.outputs || !apply_pattern(desc,rules[i].pattern,"")) continue;
        candidates.push_back(i);
    }
    if (candidates.empty()) return {};
    return rewrite_fragment(words,set,[&](string &text) {
        return apply_rules(text,rules,candidates);
    },error,masks);
}
}
