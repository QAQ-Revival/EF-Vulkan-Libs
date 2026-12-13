#pragma once
#include "scripts.h"
#include "efmi/core_kernels.h"
#include "syntax.h"
#include "rig/identity.h"
#include "menu/controller.h"
#include <climits>
#include <deque>
#include <map>

namespace ef::script {
using Id = u32;
constexpr Id none = 0;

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
    Check, Wide, Invalid, Render, Store, Caller, AutoIndexed, AutoInstanced,
    MaterialTexture, ApplyTextures, ClearMaterial, GlowTexture, GlowParameter, ApplyEffects,
    CutoutTexture, RainTexture, ClearTextures, ClearEffects, SaveMaterial, RestoreMaterial, DiscardTexture,
    ActiveTexture, ActiveParameter, ImportSkeleton, Shape, Proportions, NoFade, Translucent, Preset,
    Abort, ResetLimit, CheckRange, FillPool
};
struct Instruction {
    Op op;
    Id a{},b{},c{};
};
// The third operand of Call and Check selects the callee's phases.
enum Invocation : Id { Inherit, PostOnly, Together };
constexpr Id allElements=UINT32_MAX;
struct Address { Id name{}, index{}, offset{}, length{}, last{}; };
struct Proportions {
    Id output{},scale{},count{},bone{},weight{};
    Address config,vertices,field,palette;
};
struct SkeletonLayout {
    struct Part {u32 offset{},bones{};std::vector<Id> maps;};
    u32 bones{},instances{};
    std::vector<Part> parts;
    std::optional<rig::IdentityConfig> identification;
};
struct SkeletonImport {
    Id layout{},component{},lod{},slot{},instance{},scale{};
    Address config,matrices,identityConfig;
    bool identityOnly{};
};
struct Shape {
    Id destination{},base{};
    std::vector<std::pair<Id,Id>> keys;
};
struct Transfer { Address to,from; bool copy{},description{},unlessNull{}; };
struct Iteration {u32 count{},input{},output{},instructions{};};
struct FrameLimit {
    u32 maximum{},frame{},used{};
    bool acquire(u32 now) {
        if (!maximum) return true;
        if (frame!=now) {frame=now;used=0;}
        if (used>=maximum) return false;
        ++used;
        return true;
    }
};
struct List {
    std::vector<Instruction> code;
    fs::path shader;
    fs::path vertex,pixel;
    std::shared_ptr<GraphicsPass> graphics;
    FrameLimit executions;
    Id post{};
    CoreKernel kernel{};
    bool custom{},core{},textLayout{},textDraw{},nativeCommand{},inlinePost{};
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
    bool indexRule{},native{};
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
    Id before{},after{},fadeSwitch{};
    bool shadow{};
};
struct KeyTiming {
    u32 ms{};
    bool cosine{};
};
struct KeyStep {
    std::vector<std::pair<Id,Id>> values;
    Id condition{},down{},up{};
    KeyTiming press,release;
};
struct KeyButton {
    std::vector<string> chords;
    float since{};
    bool sampled{},pressed{};
};
struct Key {
    enum Type { Activate, Hold, Toggle, Cycle, Triggered } type=Activate;
    KeyButton forward,back;
    std::vector<KeyStep> steps;
    int current=-1;
    u32 delay{},releaseDelay{};
    bool wrap=true,smart=true,on{};
    bool restores() const {return type==Hold || type==Toggle || type==Triggered;}
};
struct Preset {
    Key action;
    u32 required=1;
    std::unordered_set<const Instruction *> sources;
    bool excluded{};
};
struct Symbol {
    string name;
    float val{},persistBase{};
    Id alias{};
    View resource;
    bool assigned{},persist{};
    bool savedValue{},savedBinding{};
};
struct NativeMenu {
    menu::Controller controller;
    std::vector<Id> variables;
    Id enabled{},character{};
    std::vector<float> values;
    Id held{};
};

// Compiled command lists, lookups and the symbols they reference. The
// compiler's per-file scope and parser are released before the first draw.
struct Program {
    Statistics stats;
    fs::path userConfig;
    std::unordered_map<string,Id> names;
    std::deque<Symbol> symbols{Symbol{}};
    std::vector<Expr> exprs{Expr{}};
    std::vector<Transfer> transfers;
    std::vector<Address> textureChecks;
    std::vector<Iteration> iterations;
    std::unordered_map<Id,SkeletonLayout> skeletons;
    std::vector<SkeletonImport> imports;
    std::vector<Shape> shapes;
    std::vector<Proportions> proportions;
    std::unordered_set<uint64_t> computeExtents;
    std::vector<std::array<Id,5>> args;
    std::unordered_map<Id,List> lists;
    std::unordered_map<Id,FrameLimit> copyLimits;
    std::vector<Id> constants,afterConstants,present,post;
    std::vector<std::pair<Id,unsigned>> legacyUidFlags;
    std::unordered_map<Id,Decl> declarations;
    std::unordered_map<Id,Pool> pools;
    std::unordered_map<u32,std::vector<Trigger>> triggers;
    std::unordered_map<u32,std::vector<DrawRange>> ranges;
    std::vector<DrawRange> anyCount;
    std::vector<Key> keys;
    std::map<Id,Preset> presets;
    std::map<string,size_t> failures;
    std::vector<ShaderRule> patches;
    std::vector<ShaderPredicate> predicates;
    std::vector<NativeMenu> menus;
    std::vector<Id> menuCommands;
    std::vector<MaterialRule> materials;
    struct { Id mask{},alpha{},channel{},invert{},kind{}; } translucency;

    Id intern(string n) {
        auto [it,added]=names.try_emplace(n,Id(symbols.size()));
        if (added) symbols.push_back({std::move(n)});
        return it->second;
    }
    Id expr(Expr e) { exprs.push_back(e); return Id(exprs.size()-1); }
};
} // namespace ef::script
