#include "shader.h"
#include <fstream>

namespace ef {
// Relative includes are resolved under the shader directory. No compiler
// process, system include directories or absolute filenames are used.
bool include_file(const std::filesystem::path &path,std::string &out,unsigned nesting) {
    if (nesting>12) return false;
    std::ifstream input(path);
    if (!input) return false;
    for (std::string line;std::getline(input,line);) {
        if (line.starts_with("\xef\xbb\xbf")) line.erase(0,3);
        auto at=line.find_first_not_of(" \t");
        if (at!=line.npos && line.compare(at,8,"#include")==0) {
            auto a=line.find('"',at+8);
            auto b=line.rfind('"');
            if (a==line.npos || b<=a) return false;
            auto relative=std::filesystem::u8path(line.substr(a+1,b-a-1));
            if (relative.has_root_path() || relative.native().find(L':')!=std::wstring::npos) return false;
            for (const auto &part:relative) if (part=="..") return false;
            if (!include_file(path.parent_path()/relative,out,nesting+1)) return false;
        } else out+=line+'\n';
        if (out.size()>8*1024*1024) return false;
    }
    return true;
}
} // namespace ef
