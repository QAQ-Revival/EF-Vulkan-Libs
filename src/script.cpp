#include "script.h"
#include <algorithm>
#include <bit>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <map>
#include <sstream>
#include <set>
#include <utility>

namespace ef {
namespace fs = std::filesystem;
namespace {
using std::string;
using SV = std::string_view;
using Id = u32;
constexpr Id none = 0;
static string lower(string s) {
    for (auto &c:s) if (c >= 'A' && c <= 'Z') c+='a'-'A';
    return s;
}
static string utf(const fs::path &p) {
    auto u=p.u8string();
    return {u.begin(),u.end()};
}
static string trim(SV s) {
    const auto i=s.find_first_not_of(" \r\n\t");
    return i==SV::npos ? string{} : string(s.substr(i,s.find_last_not_of(" \r\n\t")-i+1));
}
static bool take(string &s,SV prefix) {
    if (!s.starts_with(prefix)) return false;
    s=trim(SV(s).substr(prefix.size()));
    return true;
}
static std::vector<string> split(SV s,char comma=',') {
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
static int number(SV s,int fallback=-1) {
    int n;
    auto r=std::from_chars(s.data(),s.data()+s.size(),n);
    return r.ec==std::errc{} && r.ptr==s.data()+s.size()?n:fallback;
}
struct Fault { string what; };
static int integer(float n) {
    if (!std::isfinite(n) || n < -2147483648.f || n >= 2147483648.f) throw Fault{"integer range"};
    return static_cast<int>(n);
}
static u32 positive(float n) {
    int i=integer(n); if (i<0) throw Fault{"negative range"}; return static_cast<u32>(i);
}
static constexpr SV kinds[]={"commandlist","customshader","resource","pool","filter"};
static string qualify(SV space, SV name) {
    if (name.empty()) return {};
    SV kind;
    if (name.front()=='$') kind="$";
    else for (auto k:kinds) if (name.starts_with(k)) {kind=k;break;}
    if (kind.empty() || name.substr(kind.size()).starts_with('\\')) return string(name);
    return string(kind)+"\\"+string(space)+"\\"+string(name.substr(kind.size()));
}
enum class Code : unsigned char {
    Num,Value,Index,Query,FloorDiv,Identity,Neg,Not,Inv,Add,Sub,Mul,Div,Rem,Pow,
    Eq,Ne,Identical,Different,Lt,Le,Gt,Ge,Or,And,Bor,Band,Bxor,Shl,Shr,Func
};
struct Expr {
    Code op{};
    Id a{},b{},c{};
    float value{};
};
enum class Op : unsigned char {
    Branch, Jump, Set, SetPool, Call, Alias, Bind, Clear, Skip, Draw, Instanced, Dispatch,
    Check, Wide, Invalid, Render, Store, Caller, AutoIndexed, AutoInstanced
};
struct Instruction {
    Op op;
    Id a{},b{},c{};
};
struct Address { Id name{}, index{}, offset{}, length{}; };
struct Transfer { Address to,from; bool copy{},description{},unlessNull{}; };
struct List {
    std::vector<Instruction> code;
    fs::path shader;
    fs::path vertex,pixel;
    u32 limit{},lastFrame{},executions{};
    bool custom{},core{},textLayout{},textDraw{};
};
struct Decl {
    fs::path path;
    string fmt,initial;
    uint16_t viewFormat{};
    Id array{},stride{},width{},height{},mips{},widthMultiplier{},heightMultiplier{};
    bool image{},structured{};
};
struct Pool {
    std::unordered_map<int,float> values;
    std::unordered_map<int,View> resources;
    enum Mode { Ring, Fifo, Spatial } mode=Ring;
    Id sizeExpr{},radiusExpr{},expireExpr{},initialExpr{},refreshExpr{},resetExpr{},allocateExpr{};
    float initial{};
    int capacity=-1,radius=1;
    u32 expiry=UINT32_MAX,checked{};
    bool refresh{},reset=true,allocate{};
    struct Entry { u32 key{},frame{};bool used{}; };
    std::vector<Entry> objects;
    size_t next{};
};
struct DrawRange {
    int first,base;
    bool operator==(const DrawRange &) const=default;
    bool matches(u32 index,int vertex) const {
        return (first<0 || u32(first)==index) && (base==INT_MIN || base==vertex);
    }
};
struct Trigger {
    Id command{}, post{};
    u32 count{};
    bool indexRule{};
    u32 format{};
    int first=-1, base=INT_MIN, priority{};
    bool accepts(u32 indices,u32 start,int vertex) const {
        return indexRule && (!count || count==indices) && DrawRange{first,base}.matches(start,vertex);
    }
    std::optional<float> filter;
};
struct MaterialRule {
    float filter{};
    std::array<int,3> sources{-1,-1,-1};
    int when=-1;
    Id before{},after{};
    bool shadow{};
};
struct Key {
    std::vector<string> chords;
    Id condition{},down{},up{};
    std::vector<std::pair<Id,std::vector<Id>>> options;
    std::vector<float> saved;
    bool hold{},pressed{},toggle{},on{};
};
struct Symbol {
    string name;
    float val{},persistBase{};
    Id alias{};
    View resource;
    bool assigned{},persist{};
    bool savedValue{},savedBinding{};
};
struct Section { string name; std::vector<string> lines; };
struct File { string ns; fs::path dir; std::vector<Section> sections; };
static File read_file(const fs::path &path, const fs::path &base) {
    File f{lower(utf(path.lexically_relative(base))),path.parent_path()};
    std::ifstream in(path);
    for (string line;std::getline(in,line);) {
        if (line.starts_with("\xef\xbb\xbf")) line.erase(0,3);
        auto comment=line.find(';');
        if (comment!=line.npos && line.find('"')<comment) {
            const auto end=line.find('"',line.find('"')+1);
            if (end!=line.npos && end>comment) comment=line.find(';',end+1);
        }
        line=trim(SV(line).substr(0,comment));
        if (line.empty()) continue;
        if (line.front()=='[' && line.back()==']') {
            f.sections.push_back({lower(trim(SV(line).substr(1,line.size()-2)))});
        } else if (!f.sections.empty()) f.sections.back().lines.emplace_back(std::move(line));
        else if (lower(trim(line.substr(0,line.find('='))))=="namespace") f.ns=lower(trim(line.substr(line.find('=')+1)));
    }
    return f;
}
struct Operator { SV token; int priority; Code code; };
constexpr Operator ops[]={
    {"||",1,Code::Or},{"&&",2,Code::And},{"===",6,Code::Identical},{"!==",6,Code::Different},
    {"==",6,Code::Eq},{"!=",6,Code::Ne},{"<=",7,Code::Le},{">=",7,Code::Ge},
    {"<<",8,Code::Shl},{">>",8,Code::Shr},{"**",11,Code::Pow},
    {"|",3,Code::Bor},{"^",4,Code::Bxor},{"&",5,Code::Band},
    {"<",7,Code::Lt},{">",7,Code::Gt},{"+",9,Code::Add},{"-",9,Code::Sub},
    {"*",10,Code::Mul},{"//",10,Code::FloorDiv},{"/",10,Code::Div},{"%",10,Code::Rem}
};
static int param_index(SV n) {
    if (n.empty() || n.size()>4) return -1;
    const auto k=SV("xyzw").find(n.front());
    int i=n.size()==1 ? 0 : number(n.substr(1));
    return k!=SV::npos && i>=0 && i<256 ? i*4+int(k) : -1;
}
}

struct Scripts::Impl {
    Statistics stats;
    fs::path root;
    std::unordered_map<string,Id> names;
    std::deque<Symbol> symbols{Symbol{}};
    std::vector<Expr> exprs{Expr{}};
    std::vector<Transfer> transfers;
    std::unordered_set<uint64_t> computeExtents;
    std::vector<std::array<Id,5>> args;
    std::unordered_map<Id,List> lists;
    std::vector<Id> constants,afterConstants,present,post;
    std::unordered_map<Id,Decl> declarations;
    std::unordered_map<Id,Pool> pools;
    std::unordered_map<u32,std::vector<Trigger>> triggers;
    std::unordered_map<u32,std::vector<DrawRange>> ranges;
    std::vector<DrawRange> anyCount;
    std::vector<Key> keys;
    std::map<string,size_t> failures;
    std::unordered_map<string,Id> locals;
    string space;
    Id compiling{};
    Frame frame;
    u32 frameNo=1,serial{},nextResource{};
    size_t budget{};
    const Input *input{};
    Output *out{};
    Slots slots;
    std::array<View,9> targets{};
    std::vector<OverlayItem> menu;
    std::vector<ShaderRule> patches;
    std::vector<MaterialRule> materials;
    const MaterialRule *material{};
    const List *drawing{};
    std::vector<std::array<View,128>> snapshots;
    Compute cs;
    InstanceWindow instance;
    Dispatch dispatch;
    int textureSlot=-1;
    float frameScale=1;
    std::map<string,float> saved;
    std::unordered_set<Id> changedValues;
    bool loadedValues{};
    // Commands can abort before their matching unbind and post commands.
    // Save the first value of each modified symbol for this draw only.
    struct SavedValue { Id id,alias; float value; bool dirty; };
    struct SavedBinding { Symbol *symbol; View view; bool assigned; };
    std::vector<SavedValue> savedValues;
    std::vector<SavedBinding> savedBindings;
    struct ImageCopy {
        std::shared_ptr<Data> source,target;
        bool missing{};
    };
    std::vector<ImageCopy> imageCopies;
    // If a single, newly allocated image cannot be populated because
    // its game source disappeared, keep the geometry and the original
    // material. Do not commit a script's "already processed" marker.
    bool omit_unavailable_texture() {
        if (!out || imageCopies.empty()) return false;
        const Data *output=nullptr;
        for (auto &v:cs.uav) if (v.data) {
            if (output && output!=v.data.get()) return false;
            output=v.data.get();
        }
        for (auto &copy:imageCopies) {
            if (copy.target.get()!=output || copy.missing || copy.source->gamePixels(nullptr)) continue;
            if (std::none_of(cs.inputs.begin(),cs.inputs.end(),[&](const auto &v){return v.data==copy.source;})) continue;
            copy.missing=true;
            out->missingTexture=true;
            ++stats.missingTextures;
            return true;
        }
        return false;
    }
    std::array<float,1024> savedParams;
    bool paramsSaved{};
    void remember_value(Id id) {
        auto &s=symbols[id];
        if (!out || s.savedValue) return;
        savedValues.push_back({id,s.alias,s.val,s.persist && changedValues.contains(id)});
        s.savedValue=true;
    }
    void finish_draw(bool failed) {
        for (const auto &previous:savedValues) {
            auto &s=symbols[previous.id];
            s.savedValue=false;
            if (failed) {
                s.val=previous.value;
                s.alias=previous.alias;
                if (s.persist && !previous.dirty) changedValues.erase(previous.id);
            }
        }
        for (auto &previous:savedBindings) {
            auto &s=*previous.symbol;
            s.savedBinding=false;
            if (failed) {
                s.resource=std::move(previous.view);
                s.assigned=previous.assigned;
            }
        }
        if (failed) {
            if (paramsSaved) cs.params=savedParams;
            cs.inputs={};cs.uav={};cs.cb={};
            slots={};targets={};snapshots.clear();
            textureSlot=-1;material=nullptr;
        }
        paramsSaved=false;
        imageCopies.clear();
        savedValues.clear();
        savedBindings.clear();
        input=nullptr;out=nullptr;
    }
    Id intern(string n) {
        auto [it,added]=names.try_emplace(n,Id(symbols.size()));
        if (added) symbols.push_back({std::move(n)});
        return it->second;
    }
    Id resolve(const string &n) {
        if (n.empty() || n=="null") return none;
        if (auto it=locals.find(n);it!=locals.end()) return it->second;
        return intern(qualify(space,n));
    }
    Id target(Id id) const {
        for (int n=0;n<24 && id;++n) {
            if (!symbols[id].alias) return id;
            id=symbols[id].alias;
        }
        if (id) throw Fault{"reference cycle"};
        return id;
    }
    Id expr(Expr e) { exprs.push_back(e); return Id(exprs.size()-1); }
    struct Parser {
        Impl &vm;
        SV s;
        unsigned depth{};
        void ws() { while(!s.empty() && (s[0]==' ' || s[0]=='\t')) s.remove_prefix(1); }
        bool eat(SV text) {
            ws();
            if (!s.starts_with(text)) return false;
            s.remove_prefix(text.size());
            return true;
        }
        string name() {
            ws();
            size_t len=0;
            while (len<s.size()) {
                char c=s[len];
                if (c=='-' && len==2 && !s.substr(2).starts_with("->") &&
                    (s.starts_with("vs-") || s.starts_with("ps-") || s.starts_with("cs-") || s.starts_with("gs-"))) { ++len; continue; }
                if (SV(" \t!+-*/%<>|&^=,()[]~").find(c)!=SV::npos) break;
                ++len;
            }
            if (!len) throw Fault{"expected identifier"};
            string token(s.substr(0,len)); s.remove_prefix(len);
            return token;
        }
        Id primary() {
            if (eat("(")) {
                auto v=parse(); if (!eat(")")) throw Fault{"parentheses"}; return v;
            }
            if (eat("-")) return vm.expr({Code::Neg,parse(12)});
            if (eat("+")) return parse(12);
            if (eat("!")) return vm.expr({Code::Not,parse(12)});
            if (eat("~")) return vm.expr({Code::Inv,parse(12)});
            if (!s.empty() && ((s.front()>='0' && s.front()<='9') || s.front()=='.')) {
                float value{};
                if (s.starts_with("0x") || s.starts_with("0b")) {
                    int radix=s[1]=='x'?16:2; s.remove_prefix(2);
                    u32 bits;
                    auto r=std::from_chars(s.data(),s.data()+s.size(),bits,radix);
                    if (r.ec!=std::errc{}) throw Fault{"number"};
                    value=float(bits); s.remove_prefix(r.ptr-s.data());
                } else {
                    auto r=std::from_chars(s.data(),s.data()+s.size(),value);
                    if (r.ec!=std::errc{}) throw Fault{"float"};
                    s.remove_prefix(r.ptr-s.data());
                    if (s.starts_with('f')) s.remove_prefix(1);
                }
                return vm.expr({Code::Num,0,0,0,value});
            }
            bool exists=eat("@");
            string n=name();
            Id index=0;
            if (eat("[")) {
                index=parse();
                if (!eat("]")) throw Fault{"index"};
                if (n.starts_with("$pool")) n.erase(0,1);
                else if (n.starts_with("$\\") && n.find_last_of('\\')!=string::npos) {
                    n.erase(0,1);
                    auto last=n.find_last_of('\\');
                    if (n.substr(last+1).starts_with("pool")) n.erase(last+1,4);
                    n="pool"+n;
                }
            }
            const Id id=vm.resolve(n);
            if (exists) return vm.expr({Code::Identity,id,index});
            const bool property=eat("->");
            const auto method=property?vm.intern(name()):id;
            if (property || s.starts_with('(')) {
                std::array<Id,5> a{};
                if (eat("(") && !eat(")")) {
                    size_t i=0;
                    do {
                        if (i==a.size()) throw Fault{"too many arguments"};
                        a[i++]=parse();
                    } while (eat(","));
                    if (!eat(")")) throw Fault{"arguments"};
                }
                vm.args.push_back(a);
                return vm.expr({property?Code::Query:Code::Func,id,method,Id(vm.args.size()-1),float(index)});
            }
            return vm.expr({index?Code::Index:Code::Value,id,index});
        }
        Id parse(int priority=1) {
            if (++depth>64) throw Fault{"expression depth"};
            auto left=primary();
            while(true) {
                ws();
                const Operator *op=nullptr;
                for (auto &candidate:ops) if (s.starts_with(candidate.token)) {op=&candidate;break;}
                if (!op || op->priority<priority) break;
                s.remove_prefix(op->token.size());
                auto right=parse(op->priority+(op->code==Code::Pow?0:1));
                left=vm.expr({op->code,left,right});
            }
            --depth;
            return left;
        }
    };
    Id expression(SV text) {
        if (text.empty()) return none;
        Parser p{*this,text};
        auto id=p.parse(); p.ws();
        if (!p.s.empty()) throw Fault{"expression suffix"};
        return id;
    }
    Address address(string text) {
        Address a;
        if (auto pos=text.find("->region(");pos!=string::npos && text.back()==')') {
            auto v=split(SV(text).substr(pos+9,text.size()-pos-10));
            if (v.size()!=2) throw Fault{"region"};
            a.offset=expression(v[0]); a.length=expression(v[1]); text.resize(pos);
        }
        if (auto pos=text.find('[');pos!=string::npos && text.back()==']') {
            a.index=expression(SV(text).substr(pos+1,text.size()-pos-2));
            text.resize(pos);
            if (text.starts_with("$pool")) text.erase(0,1);
            else if (text.starts_with("$\\")) {
                auto k=text.find_last_of('\\');
                if (text.substr(k+1).starts_with("pool")) text.erase(k+1,4);
                text="pool"+text.substr(1);
            }
        }
        a.name=resolve(text);
        return a;
    }
    Id arguments(SV text) {
        auto parts=split(text);
        if (parts.size()>5) throw Fault{"argument count"};
        std::array<Id,5> a{};
        for (size_t i=0;i<parts.size();++i) a[i]=expression(parts[i]);
        args.push_back(a);
        return Id(args.size()-1);
    }
    void compile(Id id,const Section &section,const fs::path &dir,bool after=false);
    void load_file(const File &file);
    void load(const fs::path &mods);
    void find_compute_inputs();
    void run(Id id, unsigned depth=0);
    void present_frame(const Frame &f);
    float eval(Id id);
    float read(Id id);
    float query(const Expr &e);
    void set(Id id,float value);
    Id indexed_slot(Id id,Id index);
    View &view(Id id,Id index=0,bool assign=false);
    View source(const Address &a);
    int pool_index(Id id,float key,bool assign=false);
    void init_view(Id id);
    void texture_desc(Data &data,const Decl &decl);
    void emit(const Instruction &cmd);
    void capture(Packet &packet);
    void draw_text(u32 count,u32 start);
    void check_texture(int i,unsigned depth);
    void record_fault(const string &reason) {
        ++stats.errors;
        if (failures.size()<512 || failures.contains(reason)) ++failures[reason];
        if (out) { out->failed=true; if (out->reason.empty()) out->reason=reason; }
    }
};

namespace {
static std::pair<string,string> pair_of(SV line) {
    auto eq=line.find('=');
    return {lower(trim(line.substr(0,eq))),eq==SV::npos ? string{} : trim(line.substr(eq+1))};
}
static bool command_section(SV name) {
    return name.starts_with("commandlist") || name.starts_with("customshader") ||
        name=="present" || name=="constants" || name.starts_with("textureoverride");
}
static bool implicit_copy(SV dst,SV src) {
    // Unqualified assignments follow the same ownership rules as the
    // D3D command lists: fetch into private storage, bind it by reference.
    if (src.empty() || src=="null") return false;
    if (dst.starts_with("resource") || dst.starts_with("pool")) return true;
    if (src.starts_with("resource") || dst=="o0" || dst=="o1") return false;
    auto category=[](SV name) {
        if (name.starts_with("vb")) return SV("vb");
        if (name.size()>3 && name[2]=='-') {
            if (name.substr(3).starts_with("cb")) return SV("cb");
            if (name[3]=='t') return SV("srv");
            if (name[3]=='u') return SV("uav");
        }
        return name;
    };
    const auto type=category(dst);
    if (type=="srv" && (src=="iniparams" || src=="cursor_mask" || src=="cursor_color")) return false;
    return type!=category(src);
}
static uint16_t format_code(SV name) {
    static const std::map<SV,uint16_t> formats={
        {"r32g32b32a32_float",2},{"r32g32b32a32_uint",3},{"r32g32b32_float",6},
        {"r16g16b16a16_float",10},{"r16g16b16a16_unorm",11},{"r16g16b16a16_uint",12},
        {"r32g32_float",16},{"r32g32_uint",17},
        {"r10g10b10a2_unorm",24},{"r11g11b10_float",26},{"r8g8b8a8_typeless",27},
        {"r8g8b8a8_unorm",28},{"r8g8b8a8_unorm_srgb",29},{"r32_float",41},{"r32_uint",42},
        {"r32_sint",43},{"d24_unorm_s8_uint",45},{"r8g8_unorm",49},{"d32_float",40},
        {"r16_float",54},{"d16_unorm",55},{"r16_unorm",56},{"r16_uint",57},
        {"r8_unorm",61},{"r8_uint",62},{"r8_sint",64},{"bc1_unorm",71},{"bc1_unorm_srgb",72},
        {"bc2_unorm",74},{"bc2_unorm_srgb",75},{"bc3_unorm",77},{"bc3_unorm_srgb",78},
        {"bc4_unorm",80},{"bc4_snorm",81},{"bc5_unorm",83},{"bc5_snorm",84},
        {"b8g8r8a8_unorm",87},{"b8g8r8a8_unorm_srgb",91},{"bc6h_uf16",95},{"bc6h_sf16",96},
        {"bc7_unorm",98},{"bc7_unorm_srgb",99}
    };
    const auto found=formats.find(name);
    return found==formats.end()?0:found->second;
}
static bool inside(const fs::path &root, const fs::path &p) {
    auto rel=p.lexically_relative(root);
    return !rel.empty() && *rel.begin()!=".." && !rel.has_root_path();
}
static fs::path asset(const fs::path &root,const fs::path &dir,const string &file) {
    auto relative=fs::u8path(file);
    if (relative.has_root_path() || file.find(':')!=string::npos) return {};
    auto full=(dir/relative).lexically_normal();
    return inside(root,full)?full:fs::path{};
}
}

void Scripts::Impl::compile(Id id,const Section &section,const fs::path &dir,bool after) {
    auto &list=lists[id];
    auto &code=list.code;
    const auto first=code.size();
    list.custom=section.name.starts_with("customshader");
    if (!after || !list.custom) locals.clear();
    compiling=id;
    struct Block { size_t test; std::vector<size_t> ends; };
    std::vector<Block> blocks;
    auto bad=[&](string why) {
        ++stats.invalid;
        ++failures["syntax "+why];
        code.push_back({Op::Invalid,intern(why)});
    };
    for (const auto &raw:section.lines) {
        string line=lower(raw);
        const bool postLine=take(line,"post ");
        take(line,"pre ");
        if (postLine!=after && !line.starts_with("if ") && !line.starts_with("elif ") &&
            !line.starts_with("else") && line!="endif") continue;
        try {
            if (take(line,"if ")) {
                blocks.push_back({code.size(),{}});
                auto condition=expression(line);
                code.push_back({Op::Branch,condition});
                continue;
            }
            if (line=="else" || line.starts_with("else if ") || line.starts_with("elif ")) {
                if (blocks.empty()) throw Fault{"unpaired else"};
                auto &b=blocks.back();
                if (b.test>=code.size()) throw Fault{"invalid branch"};
                b.ends.push_back(code.size());
                code.push_back({Op::Jump});
                code[b.test].b=Id(code.size());
                if (line=="else") b.test=SIZE_MAX;
                else {
                    if (!take(line,"else if ")) take(line,"elif ");
                    b.test=code.size();
                    code.push_back({Op::Branch,expression(line)});
                }
                continue;
            }
            if (line=="endif") {
                if (blocks.empty()) throw Fault{"unpaired endif"};
                auto &b=blocks.back();
                if (b.test<code.size()) code[b.test].b=Id(code.size());
                for (auto pos:b.ends) code[pos].a=Id(code.size());
                blocks.pop_back();
                continue;
            }
            auto [key,value]=pair_of(line);
            if (key=="hash" || key.starts_with("match_") || key=="filter_index" ||
                key=="allow_duplicate_hash" || key=="priority" || key=="condition") continue;
            if (key=="run") {
                code.push_back({Op::Call,resolve(value)});
            } else if (key=="handling" && value=="skip") code.push_back({Op::Skip});
            else if (key=="draw" && value=="from_caller") code.push_back({Op::Caller});
            else if (key=="drawindexed" || key=="drawindexedinstanced" || key=="dispatch") {
                const auto op=key=="dispatch"?Op::Dispatch:key=="drawindexed"?Op::Draw:Op::Instanced;
                if (value=="auto" && op!=Op::Dispatch) {
                    code.push_back({op==Op::Instanced?Op::AutoInstanced:Op::AutoIndexed});
                } else {
                    if (value=="from_caller" && op!=Op::Dispatch)
                        value=op==Op::Instanced?"index_count,instance_count,first_index,first_vertex,first_instance":
                            "index_count,first_index,first_vertex";
                    code.push_back({op,arguments(value)});
                }
            } else if (key=="checktextureoverride") {
                auto a=address(value);
                code.push_back({Op::Check,a.name,a.index});
            } else if (key=="store") {
                auto p=split(value);
                if (p.size()!=3) throw Fault{"store"};
                code.push_back({Op::Store,resolve(p[0]),resolve(p[1]),expression(p[2])});
            } else if (key=="clear") {
                auto a=address(split(value,' ')[0]);
                code.push_back({Op::Clear,a.name,a.index});
            } else if (key.starts_with("commandlist") || (key.starts_with("pool") && key.find('[')==string::npos)) {
                if (!take(value,"ref ")) take(value,"reference ");
                code.push_back({Op::Alias,resolve(key),resolve(value)});
            } else if (key.starts_with("vb") && key.find("->elementformat(")!=string::npos) {
                if (key.starts_with("vb2->elementformat(blendindices") && value.ends_with("r16g16b16a16_uint"))
                    code.push_back({Op::Wide});
                else bad("element format");
            } else if (key=="max_executions_per_frame" && list.custom) {
                const int count=number(value);
                if (count<0) throw Fault{"invalid shader execution limit"};
                list.limit=u32(count);
            } else if (key=="cs") {
                if (value=="null") continue;
                auto file=pair_of(raw).second;
                list.shader=asset(root,dir,file);
                list.core=inside(root/"Core"/"EFMI"/"Shaders",list.shader);
                list.textLayout=list.core && lower(utf(list.shader.filename()))=="textprinter.hlsl";
            } else if (key=="gs" && value!="null" && list.custom) {
                auto shader=asset(root,dir,pair_of(raw).second);
                list.textDraw=inside(root/"Core"/"EFMI"/"Shaders",shader) && lower(utf(shader.filename()))=="textprinter.hlsl";
            } else if ((key=="vs" || key=="ps") && value!="null" && list.custom) {
                auto &shader=key=="vs"?list.vertex:list.pixel;
                shader=asset(root,dir,pair_of(raw).second);
            } else if (key=="draw" || key=="drawinstanced") {
                code.push_back({Op::Render,arguments(value)});
            } else if (key.starts_with('$') || key.starts_with("local ") || key.starts_with("global ") ||
                       key.starts_with("persist ") || param_index(key)>=0) {
                const bool local=take(key,"local ");
                take(key,"global ");
                bool keep=take(key,"persist ");
                take(key,"locked ");
                if (local) locals[key]=intern("#"+std::to_string(id)+key);
                auto dst=address(key);
                if (keep) symbols[dst.name].persist=true;
                code.push_back({dst.index?Op::SetPool:Op::Set,dst.name,expression(value),dst.index});
            } else if (key.starts_with("resource") || key.starts_with("pool") || key.starts_with("vb") ||
                       key=="ib" || key=="this" || key.starts_with("ps-") || key.starts_with("vs-") ||
                       key.starts_with("cs-") || key.starts_with("gs-t") || key.starts_with("o[") || key=="o0" || key=="o1" || key=="od") {
                bool unlessNull=take(value,"unless_null ");
                bool copy=take(value,"copy ");
                const bool description=take(value,"copy_desc ");
                const bool reference=take(value,"ref ") || take(value,"reference ");
                unlessNull=take(value,"unless_null ") || unlessNull;
                if (value.ends_with(" unless_null")) {value.resize(value.size()-12);unlessNull=true;}
                if (!copy && !description && !reference) copy=implicit_copy(key,value);
                auto dst=address(key), src=address(value);
                transfers.push_back({dst,src,copy,description,unlessNull});
                code.push_back({Op::Bind,Id(transfers.size()-1)});
            } else if (list.custom && (key=="vs" || key=="ps" || key=="hs" || key=="ds" || key=="gs" ||
                key=="cull" || key=="blend" || key=="topology" || key=="depth_enable" || key=="sampler" ||
                key=="scissor_enable" || key=="blend_factor" || key=="alpha" ||
                key=="stencil_enable" || key=="depth_write_mask" || key=="depth_clip_enable" || key=="depth_func" ||
                key=="front" || key=="back" || key=="mask[0]" || key=="alpha_to_coverage" ||
                key.starts_with("blend_factor[") || key=="stencil_write_mask" || key=="depth_stencil_state_merge"))
                continue;
            else if (!key.empty()) bad("unsupported "+key.substr(0,50));
        } catch (const Fault &e) {
            if (!blocks.empty() && blocks.back().test==code.size()) {
                code.push_back({Op::Branch,0});
                code.back().c=intern(e.what);
            } else bad(e.what+" in "+line.substr(0,80));
        }
    }
    if (!blocks.empty()) { code.resize(first); bad("unterminated condition"); }
    stats.actions+=code.size()-first;
}

void Scripts::Impl::load_file(const File &f) {
    ++stats.files;
    space=f.ns;
    for(const auto &group:f.sections) {
        if (!group.name.starts_with("shaderregex") || group.name.find('.')!=string::npos) continue;
        ShaderRule rule;
        rule.name=group.name;
        Section actions{group.name};
        float filter=0;
        bool fragment=false;
        string routing;
        for (const auto &line:group.lines) {
            auto [k,v]=pair_of(line);
            if (k=="shader_model") fragment=lower(v).find("ps_")!=string::npos;
            else if (k=="temps") rule.temporaries=v;
            else if (k=="filter_index") filter=std::strtof(v.c_str(),nullptr);
            else if (k=="vk_material_textures") routing=lower(v);
            else actions.lines.push_back(line);
        }
        if (!fragment) continue;
        if (!routing.empty() && filter) {
            std::istringstream tokens(routing);
            string kind;
            tokens>>kind;
            MaterialRule m;
            m.filter=filter;m.shadow=kind=="shadow";
            for (string item;tokens>>item;) {
                auto [role,value]=pair_of(item);
                if (role=="when") {m.when=param_index(value);continue;}
                if (!value.starts_with("t")) continue;
                const auto index=number(SV(value).substr(1));
                if (index<0 || index>=128) continue;
                if (role=="diffuse") m.sources[0]=index;
                else if (role=="lightmap") m.sources[1]=index;
                else if (role=="normalmap") m.sources[2]=index;
            }
            if ((m.shadow || kind=="main") && m.when>=0 && m.sources[0]>=0) {
                m.before=intern("#before"+space+group.name);
                m.after=intern("#after"+space+group.name);
                compile(m.before,actions,f.dir);compile(m.after,actions,f.dir,true);
                materials.push_back(m);
            }
        }
        std::map<string,ShaderRule::Step> sections;
        for(const auto &sub:f.sections) {
            if (!sub.name.starts_with(group.name+".")) continue;
            string content;
            for(auto &line:sub.lines) content+=line;
            auto key=sub.name.substr(group.name.size()+1);
            if (key=="pattern") rule.pattern=std::move(content);
            else if (key=="insertdeclarations") rule.declarations=std::move(content);
            else if (key.starts_with("spirvpattern")) {
                if (key.ends_with(".replace")) sections[key.substr(0,key.size()-8)].replace=std::move(content);
                else sections[key].search=std::move(content);
            }
        }
        for(auto &[k,step]:sections) if (!step.search.empty()) rule.steps.emplace_back(std::move(step));
        if (!rule.steps.empty()) patches.emplace_back(std::move(rule));
    }
    for (auto &s:f.sections) {
        ++stats.sections;
        locals.clear();
        if (s.name.starts_with("resource")) {
            auto &d=declarations[resolve(s.name)];
            for (auto &line:s.lines) {
                auto [k,raw]=pair_of(line);
                auto v=lower(raw);
                try {
                    if (k=="filename") d.path=asset(root,f.dir,raw);
                    else if (k=="format") {take(v,"dxgi_format_");d.fmt=v;d.viewFormat=format_code(v);}
                    else if (k=="type") {
                        d.image=v.find("texture")!=string::npos;
                        d.structured=v.find("structured")!=string::npos;
                    }
                    else if (k=="data") d.initial=raw;
                    else if (k=="array") d.array=expression(v);
                    else if (k=="stride") d.stride=expression(v);
                    else if (k=="width") d.width=expression(v);
                    else if (k=="height") d.height=expression(v);
                    else if (k=="mips") d.mips=expression(v);
                    else if (k=="width_multiply") d.widthMultiplier=expression(v);
                    else if (k=="height_multiply") d.heightMultiplier=expression(v);
                } catch (const Fault &) { ++stats.invalid; }
            }
            continue;
        }
        if (s.name.starts_with("pool")) {
            const auto id=resolve(s.name);
            auto &p=pools[id];
            for (auto &line:s.lines) {
                auto [k,v]=pair_of(lower(line));
                if (k=="pool_index_type") p.mode=v=="spatial"?Pool::Spatial:v=="fifo"?Pool::Fifo:Pool::Ring;
                else if (k=="pool_size") p.sizeExpr=expression(v);
                else if (k=="pool_spatial_radius") p.radiusExpr=expression(v);
                else if (k=="pool_expiration_timeout_frames") p.expireExpr=expression(v);
                else if (k=="pool_expiration_refresh_on_read") p.refreshExpr=expression(v);
                else if (k=="pool_expiration_reset_elements") p.resetExpr=expression(v);
                else if (k=="pool_allocate_slot_on_missing") p.allocateExpr=expression(v);
                else if (k=="pool_variable_default_value") p.initialExpr=expression(v);
                else if (k=="format") {take(v,"dxgi_format_");declarations[id].fmt=v;}
                else if (k=="array") declarations[id].array=expression(v);
            }
            continue;
        }
        const auto key=intern("#section"+std::to_string(stats.sections));
        if (s.name.starts_with("key")) {
            Key binding;
            Section cmd{"key"},up{"key"};
            for (auto &raw:s.lines) {
                auto [k,v]=pair_of(lower(raw));
                try {
                    if (k=="key" || k=="back") binding.chords.push_back(v);
                    else if (k=="condition") binding.condition=expression(v);
                    else if (k=="type") { binding.hold=v=="hold"; binding.toggle=v=="toggle"; }
                    else if (k.starts_with('$')) {
                        auto &values=binding.options.emplace_back(resolve(k),std::vector<Id>{}).second;
                        for (auto &token:split(v)) values.push_back(expression(token));
                    } else if (k=="run") cmd.lines.push_back(raw);
                    else if (k=="post run") up.lines.push_back(raw.substr(5));
                } catch(const Fault &) { binding.chords.clear(); break; }
            }
            if (binding.chords.empty()) continue;
            binding.down=key; binding.up=intern("#keyup"+std::to_string(stats.sections));
            compile(binding.down,cmd,f.dir); compile(binding.up,up,f.dir);
            keys.push_back(std::move(binding)); ++stats.keys;
            continue;
        }
        if (!command_section(s.name)) continue;
        if (s.name=="present" || s.name=="constants") {
            compile(key,s,f.dir);
            (s.name=="constants"?constants:present).push_back(key);
            if (std::any_of(s.lines.begin(),s.lines.end(),[](const auto &l){return lower(l).starts_with("post ");})) {
                auto id=intern("#post"+std::to_string(stats.sections));
                compile(id,s,f.dir,true);
                (s.name=="constants"?afterConstants:post).push_back(id);
            }
        } else if (s.name.starts_with("textureoverride")) {
            u32 hash=0;
            Trigger t{key};
            for (auto &l:s.lines) {
                auto [k,v]=pair_of(lower(l));
                if (k=="hash") {
                    if (v.size()!=8 || std::from_chars(v.data(),v.data()+v.size(),hash,16).ptr!=v.data()+v.size()) hash=0;
                } else if (k=="match_index_count") t.count=u32(std::max(0,number(v,0)));
                else if (k=="match_first_index") t.first=number(v);
                else if (k=="match_first_vertex") t.base=number(v,INT_MIN);
                else if (k=="match_priority") t.priority=number(v,0);
                else if (k=="match_format") {
                    take(v,"dxgi_format_");
                    t.format=format_code(v);
                }
                else if (k=="filter_index") t.filter=std::strtof(v.c_str(),nullptr);
                else if (k=="handling" && v=="skip") t.indexRule=true;
                else if (k=="commandlist\\efmiv1\\callback_component_drawcustom") ++stats.callbacks;
            }
            if (!hash && (!t.format || !t.filter)) continue;
            ++stats.overrides;
            if (t.count) { ++stats.selectors; t.indexRule=true; }
            if (t.indexRule) {
                auto &options=t.count?ranges[t.count]:anyCount;
                const DrawRange range{t.first,t.base};
                if (std::find(options.begin(),options.end(),range)==options.end()) options.push_back(range);
            }
            compile(key,s,f.dir);
            if (std::any_of(s.lines.begin(),s.lines.end(),[](const auto &l){return lower(l).starts_with("post ");})) {
                t.post=intern("#drawpost"+std::to_string(stats.sections));
                compile(t.post,s,f.dir,true);
            }
            triggers[hash].push_back(t);
        } else {
            const auto id=resolve(s.name);
            compile(id,s,f.dir);
            if (s.name.starts_with("customshader")) {
                ++stats.shaders;
                // Both phases run inside this invocation. Appending the
                // post phase keeps the shader, local values and nested calls
                // in scope until all explicit restores have completed.
                if (std::any_of(s.lines.begin(),s.lines.end(),[](const auto &l){return lower(l).starts_with("post ");}))
                    compile(id,s,f.dir,true);
            }
        }
    }
}

// A source that flows from a game SRV through named aliases to a compute
// input can outlive its staging buffer. A copy_desc destination supplies
// an extent hint for retaining uploads. It never selects the source image.
void Scripts::Impl::find_compute_inputs() {
    std::unordered_set<Id> compute,game;
    std::unordered_map<Id,std::vector<Id>> aliases;
    std::vector<Id> queue;
    for (auto &t:transfers) {
        if (t.description || !t.from.name) continue;
        auto &dst=symbols[t.to.name].name;
        auto &src=symbols[t.from.name].name;
        if (dst.starts_with("cs-t")) compute.insert(t.from.name);
        if (!dst.starts_with("resource") && !dst.starts_with("pool")) continue;
        if (src.starts_with("ps-t") || src.starts_with("vs-t") || src=="this") {
            if (game.insert(t.to.name).second) queue.push_back(t.to.name);
        } else if (src.starts_with("resource") || src.starts_with("pool")) {
            aliases[t.from.name].push_back(t.to.name);
        }
    }
    for (size_t i=0;i<queue.size();++i) {
        auto it=aliases.find(queue[i]);
        if (it==aliases.end()) continue;
        for (auto id:it->second) if (game.insert(id).second) queue.push_back(id);
    }
    auto literal=[&](Id id) {
        auto &e=exprs[id];
        return e.op==Code::Num && e.value>=1 && e.value<=16384?u32(e.value):0u;
    };
    for (const auto &t:transfers) {
        if (!t.description || !game.contains(t.from.name) || !compute.contains(t.from.name)) continue;
        auto it=declarations.find(t.to.name);
        if (it==declarations.end() || !it->second.image) continue;
        const auto width=literal(it->second.width),height=literal(it->second.height);
        if (width && height) computeExtents.insert((uint64_t(width)<<32)|height);
    }
}

void Scripts::Impl::load(const fs::path &mods) {
    root=fs::absolute(mods).parent_path();
    std::vector<fs::path> files;
    for (auto dir:{root/"Core"/"EFMI",fs::absolute(mods)}) {
        std::error_code ec;
        if (!fs::is_directory(dir,ec)) continue;
        const auto first=files.size();
        for (fs::recursive_directory_iterator it(dir,fs::directory_options::skip_permission_denied),end;it!=end;++it) {
            auto path=it->path();
            auto name=lower(utf(path.filename()));
            if (it->is_symlink() || name.starts_with("disabled") || name.starts_with(".")) {
                it.disable_recursion_pending(); continue;
            }
            if (!it->is_regular_file() || (!name.ends_with(".ini") && !name.ends_with(".vkini"))) continue;
            auto sibling=path;
            if (name.ends_with(".ini") && fs::is_regular_file(sibling.replace_extension(".vkini"),ec)) continue;
            files.push_back(path);
        }
        std::sort(files.begin()+first,files.end());
    }
    // Explicit includes are relative to the referring file. Follow the
    // active bridge list rather than scanning state for disabled Mods.
    std::set<std::wstring> loaded;
    auto include=[&](auto &&self,fs::path path,unsigned depth)->void {
        if (depth>48 || !inside(root,path)) return;
        std::error_code ec;
        if (!fs::is_regular_file(path,ec)) return;
        auto key=path.native();
        std::transform(key.begin(),key.end(),key.begin(),::towlower);
        if (!loaded.insert(key).second) return;
        auto file=read_file(path,root);
        for (const auto &section:file.sections) {
            if (!section.name.starts_with("include")) continue;
            for (const auto &line:section.lines) {
                auto [k,value]=pair_of(line);
                if (k!="include") continue;
                auto child=asset(root,file.dir,value);
                if (child.empty()) continue;
                auto sibling=child;
                if (lower(utf(child.extension()))==".ini" && fs::is_regular_file(sibling.replace_extension(".vkini"),ec))
                    child=std::move(sibling);
                self(self,std::move(child),depth+1);
            }
        }
        if (depth || path.filename()!="d3dx.ini") load_file(file);
    };
    include(include,root/"d3dx.ini",0);
    for (auto &path:files) include(include,path,0);
    find_compute_inputs();
    for (auto &[hash,v]:triggers)
        std::stable_sort(v.begin(),v.end(),[](auto &a,auto &b){return a.priority<b.priority;});
    locals.clear();
    for (auto id:constants) {
        budget=500000;
        try { run(id); } catch (const Fault &e) {record_fault(e.what);}
    }
    for(auto file:{root/"d3dx_user.ini",root/"ef-vulkan-user.ini"}) {
        const bool native=file.filename()=="ef-vulkan-user.ini";
        if (native) for(auto &s:symbols) if (s.persist) s.persistBase=s.val;
        std::ifstream f(file);
        for (string line;std::getline(f,line);) {
            auto [k,v]=pair_of(line);
            auto it=names.find(k);
            const bool active=it!=names.end() && symbols[it->second].persist;
            if (!active && (!native || !k.starts_with('$'))) continue;
            float num;
            if (std::from_chars(v.data(),v.data()+v.size(),num).ec!=std::errc{} || !std::isfinite(num)) continue;
            if (native) saved[k]=num;
            if (active) symbols[it->second].val=num;
        }
    }
    for (auto id:afterConstants) {
        budget=500000;
        try {run(id);} catch (const Fault &e) {record_fault(e.what);}
    }
    loadedValues=true;
}

namespace {
int slot(SV n, SV prefix, int limit) {
    if (!n.starts_with(prefix)) return -1;
    int i=number(n.substr(prefix.size()));
    return i<limit ? i : -1;
}
u32 format_width(SV f) {
    auto suffix=f.find('_');
    if (suffix==SV::npos) return 0;
    unsigned bits=0;
    for (unsigned i=0;i<suffix;) {
        if (SV("rgba").find(f[i++])==SV::npos) return 0;
        unsigned n=0;
        while(i<suffix && f[i]>='0' && f[i]<='9') n=n*10+f[i++]-'0';
        bits+=n;
    }
    return bits/8;
}

// Inline Buffer data can carry a source format even when the destination
// is a structured buffer whose stride is inferred from its array length.
static void initial_buffer(const Decl &decl,Data &data,u32 count) {
    const auto &s=decl.initial;
    auto &bytes=*(data.bytes=std::make_shared<Bytes>());
    if (s.size()>=2 && s.front()=='"' && s.back()=='"') {
        if (data.format.empty()) data.format="r8_uint";
        if (data.format!="r8_uint" && data.format!="r8_sint") throw Fault{"text buffer format"};
        bytes.assign(s.begin()+1,s.end()-1);
    } else {
        std::istringstream values(s);
        string token,fmt=data.format;
        if (!(values>>token)) throw Fault{"missing buffer data"};
        auto prefix=lower(token);
        take(prefix,"dxgi_format_");
        if (format_width(prefix)) {
            fmt=prefix;
            if (data.format.empty() && !decl.structured) data.format=fmt;
        } else values.seekg(0);
        const auto width=fmt.starts_with("r32")?4:fmt.starts_with("r16")?2:fmt.starts_with("r8")?1:0;
        if (!width) throw Fault{"unsupported initial buffer format"};
        while (values>>token) {
            char *end{};
            u32 bits{};
            if (token.starts_with("0x") || token.starts_with("0X"))
                bits=u32(std::strtoull(token.c_str(),&end,16));
            else if (fmt.ends_with("_float") && width==4)
                bits=std::bit_cast<u32>(std::strtof(token.c_str(),&end));
            else if (fmt.ends_with("_uint") || fmt.ends_with("_sint"))
                bits=u32(std::strtoll(token.c_str(),&end,10));
            else if (width<=2 && (fmt.ends_with("_unorm") || fmt.ends_with("_snorm"))) {
                const bool sign=fmt.ends_with("_snorm");
                const auto n=std::strtof(token.c_str(),&end);
                bits=u32(std::lround(std::clamp(n,sign?-1.f:0.f,1.f)*((1<<(width*8-sign))-1)));
            } else throw Fault{"unsupported initial buffer format"};
            if (end!=token.data()+token.size()) throw Fault{"invalid buffer data"};
            const auto pos=bytes.size();
            bytes.resize(pos+width);
            memcpy(bytes.data()+pos,&bits,width);
        }
    }
    if (decl.structured && !data.stride && count) {
        if (bytes.size()%count) throw Fault{"structured data size"};
        data.stride=u32(bytes.size()/count);
    }
    if (!data.stride) data.stride=format_width(data.format);
    if (count && data.stride && uint64_t(count)*data.stride!=bytes.size())
        throw Fault{"buffer data size"};
}
}
void Scripts::Impl::texture_desc(Data &data,const Decl &decl) {
    // copy_desc starts with the donor description. Destination overrides
    // take precedence, and size multipliers apply to the resulting extent.
    if (decl.width) data.width=positive(eval(decl.width));
    if (decl.height) data.height=positive(eval(decl.height));
    if (decl.mips) data.mips=positive(eval(decl.mips));
    if (decl.widthMultiplier) data.width=positive(data.width*eval(decl.widthMultiplier));
    if (decl.heightMultiplier) data.height=positive(data.height*eval(decl.heightMultiplier));
}
void Scripts::Impl::init_view(Id id) {
    auto it=declarations.find(id);
    if (it==declarations.end()) return;
    auto &d=it->second;
    auto &s=symbols[id];
    s.assigned=true;
    if (d.path.empty() && !d.array && !d.width && d.initial.empty()) return;
    auto data=std::make_shared<Data>();
    data->file=d.path;
    data->format=d.fmt;
    data->stride=d.stride ? positive(eval(d.stride)) : format_width(d.fmt);
    texture_desc(*data,d);
    auto ext=lower(utf(d.path.extension()));
    data->image=d.image || ext==".dds" || ext==".png" || ext==".jpg";
    if (!data->image && data->file.empty() && !d.initial.empty()) {
        initial_buffer(d,*data,d.array?positive(eval(d.array)):0);
    } else if (!data->image && data->file.empty() && d.array) {
        auto bytes=uint64_t(positive(eval(d.array)))*data->stride;
        if (bytes>256ull*1024*1024) throw Fault{"allocation too large"};
        data->bytes=std::make_shared<Bytes>(bytes);
        data->zeroFrom=0;
    }
    s.resource={std::move(data)};
}

static u32 cell_distance(u32 a,u32 b) {
    auto distance=[&](u32 shift,u32 mask){
        const auto d=u32(std::abs(int((a>>shift)&mask)-int((b>>shift)&mask)));
        return std::min(d,mask+1-d);
    };
    return std::max({distance(20,4095),distance(12,255),distance(0,4095)});
}

int Scripts::Impl::pool_index(Id id,float value,bool assign) {
    auto &pool=pools[id];
    if (pool.capacity<0) {
        pool.capacity=pool.sizeExpr?std::max(1,integer(eval(pool.sizeExpr))):0;
        if (pool.radiusExpr) pool.radius=std::max(1,integer(eval(pool.radiusExpr)));
        if (pool.expireExpr) pool.expiry=u32(integer(eval(pool.expireExpr)));
        if (pool.refreshExpr) pool.refresh=eval(pool.refreshExpr)!=0;
        if (pool.resetExpr) pool.reset=eval(pool.resetExpr)!=0;
        if (pool.allocateExpr) pool.allocate=eval(pool.allocateExpr)!=0;
        if (pool.initialExpr) pool.initial=eval(pool.initialExpr);
    }
    if (pool.expiry!=UINT32_MAX && pool.checked!=frameNo) {
        pool.checked=frameNo;
        for (size_t i=0;i<pool.objects.size();++i) {
            auto &entry=pool.objects[i];
            if (!entry.used || frameNo-entry.frame<=pool.expiry) continue;
            entry.used=false;
            if (pool.reset) {
                pool.values.erase(int(i));pool.resources.erase(int(i));
            }
        }
    }
    if (pool.mode==Pool::Ring) {
        auto n=integer(value);
        if (!pool.capacity) return n;
        n%=pool.capacity;
        if (n<0) n+=pool.capacity;
        if (pool.expiry!=UINT32_MAX && (assign || pool.refresh)) {
            if (size_t(n)>=pool.objects.size()) pool.objects.resize(size_t(n)+1);
            pool.objects[n]={0,frameNo,true};
        }
        return n;
    }
    // FIFO and spatial identifiers carry bits, not numeric array indices.
    // A script can save several positions and look them up in any order.
    const u32 key=std::bit_cast<u32>(value);
    const auto capacity=size_t(std::max(1,pool.capacity));
    size_t best=SIZE_MAX,empty=SIZE_MAX;
    u32 closest=UINT32_MAX;
    for (size_t i=0;i<pool.objects.size();++i) {
        auto &entry=pool.objects[i];
        if (!entry.used) {if (empty==SIZE_MAX) empty=i;continue;}
        if (entry.key==key) {best=i;closest=0;break;}
        if (pool.mode!=Pool::Spatial) continue;
        const auto d=cell_distance(key,entry.key);
        if (d<closest) {closest=d;best=i;}
    }
    if (best==SIZE_MAX || closest>std::ceil(pool.radius*frameScale)) {
        if (!assign && !pool.allocate) return -1;
        if (empty!=SIZE_MAX) best=empty;
        else if (pool.objects.size()<capacity) {
            best=pool.objects.size();
            pool.objects.emplace_back();
        } else {
            best=pool.next;
            if (pool.mode==Pool::Fifo && pool.expiry!=UINT32_MAX)
                for (size_t i=0;i<capacity;++i) if (pool.objects[i].frame<pool.objects[best].frame) best=i;
            pool.next=(best+1)%capacity;
            pool.values.erase(int(best));pool.resources.erase(int(best));
        }
    }
    auto &entry=pool.objects[best];
    if (!entry.used || assign || pool.refresh) entry.frame=frameNo;
    entry.key=key;entry.used=true;
    return int(best);
}

// Resolve bracketed pipeline operands at execution time. Pool indices
// retain their own allocation, wrapping and expiration rules.
Id Scripts::Impl::indexed_slot(Id id,Id index) {
    if (!index) return id;
    const auto &name=symbols[id].name;
    unsigned limit;
    if (name=="ps-t" || name=="vs-t" || name=="cs-t" || name=="gs-t") limit=128;
    else if (name=="vb" || name=="vs-cb" || name=="ps-cb" || name=="cs-cb" || name=="cs-u") limit=16;
    else if (name=="o") limit=8;
    else return id;
    auto value=eval(index);
    if (!(value>=0 && value<limit)) return none;
    return intern(name+std::to_string(unsigned(value)));
}

View &Scripts::Impl::view(Id id,Id index,bool assign) {
    id=target(id);
    const auto &name=symbols[id].name;
    if (!id) return symbols[0].resource;
    if (index) {
        auto resolved=indexed_slot(id,index);
        if (resolved!=id) return view(resolved,0,assign);
        auto n=pool_index(id,eval(index),assign);
        // A keyed read miss resolves to the pool's resource template. It
        // can itself be a declared RW buffer, even before any slot is assigned.
        auto &items=pools[id].resources;
        if (!items.contains(n) && declarations.contains(id) && declarations[id].array) {
            init_view(id);
            items[n]=std::move(symbols[id].resource);
        }
        return items[n];
    }
    if (name.starts_with("resource")) {
        if (!symbols[id].assigned) init_view(id);
        return symbols[id].resource;
    }
    if (name=="this" && textureSlot>=0) return slots.ps[textureSlot];
    if (auto i=slot(name,"cs-t",128);i>=0) return cs.inputs[i];
    if (auto i=slot(name,"cs-u",16);i>=0) return cs.uav[i];
    if (auto i=slot(name,"cs-cb",16);i>=0) return cs.cb[i];
    View *result=nullptr;
    if (name=="ib") result=&slots.ib;
    else if (auto i=slot(name,"vb",16);i>=0) result=&slots.vb[i];
    else if (auto i=slot(name,"vs-cb",16);i>=0) result=&slots.vsCB[i];
    else if (auto i=slot(name,"ps-cb",16);i>=0) result=&slots.psCB[i];
    else if (auto i=slot(name,"vs-t",128);i>=0) result=&slots.vs[i];
    else if (auto i=slot(name,"ps-t",128);i>=0) result=&slots.ps[i];
    else if (name=="od") result=&targets[8];
    else if (auto i=slot(name,"o",8);i>=0) result=&targets[i];
    if (!result) return symbols[id].resource;
    if (result->original==-1 && !result->data) {
        if (input && input->resolve) *result=input->resolve(name);
        if (!*result) result->original=-2;
    }
    return *result;
}
View Scripts::Impl::source(const Address &a) {
    auto v=view(a.name,a.index);
    if (v.data && v.data->image)
        for (const auto &copy:imageCopies) if (copy.missing && copy.target==v.data) return {};
    if (a.offset && v) {
        const auto pos=positive(eval(a.offset)), size=positive(eval(a.length));
        if (!size || pos<v.offset || pos-v.offset>=v.size()) return {};
        v.length=std::min<size_t>(size,v.size()-(pos-v.offset));
        v.offset=pos;
    }
    return v;
}

float Scripts::Impl::read(Id id) {
    auto &s=symbols[id];
    const auto &n=s.name;
    // The resource filter convention reserves negative zero for an
    // unbound slot. Numeric equality still treats both zeros as equal.
    if (n.empty() || n=="null") return -0.0f;
    if (n=="false" || n=="iniparams") return 0;
    if (n.front()=='$' || n.front()=='#') return s.val;
    if (n=="true") return 1;
    if (n=="frame_number") return float(frameNo);
    if (n=="vs") return input?input->vertexFilter:-1;
    if (n=="ps") return input?input->pixelFilter:-1;
    if (n=="od") return input && input->depth?0.f:-0.f;
    if (int i=slot(n,"o",8);i>=0) return input && (input->outputs&(1u<<i))?0.f:-0.f;
    if (n.starts_with("dxgi_format_")) return float(format_code(SV(n).substr(12)));
    if (n=="draw_number") return float(serial);
    if (n=="draw_type") return input?4.f:0.f;
    if (n=="index_count") return input?float(input->count):0;
    if (n=="first_index") return input?float(input->first):0;
    if (n=="first_vertex") return input?float(input->base):0;
    if (n=="instance_count") return input?float(input->instances):0;
    if (n=="first_instance") return input?float(input->start):0;
    if (n=="time") return frame.time;
    if (n=="effective_dpi") return frame.dpi;
    if (n=="rt_width" && input && input->targetWidth) return float(input->targetWidth);
    if (n=="rt_height" && input && input->targetHeight) return float(input->targetHeight);
    if (n=="res_width" || n=="window_width" || n=="rt_width") return float(input?input->width:frame.width);
    if (n=="res_height" || n=="window_height" || n=="rt_height") return float(input?input->height:frame.height);
    if (n=="cursor_x") return frame.cursorX;
    if (n=="cursor_y") return frame.cursorY;
    if (n=="cursor_window_x" || n=="cursor_screen_x") return frame.cursorX*frame.width;
    if (n=="cursor_window_y" || n=="cursor_screen_y") return frame.cursorY*frame.height;
    auto i=param_index(n);
    if (i>=0) return cs.params[i];
    if (n=="ib" || n=="this" || n.starts_with("resource") || n.starts_with("vb") ||
        n.starts_with("ps-") || n.starts_with("vs-") || n.starts_with("cs-") || n.starts_with("gs-t")) {
        auto &v=view(id);
        if (!v) return -0.f;
        if (v.data && v.data->filterLookup) {
            v.filter=v.data->filterLookup();
            v.data->filterLookup={};
        }
        return v.filter;
    }
    if (n=="nan") return NAN;
    if (n=="inf") return INFINITY;
    throw Fault{"unknown operand "+n.substr(0,48)};
}
void Scripts::Impl::set(Id id,float value) {
    auto &s=symbols[id];
    int k=param_index(s.name);
    if (k>=0) {
        if (std::bit_cast<u32>(cs.params[k])==std::bit_cast<u32>(value)) return;
        if (out && !paramsSaved) {savedParams=cs.params;paramsSaved=true;}
        cs.params[k]=value;
    }
    else {
        if (std::bit_cast<u32>(s.val)==std::bit_cast<u32>(value)) return;
        remember_value(id);
        if (s.persist && loadedValues && s.val!=value) changedValues.insert(id);
        s.val=value;
    }
}

float Scripts::Impl::query(const Expr &e) {
    auto &n=symbols[e.a].name;
    auto &method=symbols[e.b].name;
    auto &a=args[e.c];
    auto arg=[&](int k){return eval(a[k]);};
    if (e.op==Code::Func) {
        float v=arg(0);
        if (n=="min") return std::min(v,arg(1));
        if (n=="max") return std::max(v,arg(1));
        if (n=="abs") return std::fabs(v);
        if (n=="ceil") return std::ceil(v);
        if (n=="floor") return std::floor(v);
        if (n=="round") return std::round(v);
        if (n=="sqrt") return std::sqrt(v);
        if (n=="log2") return std::log2(v);
        if (n=="sin") return std::sin(v);
        if (n=="cos") return std::cos(v);
        if (n=="frac") return v-std::floor(v);
        if (n=="countbits") return float(std::popcount(u32(integer(v))));
        if (n=="clamp") return std::max(arg(1),std::min(v,arg(2)));
        throw Fault{"function "+n};
    }
    if (n=="vs" || n=="ps") {
        if (!input) return 0;
        u32 index=positive(arg(0));
        if (method=="cb_size") return index<16?float((n=="vs"?input->vsSize:input->psSize)[index]):0;
        const auto &stage=n=="vs"?input->vertex:input->pixel;
        if (method=="cb_type") return index<16?float(stage.cbType[index]):0;
        if (method=="srv_stride" || method=="srv_type" || method=="srv_dimension") {
            if (index>=128) return 0;
            if (stage.type[index]) {
                if (method=="srv_type") return float(stage.type[index]);
                if (method=="srv_dimension") return float(stage.dimension[index]);
                return float(stage.stride[index]);
            }
            auto &v=view(intern(n+"-t"+std::to_string(index)));
            if (method=="srv_stride") return v.data?float(v.data->stride):0;
            if (method=="srv_dimension") return v.data?(v.data->image?4.f:1.f):0.f;
            return v ? 1.f : 0.f;
        }
        if (method=="srv_first_slot" || method=="srv_last_slot") {
            for (int i=0;i<128;++i) {
                int k=method=="srv_first_slot"?i:127-i;
                if (view(intern(n+"-t"+std::to_string(k)))) return float(k);
            }
            return -1;
        }
    }
    if (method=="index") return float(pool_index(target(e.a),eval(Id(e.value))));
    auto &v=view(e.a,Id(e.value));
    // The command-list property API distinguishes missing resources,
    // unknown metadata and requests for the wrong kind of resource.
    constexpr float unknown=-1,missing=-2,notBuffer=-3,notTexture=-4;
    const bool constant=n.starts_with("vs-cb") || n.starts_with("ps-cb") || n.starts_with("cs-cb");
    if (method=="size") {
        if (!v.data) return missing;
        if (v.data->image) return notBuffer;
        const auto bytes=v.size();
        return bytes?float(bytes):unknown;
    }
    if (method=="stride") {
        if (constant) return 16;
        if (!v.data) return missing;
        if (v.data->image) return notBuffer;
        return v.data->stride?float(v.data->stride):unknown;
    }
    if (method=="sourcestride") return v.data?float(v.data->sourceStride?v.data->sourceStride:v.data->stride):-1.f;
    if (method=="mips" || method=="width" || method=="height") {
        if (!v.data) return missing;
        if (!v.data->image) return notTexture;
        v.data->dimensions();
        const auto size=method=="width"?v.data->width:method=="height"?v.data->height:v.data->mips;
        return size?float(size):unknown;
    }
    if (method=="offset") {
        // Offset queries include the caller's first element. Region and
        // copy still address the start of the bound buffer.
        if (!v.data) return missing;
        if (v.data->image) return notBuffer;
        if (input) {
            if (n=="ib") return float(v.offset+uint64_t(input->first)*v.data->stride);
            if (n=="vb" || slot(n,"vb",16)>=0) return float(int64_t(v.offset)+int64_t(input->base)*v.data->stride);
        }
        return constant || n=="ib" || n.starts_with("vb")?float(v.offset):unknown;
    }
    if (method=="format") {
        if (!v.data) {
            auto it=declarations.find(target(e.a));
            return it!=declarations.end() && it->second.viewFormat?float(it->second.viewFormat):missing;
        }
        if (v.viewFormat) return float(v.viewFormat);
        if (v.data->format.empty()) v.data->dimensions();
        const auto format=v.data->format.starts_with("dxgi")?number(SV(v.data->format).substr(4),0):format_code(v.data->format);
        return format?float(format):unknown;
    }
    if (method=="spatialhash") {
        const float scale=arg(3);
        std::array<int,3> cell{};
        if (!(scale>0)) throw Fault{"spatial scale"};
        std::array<size_t,3> at;
        for (int i=0;i<3;++i) at[i]=positive(arg(i))*4ull;
        auto region=v;
        const auto base=at[0]/InstanceWindow::size*InstanceWindow::size;
        if (input && v.data && v.data->mapped && base+InstanceWindow::size<=v.size() &&
            std::all_of(at.begin(),at.end(),[&](size_t p){return p>=base && p<base+InstanceWindow::size;})) {
            region.offset+=base;
            region.length=InstanceWindow::size;
            for (auto &pos:at) pos-=base;
        }
        auto bytes=input?instance.read(region):region.read();
        for (int i=0;i<3;++i) {
            const auto pos=at[i];
            if (pos+4>bytes.size()) throw Fault{"missing instance constants"};
            float coord;
            memcpy(&coord,bytes.data()+pos,4);
            cell[i]=integer(std::floor(coord/scale));
        }
        const auto key=((u32(cell[0])&4095)<<20)|((u32(cell[1])&255)<<12)|(u32(cell[2])&4095);
        return std::bit_cast<float>(key);
    }
    throw Fault{"query "+method};
}

float Scripts::Impl::eval(Id id) {
    const auto &e=exprs[id];
    switch(e.op) {
    case Code::Num: return e.value;
    case Code::Value: return read(e.a);
    case Code::Identity: {
        if (symbols[e.a].name.starts_with("commandlist")) return target(e.a)!=e.a || (lists.contains(e.a) && !lists.at(e.a).code.empty());
        auto &v=view(e.a,e.b);
        if (!v.data) return bool(v);
        // REF shares an identity. COPY gets a new one even when its bytes
        // are shared. Encode 30 bits as a positive, normal float for INIs.
        // Some scripts form cache keys from log2(@Resource). Permute the
        // low 29 bits so neighbouring IDs stay distinct after rounding.
        if (!v.data->identity) v.data->identity=(((nextResource++%0x1fffffffu)+1)*0x9e3779b1u)&0x1fffffffu;
        return std::bit_cast<float>(0x00800000u+v.data->identity);
    }
    case Code::Query: case Code::Func: return query(e);
    case Code::Index: {
        if (auto resolved=indexed_slot(e.a,e.b);resolved!=e.a) return read(resolved);
        Id pool=target(e.a); int i=pool_index(pool,eval(e.b));
        auto &p=pools[pool];
        auto it=p.values.find(i);
        return it==p.values.end()?p.initial:it->second;
    }
    default: break;
    }
    const auto x=eval(e.a);
    if (e.op==Code::Not) return !x;
    if (e.op==Code::Neg) return -x;
    if (e.op==Code::Inv) return float(~integer(x));
    if (e.op==Code::And && !x) return 0;
    if (e.op==Code::Or && x) return 1;
    const auto y=eval(e.b);
    switch(e.op) {
    case Code::And: case Code::Or: return !!y;
    case Code::Add: return x+y;
    case Code::Sub: return x-y;
    case Code::Mul: return x*y;
    case Code::Div: return x/y;
    case Code::FloorDiv: return std::floor(x/y);
    case Code::Rem: return std::fmod(x,y);
    case Code::Pow: return std::pow(x,y);
    case Code::Eq: return x==y;
    case Code::Ne: return x!=y;
    case Code::Identical: return std::bit_cast<u32>(x)==std::bit_cast<u32>(y);
    case Code::Different: return std::bit_cast<u32>(x)!=std::bit_cast<u32>(y);
    case Code::Le: return x<=y;
    case Code::Lt: return x<y;
    case Code::Ge: return x>=y;
    case Code::Gt: return x>y;
    case Code::Bor: return float(integer(x)|integer(y));
    case Code::Band: return float(integer(x)&integer(y));
    case Code::Bxor: return float(integer(x)^integer(y));
    case Code::Shl: return float(u32(integer(x))<<(integer(y)&31));
    case Code::Shr: return float(u32(integer(x))>>(integer(y)&31));
    default: throw Fault{"bad expression"};
    }
}

void Scripts::Impl::capture(Packet &packet) {
    if (!patches.empty() && (slots.ps[60].data || slots.ps[61].data || cs.params[172*4+3]))
        packet.params=std::make_shared<std::array<float,1024>>(cs.params);
    if (!material || !cs.params[material->when]) return;
    for (size_t i=0;i<input->materials.size();++i) {
        const int src=material->sources[i],dst=input->materials[i];
        // A real shader register takes precedence over a virtual material input.
        if (src<0 || u32(src)<input->pixelViews || dst<0 || dst>=128 || !slots.ps[src].data) continue;
        packet.slots.bind(DrawSlots::PixelViews,dst,slots.ps[src]);
    }
}
void Scripts::Impl::emit(const Instruction &cmd) {
    if (cmd.op==Op::Caller && !input) return;
    if (!out || !input) throw Fault{"draw outside a render pass"};
    if (out->draws.size()>=1024) throw Fault{"draw count"};
    Draw d{};
    u32 instances=1,start=0;
    if (cmd.op==Op::Caller) {
        // Replaying a caller with a different shader also requires its
        // custom graphics pipeline. Do not substitute the game's shader.
        if (drawing && (!drawing->pixel.empty() || !drawing->vertex.empty())) throw Fault{"custom graphics replay"};
        d={input->count,input->first,input->base};
        instances=input->instances;start=input->start;
    } else if (cmd.op==Op::AutoIndexed || cmd.op==Op::AutoInstanced) {
        const auto &ib=view(intern("ib"));
        const auto width=ib.index_width();
        if (!width || ib.size()/width>UINT32_MAX) throw Fault{"automatic index count"};
        d.count=u32(ib.size()/width);
        if (cmd.op==Op::AutoInstanced) {instances=input->instances;start=input->start;}
    } else {
        const auto &a=args[cmd.a];
        const bool instanced=cmd.op==Op::Instanced;
        d={positive(eval(a[0])),positive(eval(a[instanced?2:1])),integer(eval(a[instanced?3:2]))};
        if (instanced) {instances=positive(eval(a[1]));start=positive(eval(a[4]));}
    }
    if (instances && d.count) {
        auto &packet=out->draws.emplace_back(slots,d,instances,start);
        capture(packet);
    }
}

// EFMI's text ABI supplies one line record per group of up to 64
// characters. Expand each group into instanced quads, avoiding a geometry
// shader feature requirement and depth clipping of packed D3D coordinates.
void Scripts::Impl::draw_text(u32 count,u32 start) {
    const auto layout=view(intern("gs-t112")).read();
    const auto text=view(intern("gs-t113")).read();
    const auto params=view(intern("gs-t114")).read();
    if (layout.size()<32 || text.empty() || params.size()<18*4 || !slots.ps[100].data) return;
    struct Line { u32 first,length;float x,y; };
    auto line=[&](size_t i){Line result;memcpy(&result,layout.data()+i*sizeof(Line),sizeof(Line));return result;};
    const auto size=line(0);
    float p[18];
    memcpy(p,params.data(),sizeof(p));
    auto x=p[0],y=p[1],z=p[2],w=p[3];
    const float scale=p[17]*std::max(1.f,cs.params[3]/120.f);
    if (!(cs.params[0]>0 && cs.params[1]>0 && scale>0)) return;
    const float cx=(x+z)/2,cy=(y+w)/2;
    if (p[14]==1) z=x+size.x;
    else if (p[14]==2) {x=cx-size.x/2;z=cx+size.x/2;}
    else if (p[14]==3) x=z-size.x;
    if (p[15]==1) w=y+size.y;
    else if (p[15]==2) {y=cy-size.y/2;w=cy+size.y/2;}
    else if (p[15]==3) y=w-size.y;
    const auto shift=((z-x)-(p[2]-p[0]))*p[16]/2;
    const auto end=std::min<size_t>(layout.size()/sizeof(Line),size_t(start)+count);
    for (size_t i=std::max(1u,start);i<end && menu.size()<4096;++i) {
        const auto row=line(i);
        if (!row.length || row.first>=text.size()) break;
        const auto n=std::min<size_t>({64,row.length,text.size()-row.first});
        auto &item=menu.emplace_back();
        item.vertex=drawing->vertex;item.pixel=drawing->pixel;
        item.image=slots.ps[100].record();item.count=4;item.textInstances=u32(n+1);
        auto &v=item.params;
        std::copy_n(p+4,8,v.begin());
        v[8]=x-p[12];v[9]=y+p[13];v[10]=z+p[12];v[11]=w-p[13];
        v[12]=x+row.x+shift;v[13]=y+row.y;
        v[14]=2*scale/cs.params[0];v[15]=2*scale/cs.params[1];
        v[16]=float(i==1 && start==0);
        for (size_t j=0;j<n;++j) v[20+j]=text[row.first+j];
    }
}

void Scripts::Impl::check_texture(int i,unsigned depth) {
    if (!input || i<0 || i>=128 || !input->imageHashes[i]) return;
    const auto it=triggers.find(input->imageHashes[i]);
    if (it==triggers.end()) return;
    auto before=std::exchange(textureSlot,i);
    for (auto &t:it->second) if (!t.indexRule) run(t.command,depth+1);
    textureSlot=before;
}

void Scripts::Impl::run(Id id,unsigned depth) {
    id=target(id);
    if (!id) return;
    auto list=lists.find(id);
    if (list==lists.end()) throw Fault{"missing "+symbols[id].name};
    if (depth>128) throw Fault{"command recursion"};
    struct Restore {
        const List *&target;
        const List *before;
        ~Restore(){target=before;}
    } restore{drawing,drawing};
    if (list->second.custom) {
        auto &shader=list->second;
        if (shader.limit) {
            if (shader.lastFrame!=frameNo) {shader.lastFrame=frameNo;shader.executions=0;}
            if (shader.executions>=shader.limit) return;
            ++shader.executions;
        }
        drawing=&shader;
    }
    auto &commands=list->second.code;
    for (size_t pc=0;pc<commands.size();) {
        if (!budget) throw Fault{"command limit"};
        --budget;
        ++stats.instructions;
        auto &i=commands[pc++];
        switch(i.op) {
        case Op::Branch:
            if (i.c) throw Fault{symbols[i.c].name};
            if (!eval(i.a)) pc=i.b;
            break;
        case Op::Jump: pc=i.a;break;
        case Op::Set: set(i.a,eval(i.b)); break;
        case Op::SetPool: {
            Id pool=target(i.a);
            int key=pool_index(pool,eval(i.c),true);
            pools[pool].values[key]=eval(i.b);
            break;
        }
        case Op::Alias:
            remember_value(i.a);
            symbols[i.a].alias=i.b?target(i.b):0;
            if (symbols[i.a].alias==i.a) symbols[i.a].alias=0;
            break;
        case Op::Call: {
            const auto &name=symbols[i.a].name;
            if (name=="snapshotinitialtextures") { snapshots.push_back(slots.ps);break; }
            if (name=="restoreinitialtextures") {
                if (!snapshots.empty()) { slots.ps=std::move(snapshots.back());snapshots.pop_back(); }
                break;
            }
            if (name=="builtincommandlistunbindallrendertargets") break;
            run(i.a,depth+1);
            break;
        }
        case Op::Bind: {
            const auto &transfer=transfers[i.a];
            const auto &to=transfer.to;
            auto value=source(transfer.from);
            if (!value && transfer.unlessNull) break;
            if (transfer.description && value.data) {
                auto d=std::make_shared<Data>();
                auto &src=*value.data;
                src.dimensions();
                d->width=src.width;d->height=src.height;d->image=src.image;
                d->stride=src.stride;d->sourceStride=src.sourceStride;
                d->format=src.format;d->mips=src.mips;
                auto decl=declarations.find(target(to.name));
                if (decl!=declarations.end()) {
                    if (d->image) texture_desc(*d,decl->second);
                    if (!decl->second.fmt.empty()) d->format=decl->second.fmt;
                    if (decl->second.stride) d->stride=positive(eval(decl->second.stride));
                }
                if (!d->image) {
                    auto size=value.size();
                    if (!size || size>256ull*1024*1024) throw Fault{"copy_desc bounds"};
                    d->bytes=std::make_shared<Bytes>(size);
                    d->zeroFrom=0;
                }
                if (out && d->image && src.gamePixels) imageCopies.push_back({value.data,d});
                value=View{std::move(d)};
            }
            if (!value && transfer.from.name && (symbols[to.name].name=="ib" ||
                symbols[to.name].name.starts_with("vb")) && symbols[transfer.from.name].name.starts_with("resource") &&
                !declarations.contains(transfer.from.name)) throw Fault{"unknown geometry resource"};
            View &dst=view(to.name,to.index,true);
            if (&dst==&symbols[none].resource) break;
            // REF aliases storage, but each declared resource may have its
            // own interpretation of those bytes, including a sampled sRGB view.
            if (value.data && value.data->image) {
                auto it=declarations.find(target(to.name));
                if (it!=declarations.end() && it->second.viewFormat)
                    value.viewFormat=it->second.viewFormat;
            }
            if (transfer.copy && value) {
                value=value.copy();
                if (!value) throw Fault{"unreadable copy"};
                auto it=declarations.find(target(to.name));
                if (it!=declarations.end()) {
                    if (!it->second.fmt.empty()) value.data->format=it->second.fmt;
                    if (it->second.stride) value.data->stride=positive(eval(it->second.stride));
                }
            }
            if (to.offset) {
                size_t start=positive(eval(to.offset)), count=positive(eval(to.length));
                const auto src=value.read();
                if (!dst.data || dst.data->mapped || start>dst.size() || count>dst.size()-start || count>src.size()) throw Fault{"copy range"};
                auto bytes=dst.write();
                if (bytes.size()<start+count) throw Fault{"copy destination"};
                memmove(bytes.data()+start,src.data(),count);
            } else {
                if (!value) value.original=-2;
                if (out && !to.index) {
                    auto &s=symbols[target(to.name)];
                    if (&s.resource==&dst && !s.savedBinding) {
                        savedBindings.push_back({&s,std::move(dst),s.assigned});
                        s.savedBinding=true;
                    }
                }
                dst=std::move(value);
                if (!to.index && symbols[to.name].name.starts_with("resource")) symbols[to.name].assigned=true;
            }
            break;
        }
        case Op::Store: {
            auto &src=view(i.b);
            auto data=src.read();
            const size_t at=positive(eval(i.c))*4ull;
            if (at+4>data.size()) throw Fault{"store bounds"};
            float v;memcpy(&v,data.data()+at,4);
            set(i.a,v);
            break;
        }
        case Op::Clear: {
            auto &dest=view(i.a,i.b);
            if (&dest==&symbols[none].resource) break;
            auto bytes=dest.write();
            if (bytes.empty()) throw Fault{"clear target"};
            std::memset(bytes.data(),0,bytes.size());
            if (bytes.size()==dest.data->bytes->size()) dest.data->zeroFrom=0;
            break;
        }
        case Op::Skip: if (out) out->skip=true; break;
        case Op::Wide: slots.wideBlend=true;break;
        case Op::Draw: case Op::Instanced: case Op::Caller: case Op::AutoIndexed: case Op::AutoInstanced:
            emit(i);break;
        case Op::Dispatch: {
            auto &values=args[i.a];
            for (size_t j=0;j<3;++j) cs.groups[j]=positive(eval(values[j]));
            const auto &path=list->second.shader;
            ++stats.dispatches;
            if (list->second.core) {
                const auto start=std::chrono::steady_clock::now();
                const bool done=core_dispatch(path,cs,input?&instance:nullptr);
                stats.coreNs+=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-start).count();
                if (done) break;
            }
            if (list->second.textLayout && dispatch) {
                // The formatter reads to the first zero. Vulkan texel buffer
                // reads past the declared length need not return zero.
                auto source=cs.inputs[113].read();
                if (source.empty()) break;
                auto data=std::make_shared<Data>();
                data->stride=1;data->format="r8_uint";
                data->bytes=std::make_shared<Bytes>(source.begin(),source.end());
                data->bytes->push_back(0);
                auto saved=std::exchange(cs.inputs[113],View{std::move(data)});
                const bool ok=dispatch(path,cs);
                cs.inputs[113]=std::move(saved);
                if (ok) break;
                throw Fault{"text layout"};
            }
            if (!(dispatch && dispatch(path,cs)) && !omit_unavailable_texture())
                throw Fault{"compute "+utf(path.filename())};
            break;
        }
        case Op::Check: check_texture(slot(symbols[indexed_slot(i.a,i.b)].name,"ps-t",128),depth);break;
        case Op::Render:
            if (out) throw Fault{"non-indexed custom draw"};
            if (drawing && !drawing->vertex.empty() && !drawing->pixel.empty() && menu.size()<4096) {
                auto &a=args[i.a];
                auto count=positive(eval(a[0])),start=positive(eval(a[1]));
                if (drawing->textDraw) {draw_text(count,start);break;}
                if (count && count<=65536 && slots.ps[100].data)
                    menu.push_back({drawing->vertex,drawing->pixel,slots.ps[100].record(),cs.params,count,start});
            }
            break;
        case Op::Invalid: throw Fault{symbols[i.a].name};
        }
    }
}

void Scripts::Impl::present_frame(const Frame &f) {
    frameScale=frame.time>0 && f.time>frame.time?(f.time-frame.time)*120.f:1.f;
    frame=f;
    menu.clear();
    snapshots.clear();
    input=nullptr; out=nullptr;
    ++frameNo;
    serial=0;
    slots={};
    targets={};
    auto invoke=[&](Id id) {
        budget=500000;
        try {run(id);} catch(const Fault &e){record_fault(e.what);}
    };
    for (auto id:present) invoke(id);
    for (auto &key:keys) {
        bool pressed=false;
        if (f.pressed) for (auto &chord:key.chords) if (f.pressed(chord)) {pressed=true;break;}
        if (key.pressed==pressed) continue;
        key.pressed=pressed;
        try {
            if (pressed && key.condition && !eval(key.condition)) continue;
            if (pressed) ++stats.keyActivations;
            if (!pressed && !key.hold) {
                if (key.on && !key.toggle) { invoke(key.up);key.on=false; }
                continue;
            }
            if ((!pressed && key.hold) || (pressed && key.toggle && key.on)) {
                if (key.on) {
                    for (size_t j=0;j<key.saved.size();++j) set(key.options[j].first,key.saved[j]);
                    key.on=false;invoke(key.up);
                }
                continue;
            }
            key.on=true;
            key.saved.clear();
            size_t next=0;
            for (auto &[sym,values]:key.options) {
                auto old=read(sym);
                if (key.saved.empty()) for (size_t j=0;j<values.size();++j)
                    if (eval(values[j])==old) { next=(j+1)%values.size();break; }
                key.saved.push_back(old);
                if (!values.empty()) set(sym,eval(values[next%values.size()]));
            }
            invoke(key.down);
        } catch(const Fault &e) {record_fault(e.what);}
    }
    for(auto id:post) invoke(id);
}
Scripts::Scripts() : impl(std::make_unique<Impl>()) {}
Scripts::~Scripts()=default;
Scripts::Scripts(Scripts &&) noexcept=default;
Scripts &Scripts::operator=(Scripts &&) noexcept=default;
void Scripts::load(const fs::path &mods) {
    auto next=std::make_unique<Impl>();
    next->dispatch=impl->dispatch;
    next->load(mods);
    impl=std::move(next);
}
void Scripts::set_dispatch(Dispatch d) { impl->dispatch=std::move(d); }
bool Scripts::reads_game_texture(u32 width,u32 height) const {
    return impl->computeExtents.contains((uint64_t(width)<<32)|height);
}
std::vector<fs::path> Scripts::compute_files() const {
    std::set<fs::path> files;
    for (const auto &[id,list]:impl->lists) {
        if (list.custom && !list.shader.empty() && (!list.core || list.textLayout) &&
            std::any_of(list.code.begin(),list.code.end(),[](const auto &i){return i.op==Op::Dispatch;}))
            files.insert(list.shader);
    }
    return {files.begin(),files.end()};
}
void Scripts::present(const Frame &frame) { impl->present_frame(frame); }
const std::vector<OverlayItem> &Scripts::overlay() const {return impl->menu;}
const std::vector<ShaderRule> &Scripts::shader_rules() const {return impl->patches;}
bool Scripts::persist(const fs::path &path) {
    if (impl->changedValues.empty()) return true;
    // The native file is shared by all loadouts, including disabled Mods.
    // Only replace keys changed since the last successful write.
    auto updated=impl->saved;
    for (auto id:impl->changedValues) {
        auto &s=impl->symbols[id];
        if (!std::isfinite(s.val)) continue;
        if (s.val==s.persistBase) updated.erase(s.name);
        else updated[s.name]=s.val;
    }
    if (updated==impl->saved) {impl->changedValues.clear();return true;}
    auto tmp=path;tmp+=".tmp";
    std::ofstream f(tmp,std::ios::trunc);
    f << "[Constants]\n";
    f.precision(9);
    for(const auto &[name,value]:updated) f<<name<<" = "<<value<<'\n';
    f.close();
    if (!f) return false;
    std::error_code ec;
    // A just-closed file can remain briefly locked on Windows. Retry
    // only this rename, without sleeping or rewriting the settings.
    for (unsigned attempt=0;attempt<5;++attempt) {
        fs::rename(tmp,path,ec);
        if (ec!=std::errc::permission_denied && ec!=std::errc::device_or_resource_busy) break;
    }
    if (ec) return false;
    impl->saved=std::move(updated);
    impl->changedValues.clear();
    return true;
}
bool Scripts::wants_draw(u32 count,u32 first,int base) const {
    // An index count alone can match hundreds of unrelated scene draws.
    // Test the remaining known arguments before reading any device memory.
    for (auto &range:impl->anyCount) if (range.matches(first,base)) return true;
    auto it=impl->ranges.find(count);
    if (it==impl->ranges.end()) return false;
    for (auto &range:it->second) if (range.matches(first,base)) return true;
    return false;
}
float Scripts::filter(u32 hash,u32 count,u32 first,u32 format) const {
    int priority=INT_MIN;
    float index=0;
    bool matched=false;
    for (u32 id:{hash,0u}) {
        auto found=impl->triggers.find(id);
        if (found==impl->triggers.end()) continue;
        for(const auto &t:found->second) {
            if ((t.count && t.count!=count) || (t.first>=0 && u32(t.first)!=first) ||
                (t.format && t.format!=format) || t.priority<priority) continue;
            matched=true;
            if (t.filter) {index=*t.filter;priority=t.priority;}
        }
        if (!hash) break;
    }
    return matched && priority==INT_MIN?1.f:index;
}
float Scripts::material_filter(bool shadow) const {
    for (auto &rule:impl->materials) if (rule.shadow==shadow) return rule.filter;
    return -1;
}
bool Scripts::interested(u32 hash,u32 count,u32 first,int base) const {
    auto it=impl->triggers.find(hash);
    if (it==impl->triggers.end()) return false;
    for (auto &t:it->second) if (t.accepts(count,first,base)) return true;
    return false;
}
Output Scripts::execute(const Input &draw) {
    Output result;
    auto &m=*impl;
    auto it=m.triggers.find(draw.hash);
    if (it==m.triggers.end()) return result;
    // Clear the registers materialized by the last draw. Avoid building
    // temporary arrays of empty views for every unused shader slot.
    auto unbind=[](auto &range) {
        for (auto &v:range) if (v.data || v.original!=-1) v={};
    };
    m.slots.ib={};m.slots.wideBlend=false;
    unbind(m.slots.vb);unbind(m.slots.vsCB);unbind(m.slots.psCB);
    unbind(m.slots.vs);unbind(m.slots.ps);unbind(m.targets);
    m.snapshots.clear();
    unbind(m.cs.inputs);unbind(m.cs.uav);unbind(m.cs.cb);
    // A mapped buffer can change between two calls even in one frame.
    m.instance.source.reset();
    m.input=&draw;
    auto enabled=m.names.find("$\\efmiv1\\enable_mods");
    if (enabled!=m.names.end() && !m.symbols[enabled->second].val) { m.input=nullptr; return result; }
    m.textureSlot=-1;
    m.out=&result;
    struct DrawScope {
        Impl &vm;
        bool failed=true;
        ~DrawScope(){vm.finish_draw(failed);}
    } scope{m};
    m.budget=500000;
    if (draw.number) m.serial=draw.number; else ++m.serial;
    try {
        m.material=nullptr;
        for (const auto &rule:m.materials) if (draw.pixelFilter==rule.filter) {
            m.material=&rule;
            m.run(rule.before);
            break;
        }
        for (const auto &t:it->second) {
            if (!t.accepts(draw.count,draw.first,draw.base)) continue;
            result.matched=true;
            ++m.stats.matches;
            m.run(t.command);
        }
        if (result.matched && result.draws.empty() && !result.skip) {
            // Height and material helpers may replace a binding and rely on
            // the caller's original draw. Capture it before post restores.
            const auto changed=[](const auto &slots,DrawSlots::Stage stage) {
                for (u32 i=0;i<slots.size();++i)
                    if (DrawSlots::changed(slots[i],stage,i)) return true;
                return false;
            };
            bool verticesChanged=false;
            for (size_t i=0;i<m.slots.vb.size();++i) {
                const auto &v=m.slots.vb[i];
                if (v.data && (v.original!=int(i) || v.offset)) {verticesChanged=true;break;}
            }
            if (changed(m.slots.vsCB,DrawSlots::VertexConstants) || changed(m.slots.psCB,DrawSlots::PixelConstants)
                || changed(m.slots.vs,DrawSlots::VertexViews) || changed(m.slots.ps,DrawSlots::PixelViews)
                || verticesChanged || (m.slots.ib.data && (m.slots.ib.original!=16 || m.slots.ib.offset))) {
                auto &packet=result.draws.emplace_back(m.slots,Draw{draw.count,draw.first,draw.base},draw.instances,draw.start);
                m.capture(packet);
                result.skip=true;
            }
        }
        for (const auto &t:it->second) if (t.post && t.accepts(draw.count,draw.first,draw.base)) m.run(t.post);
        if (m.material) m.run(m.material->after);
    } catch (const Fault &e) {
        m.record_fault(e.what);
        result.draws.clear();
        result.skip=false;
    }
    scope.failed=result.failed || result.missingTexture;
    return result;
}
const Statistics &Scripts::stats() const { return impl->stats; }
bool Scripts::defined(string n) const {return impl->names.contains(lower(n));}
float Scripts::value(string n) const {
    auto pos=impl->names.find(lower(n));
    return pos==impl->names.end()?0:impl->symbols[pos->second].val;
}
string Scripts::diagnostics(size_t limit) const {
    std::vector<std::pair<size_t,string>> notes;
    for (auto &[name,n]:impl->failures) notes.emplace_back(n,name);
    std::sort(notes.rbegin(),notes.rend());
    std::ostringstream s;
    for (auto &[n,name]:notes) {
        if (!limit--) break;
        s << n << " x " << name << '\n';
    }
    return s.str();
}
}
