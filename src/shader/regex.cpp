#include "regex.h"
#include <memory>
#include <unordered_map>
#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>

namespace ef {
bool apply_pattern(std::string &text,const std::string &pattern,const std::string &replacement) {
    if (pattern.empty()) return true;
    int error=0;
    PCRE2_SIZE pos=0;
    using Regex=std::unique_ptr<pcre2_code,decltype(&pcre2_code_free)>;
    using MatchContext=std::unique_ptr<pcre2_match_context,decltype(&pcre2_match_context_free)>;
    // A rule is shared by many pipeline variants. Bound the cache per
    // compilation thread and cache syntax failures as well as successes.
    static thread_local std::unordered_map<std::string,Regex> expressions;
    auto found=expressions.find(pattern);
    if (found==expressions.end()) {
        if (expressions.size()>=128) expressions.clear();
        const auto normalized="(*LF)"+pattern;
        Regex compiled(pcre2_compile(reinterpret_cast<PCRE2_SPTR>(normalized.data()),normalized.size(),
            PCRE2_MULTILINE,&error,&pos,nullptr),pcre2_code_free);
        found=expressions.emplace(pattern,std::move(compiled)).first;
    }
    const auto &re=found->second;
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
    std::string output(text.size()+3*replacement.size()+4096,'\0');
    size_t length=output.size();
    auto n=pcre2_substitute(re.get(),reinterpret_cast<PCRE2_SPTR>(text.data()),text.size(),0,flags,nullptr,ctx.get(),
        reinterpret_cast<PCRE2_SPTR>(replacement.data()),replacement.size(),reinterpret_cast<PCRE2_UCHAR *>(output.data()),&length);
    if (n<=0) return false;
    output.resize(length);text=std::move(output);
    return true;
}
} // namespace ef
