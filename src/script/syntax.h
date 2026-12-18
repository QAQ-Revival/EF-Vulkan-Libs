#pragma once
#include <charconv>
#include <cmath>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ef::script {
namespace fs = std::filesystem;
using std::string;
using SV = std::string_view;
inline string lower(string s) {
    for (auto &c:s) if (c >= 'A' && c <= 'Z') c+='a'-'A';
    return s;
}
inline string utf(const fs::path &p) {
    auto u=p.u8string();
    return {u.begin(),u.end()};
}
inline string trim(SV s) {
    const auto i=s.find_first_not_of(" \r\n\t");
    return i==SV::npos ? string{} : string(s.substr(i,s.find_last_not_of(" \r\n\t")-i+1));
}
inline bool take(string &s,SV prefix) {
    if (!s.starts_with(prefix)) return false;
    s=trim(SV(s).substr(prefix.size()));
    return true;
}
inline std::vector<string> split(SV s,char comma=',') {
    int depth=0;
    std::vector<string> result;
    size_t from=0;
    for(size_t i=0;i<s.size();++i) {
        if (s[i]=='(' || s[i]=='[') ++depth;
        if (s[i]==')' || s[i]==']') --depth;
        if (depth==0 && s[i]==comma) {
            result.emplace_back(trim(s.substr(from,i-from)));
            from=i+1;
        }
    }
    result.emplace_back(trim(s.substr(from)));
    return result;
}
inline int number(SV s,int fallback=-1) {
    int n;
    auto r=std::from_chars(s.data(),s.data()+s.size(),n);
    return r.ec==std::errc{} && r.ptr==s.data()+s.size()?n:fallback;
}
struct Fault { string what; };
inline int integer(float n) {
    if (!std::isfinite(n) || n < -2147483648.f || n >= 2147483648.f) throw Fault{"integer range"};
    return static_cast<int>(n);
}
inline u32 positive(float n) {
    int i=integer(n); if (i<0) throw Fault{"negative range"}; return static_cast<u32>(i);
}
inline int param_index(SV n) {
    if (n.empty() || n.size()>4) return -1;
    const auto k=SV("xyzw").find(n.front());
    int i=n.size()==1 ? 0 : number(n.substr(1));
    return k!=SV::npos && i>=0 && i<256 ? i*4+int(k) : -1;
}
inline std::pair<string,string> pair_of(SV line) {
    auto eq=line.find('=');
    return {lower(trim(line.substr(0,eq))),eq==SV::npos ? string{} : trim(line.substr(eq+1))};
}
inline bool inside(const fs::path &root, const fs::path &p) {
    auto rel=p.lexically_relative(root);
    return !rel.empty() && *rel.begin()!=".." && !rel.has_root_path();
}
inline fs::path asset(const fs::path &root,const fs::path &dir,const string &file) {
    auto relative=fs::u8path(file);
    if (relative.has_root_path() || file.find(':')!=string::npos) return {};
    auto full=(dir/relative).lexically_normal();
    return inside(root,full)?full:fs::path{};
}
inline bool pose_field(SV name) {
    return name=="skeleton.pose_mask" || name=="skeleton.current_lod" || name=="skeleton.history_lod";
}
inline int range_limit(SV name) {
    if (name=="vs-t" || name=="ps-t" || name=="cs-t") return 128;
    if (name=="vb" || name=="vs-cb" || name=="ps-cb" || name=="cs-cb" || name=="cs-u") return 16;
    return 0;
}
inline int slot(SV n, SV prefix, int limit) {
    if (!n.starts_with(prefix)) return -1;
    int i=number(n.substr(prefix.size()));
    return i<limit ? i : -1;
}
uint16_t format_code(SV name);
SV format_name(uint16_t code);
} // namespace ef::script
