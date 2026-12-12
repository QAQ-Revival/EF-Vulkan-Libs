#include "rules.h"
#include <algorithm>
#include <charconv>
#include <cstring>
#include <fstream>
#include <nmmintrin.h>
#include <string>

namespace ef {
namespace fs = std::filesystem;
using std::string;
using std::string_view;
// DWORD-at-a-time reads of write-combined GPU apertures serialize PCIe
// transactions. Read aligned cache lines into ordinary RAM before hashing.
void copy_mapped(void *to,const void *from,size_t n) {
    auto *src=static_cast<const unsigned char *>(from);
    auto *dst=static_cast<unsigned char *>(to);
    const size_t head=std::min(n,(16-(uintptr_t(src)&15))&size_t(15));
    if (head) {std::memcpy(dst,src,head);src+=head;dst+=head;n-=head;}
    for (;n>=64;n-=64,src+=64,dst+=64) {
        auto *in=(__m128i *)src;
        __m128i a=_mm_stream_load_si128(in),b=_mm_stream_load_si128(in+1);
        __m128i c=_mm_stream_load_si128(in+2),d=_mm_stream_load_si128(in+3);
        auto *out=reinterpret_cast<__m128i *>(dst);
        _mm_storeu_si128(out,a); _mm_storeu_si128(out+1,b);
        _mm_storeu_si128(out+2,c); _mm_storeu_si128(out+3,d);
    }
    if (n) std::memcpy(dst,src,n);
}
std::array<unsigned char,64> region_sample(const unsigned char *data,size_t length) {
    std::array<unsigned char,64> result{};
    if (length<=result.size()) {
        if (length) copy_mapped(result.data(),data,length);
        return result;
    }
    // Sample the same four 16-byte intervals on every memory type.
    // Ordinary loads from write-combined mappings can serialize on PCIe.
    const bool aligned=(uintptr_t(data)&15)==0;
    for (size_t i=0;i<4;++i) {
        const auto pos=((length-16)*i/3)&~size_t(15);
        auto *dst=result.data()+i*16;
        if (aligned) {
            const auto v=_mm_stream_load_si128((__m128i *)(data+pos));
            _mm_storeu_si128(reinterpret_cast<__m128i *>(dst),v);
        } else std::memcpy(dst,data+pos,16);
    }
    return result;
}
u32 mapped_crc(const unsigned char *data,size_t length,u32 seed) {
    alignas(64) unsigned char local[16384];
    u32 hash=seed;
    while (length) {
        auto chunk=std::min(length,sizeof(local));
        copy_mapped(local,data,chunk);
        hash=crc32c(local,chunk,hash);
        data+=chunk; length-=chunk;
    }
    return hash;
}

u32 crc32c(const void *data, size_t length, u32 seed) {
    const auto *src = static_cast<const unsigned char *>(data);
    u32 crc = ~seed;
    while (length >= 8) {
        uint64_t value;
        std::memcpy(&value, src, sizeof(value));
        crc = static_cast<u32>(_mm_crc32_u64(crc, value));
        length -= 8;
        src += 8;
    }
    while (length--) crc = _mm_crc32_u8(crc, *src++);
    return ~crc;
}

const Rule *Program::match(u32 hash, u32 count, u32 first) const {
    auto found = by_hash.find(hash);
    if (found == by_hash.end()) return nullptr;
    const Rule *matched = nullptr;
    for (auto &rule : found->second) {
        if ((rule.count && *rule.count != count) || (rule.first && *rule.first != first)) continue;
        if (matched) return nullptr; // conflicting overrides
        matched = &rule;
    }
    return matched;
}

const Candidate *Program::pending_match(u32 hash, u32 count, u32 first) const {
    const auto it = pending.find(hash);
    if (it == pending.end()) return nullptr;
    const Candidate *candidate = nullptr;
    for (const auto &test : it->second) {
        if (test.count != count || (test.first && *test.first != first)) continue;
        if (test.callback) return &test;
        candidate = &test;
    }
    return candidate;
}

static string lower(string value) {
    for (auto &c : value) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return value;
}

static string trim(string_view text) {
    auto first = text.find_first_not_of(" \t\r");
    return first == string::npos ? string{} : string(text.substr(first, text.find_last_not_of(" \t\r") + 1 - first));
}

template<class T>
static bool parse(string_view str, T &out, int base = 10) {
    auto end = str.data() + str.size();
    auto result = std::from_chars(str.data(), end, out, base);
    return result.ec == std::errc{} && result.ptr == end;
}

struct Section {
    string name;
    std::unordered_map<string, string> values;
    bool valid = true;
    string get(const string &key) const {
        auto it = values.find(key);
        return it == values.end() ? string{} : it->second;
    }
};

static std::vector<Section> read(const fs::path &ini) {
    std::ifstream file(ini);
    string line;
    std::vector<Section> sections;
    while (std::getline(file, line)) {
        if (line.starts_with("\xef\xbb\xbf")) line.erase(0, 3);
        line = trim(string_view(line).substr(0, line.find(';')));
        if (line.empty()) continue;
        if (line.front() == '[' && line.back() == ']') {
            sections.push_back({lower(trim(string_view(line).substr(1, line.size() - 2)))});
        } else if (!sections.empty()) {
            auto &section = sections.back();
            const auto eq = line.find('=');
            if (eq == string::npos ||
                !section.values.emplace(lower(trim(line.substr(0, eq))), trim(line.substr(eq + 1))).second)
                section.valid = false;
        }
    }
    return sections;
}

static bool resolve(const fs::path &root, const std::vector<Section> &sections,
                    string name, u32 slot, Binding &out) {
    if (name.starts_with("ref ")) name = trim(name.substr(4));
    if (!name.starts_with("resource")) return false;
    const Section *resource = nullptr;
    for (auto &s : sections) if (s.name == name) {
        if (resource || !s.valid) return false;
        resource = &s;
    }
    if (!resource) return false;
    for (auto &[key, value] : resource->values)
        if (key != "filename" && key != "type" && key != "format" && key != "stride") return false;
    auto type = lower(resource->get("type"));
    if (!type.empty() && type != "buffer") return false;
    const auto path = fs::u8path(resource->get("filename"));
    if (path.empty() || path.has_root_path() || path.native().find(L':') != std::wstring::npos) return false;
    std::error_code ec;
    const auto file = fs::canonical(root / path, ec);
    if (ec || !fs::is_regular_file(file, ec)) return false;
    auto relative = file.lexically_relative(root);
    if (relative.empty() || *relative.begin() == "..") return false;
    out = {slot, file, 0};
    if (slot == Binding::index) {
        auto format = lower(resource->get("format"));
        if (format.starts_with("dxgi_format_")) format.erase(0, 12);
        out.stride = format == "r16_uint" ? 2 : format == "r32_uint" ? 4 : 0;
        return out.stride != 0;
    }
    return parse(resource->get("stride"), out.stride) && out.stride > 0;
}

static bool compile(const fs::path &dir, const std::vector<Section> &sections, const Section &s, Rule &r) {
    if (!s.valid || s.get("hash").size() != 8 || !parse(s.get("hash"), r.hash, 16)) return false;
    for (auto &[key, raw] : s.values) {
        string v = lower(raw);
        u32 n;
        if (key == "hash") continue;
        if (key == "match_index_count" && parse(v, n) && n) r.count = n;
        else if (key == "match_first_index" && parse(v, n)) r.first = n;
        else if (key == "handling" && v == "skip") r.skip = true;
        else if (key == "drawindexed") {
            const auto a = v.find(','), b = v.rfind(',');
            Draw d{};
            if (a == b || !parse(trim(v.substr(0, a)), d.count) || !d.count ||
                !parse(trim(v.substr(a + 1, b - a - 1)), d.first) || !parse(trim(v.substr(b + 1)), d.base)) return false;
            r.replacement = d;
        } else if (key == "ib" || (key.starts_with("vb") && parse(key.substr(2), n) && n < 16)) {
            Binding binding{};
            if (!resolve(dir, sections, v, key == "ib" ? Binding::index : n, binding)) return false;
            r.bindings.push_back(std::move(binding));
        } else return false;
    }
    if (r.bindings.empty()) return r.skip && !r.replacement;
    if (!r.skip || !r.replacement) return false;
    return std::any_of(r.bindings.begin(), r.bindings.end(), [](auto &b) { return b.slot == Binding::index; });
}

Program load(const fs::path &mods) {
    Program result;
    std::error_code ec;
    if (!fs::is_directory(mods, ec)) return result;
    for (fs::recursive_directory_iterator it(mods, fs::directory_options::skip_permission_denied), end; it != end; ++it) {
        auto path = it->path();
        const auto utf8 = path.filename().u8string();
        auto name = lower(string(utf8.begin(), utf8.end()));
        if (it->is_symlink() || name.starts_with("disabled") || name.starts_with(".")) {
            it.disable_recursion_pending();
            continue;
        }
        if (!it->is_regular_file() || (!name.ends_with(".ini") && !name.ends_with(".vkini"))) continue;
        auto sibling = path;
        if (name.ends_with(".ini") && fs::is_regular_file(sibling.replace_extension(".vkini"), ec)) continue;
        auto sections = read(path);
        auto dir = fs::canonical(path.parent_path());
        for (auto &s : sections) if (s.name.starts_with("textureoverride")) {
            Rule r;
            if (!compile(dir, sections, s, r)) {
                ++result.ignored;
                // Index only literal IB selectors. In particular, an unknown
                // texture section must not turn on hashing for every draw.
                u32 hash, count, first;
                if (s.get("hash").size() != 8 || !parse(s.get("hash"), hash, 16) ||
                    !parse(s.get("match_index_count"), count) || !count) continue;
                Candidate test{count, {}, s.values.contains("commandlist\\efmiv1\\callback_component_drawcustom")};
                if (s.values.contains("match_first_index")) {
                    if (!parse(s.get("match_first_index"), first)) continue;
                    test.first = first;
                }
                result.pending[hash].push_back(test);
                result.counts.insert(count);
                continue;
            }
            if (r.count) result.counts.insert(*r.count);
            else result.any_count = true;
            result.by_hash[r.hash].push_back(std::move(r));
        }
    }
    return result;
}
}
