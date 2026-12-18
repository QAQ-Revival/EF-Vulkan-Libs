#pragma once
#include "script/program.h"
#include "entries.h"
#include <stop_token>

namespace ef::script {
struct Section { string name; std::vector<string> lines; };
struct File {
    string ns;
    fs::path dir;
    std::vector<Section> sections;
    bool native{};
    std::optional<bool> enabled=true;
    bool nativePackage{};
    string package; // Manifest folder relative to Mods, lower case with '/'.
    const ProportionSections *proportionSections{};
};
File read_file(const fs::path &path,const fs::path &base,const JoinedEntries &joined);
bool graphics_state(SV key);
std::optional<MaskRule> mask_rule(const ShaderRule &rule,SV replacement);
std::optional<FadeRule> fade_rule(const ShaderRule &rule,SV replacement);
std::optional<NormalGate> normal_gate(const ShaderRule &rule,SV replacement);
std::optional<SingleRule> single_rule(const ShaderRule &rule,SV replacement);
bool material_operations(const Section &,const MaterialRule &,size_t checks,size_t redirects);
std::optional<MaterialRule> material_rule(const ShaderRule &rule,SV replacement,const Section &instructions);
std::optional<VertexSignature> vertex_signature(SV pattern);

class Compiler {
public:
    explicit Compiler(Program &output) : program(output) {}
    void load(const fs::path &mods,std::stop_token stop={});
    static std::optional<bool> include_condition(SV expression);
    static string check_native(const fs::path &root,const std::vector<fs::path> &paths,MaterialFeatures features,
                               const JoinedEntries &joined);
private:
    Program &program;
    fs::path root;
    std::unordered_map<string,Id> locals;
    string space;
    bool native{};
    u32 pack{};
    bool expandedDraw{};
    const std::set<string> *proportionScope{};
    std::unordered_map<const string *,unsigned> uidSkips;
    // An IB-only command list may precede the buffer rules it will call.
    std::vector<ShaderPredicate> indexChecks;
    struct Parser;
    Id resolve(const string &n);
    Id expression(SV text);
    Address address(string text,bool ranges=false);
    Id arguments(SV text);
    Instruction indirect_command(SV key,SV value);
    Instruction clear_command(string text,bool window);
    Instruction material_command(SV key,string value);
    void compile(Id id,const Section &section,const fs::path &dir,bool after=false);
    void graphics_pass(List &list,const Section &section,const fs::path &dir);
    void load_skeleton(const Section &section);
    void weight_map(SkeletonLayout &layout,string value);
    void check_weights(const SkeletonLayout &layout) const;
    void load_menu(const File &file,const Section &section);
    Instruction palette_command(bool draw,SV value,const fs::path &dir);
    void check_menu_commands() const;
    Instruction import_skeleton(SV value);
    Instruction identity_query(SV value,bool route);
    Instruction load_shape(SV value,SV kind);
    Instruction load_proportions(bool head,SV value);
    void check_skeletons() const;
    void load_file(const File &file);
    void init_translucency(const File &file);
    Instruction translucent_draw(SV value);
    void load_shader_rules(const File &file);
    void load_shader_override(const Section &section,Id key,const fs::path &dir);
    void register_material(const File &file,const Section &actions,MaterialRule material);
    void merge_material(const File &file,const Section &actions,MaterialRule material,size_t firstRoute,size_t firstPatch);
    void load_routing(const File &file,const Section &actions,float filter,const string &routing);
    void load_resource(const Section &section,const fs::path &dir);
    void load_pool(const Section &section);
    void load_key(const Section &section,Id key,const fs::path &dir);
    void load_override(const Section &section,Id key,const fs::path &dir);
    void find_compute_inputs();
    void find_iterations();
    void link_phases();
};
} // namespace ef::script
