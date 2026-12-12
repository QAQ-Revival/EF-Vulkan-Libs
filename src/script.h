#pragma once
#include "rules.h"
#include <array>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>

namespace ef {
using Bytes = std::vector<unsigned char>;
struct Texture;
struct ImagePixels;

// Views of game data live only for the current draw. A reference retained
// by a script owns its bytes, including snapshots used by a later draw.
struct Data {
    std::shared_ptr<Texture> texture;
    std::filesystem::path file;
    // Script aliases follow this object. Draws pin one snapshot per version,
    // sharing its backing storage until the next write through any alias.
    std::shared_ptr<Bytes> bytes;
    // Bytes from this point to the end are known to be zero. Arbitrary
    // writes and file loads have no such guarantee.
    size_t zeroFrom=SIZE_MAX;
    std::shared_ptr<Data> recorded;
    std::string format;
    // Borrow mapped bytes under the recording registry lock. No pointer
    // to game memory is retained when that lock is released.
    std::function<std::span<const unsigned char>()> mapped;
    // A null destination only checks whether this game view is current.
    std::function<bool(ImagePixels *)> gamePixels;
    std::function<float()> filterLookup;
    u32 identity{};
    uint64_t imageViewSerial{};
    uint64_t bufferSerial{},bindingOffset{};
    void identify_game_view(uint64_t serial, uint64_t offset=0, uint64_t size=0);
    u32 stride{}, sourceStride{}, width{}, height{}, mips=1;
    uint64_t revision{};
    std::unordered_map<u32,std::shared_ptr<Data>> converted;
    bool image{},opaqueBlank{},fileInspected{};
    bool load();
    void dimensions();
    void before_write();
};
struct View {
    std::shared_ptr<Data> data;
    size_t offset{}, length{};
    int16_t original = -1;
    uint16_t viewFormat{};
    float filter{};
    explicit operator bool() const { return data || original >= 0; }
    size_t size() const;
    u32 index_width() const {
        if (!data) return 0;
        if (data->format=="r16_uint") return 2;
        if (data->format=="r32_uint") return 4;
        return data->stride==2 || data->stride==4?data->stride:0;
    }
    std::span<const unsigned char> read() const;
    std::span<unsigned char> write() const;
    View copy() const;
    View record() const;
    View repack(u32 stride) const;
    bool operator==(const View &) const = default;
};
// The EFMI instance record is queried for position, bone indices and
// finally copied to a replacement CB during the same indexed draw.
struct InstanceWindow {
    static constexpr size_t size=256;
    std::shared_ptr<Data> source;
    size_t offset{};
    std::array<unsigned char,size> bytes;
    std::span<const unsigned char> read(const View &region);
};
struct Slots {
    View ib;
    std::array<View, 16> vb{}, vsCB{}, psCB{};
    std::array<View, 128> vs{}, ps{};
    bool wideBlend{};
};
// Scripts address a dense register file. An emitted draw only needs the
// resources actually referenced by that draw.
struct DrawSlots {
    enum Stage { VertexConstants, PixelConstants, VertexViews, PixelViews };
    static int16_t source_slot(Stage stage,u32 slot) {
        constexpr int16_t bases[]{32,48,64,192};
        return int16_t(bases[stage]+slot);
    }
    static bool changed(const View &v,Stage stage,u32 slot) {
        return v.data && (v.original!=source_slot(stage,slot) || v.offset);
    }
    struct Binding { Stage stage; u32 slot; View view; };
    View ib;
    std::array<View,16> vb{};
    std::vector<Binding> bindings;
    bool wideBlend{};
    DrawSlots(const Slots &slots);
    void bind(Stage stage,u32 slot,const View &value);
    const View &get(Stage stage,u32 slot) const;
};
struct Compute {
    std::array<View, 16> cb{}, uav{};
    std::array<View, 128> inputs{};
    std::array<float, 256*4> params{};
    std::array<u32,3> groups{};
};
using Dispatch = std::function<bool(const std::filesystem::path &, Compute &)>;
struct Input {
    u32 hash{}, count{}, first{}, instances = 1, start{}, number{};
    int base{};
    u32 width = 1, height = 1;
    std::array<u32, 16> vsSize{}, psSize{};
    struct Stage {
        std::array<u32,128> type{},stride{},dimension{};
        std::array<u32,16> cbType{};
    };
    Stage vertex,pixel;
    std::array<u32, 128> imageHashes{};
    std::array<int,3> materials{-1,-1,-1};
    u32 pixelViews{};
    float vertexFilter=-1, pixelFilter=-1;
    u32 outputs{};
    bool depth{};
    int targetWidth{},targetHeight{};
    std::function<View(std::string_view)> resolve;
};
struct Packet {
    DrawSlots slots;
    Draw draw;
    u32 instances{}, start{};
    std::shared_ptr<std::array<float,1024>> params;
};
struct Output {
    std::vector<Packet> draws;
    bool matched{}, skip{}, failed{};
    std::string reason;
    bool missingTexture{};
};
struct Statistics {
    size_t files{}, sections{}, actions{}, overrides{}, selectors{}, callbacks{}, shaders{}, keys{}, invalid{};
    uint64_t instructions{}, dispatches{}, matches{}, errors{}, keyActivations{},coreNs{},missingTextures{};
};
struct ShaderRule {
    struct Step { std::string search,replace; };
    std::string name,pattern,temporaries,declarations;
    std::vector<Step> steps;
};
struct Frame {
    float time{}, cursorX{}, cursorY{};
    u32 width{}, height{};
    std::function<bool(std::string_view)> pressed;
    float dpi=96;
};
struct OverlayItem {
    std::filesystem::path vertex,pixel;
    View image;
    std::array<float,1024> params;
    u32 count{},start{};
    u32 textInstances{};
};
class Scripts {
    struct Impl;
    std::unique_ptr<Impl> impl;
public:
    Scripts();
    ~Scripts();
    Scripts(Scripts &&) noexcept;
    Scripts &operator=(Scripts &&) noexcept;
    void load(const std::filesystem::path &mods);
    void set_dispatch(Dispatch run);
    std::vector<std::filesystem::path> compute_files() const;
    bool reads_game_texture(u32 width,u32 height) const;
    void present(const Frame &frame = {});
    const std::vector<OverlayItem> &overlay() const;
    const std::vector<ShaderRule> &shader_rules() const;
    bool persist(const std::filesystem::path &path);
    bool interested(u32 hash, u32 count, u32 first,int base=0) const;
    float filter(u32 hash, u32 count, u32 first, u32 format=0) const;
    float material_filter(bool shadow) const;
    bool wants_draw(u32 count,u32 first,int base) const;
    Output execute(const Input &draw);
    const Statistics &stats() const;
    std::string diagnostics(size_t limit = 6) const;
    float value(std::string name) const;
    bool defined(std::string name) const;
};
bool core_dispatch(const std::filesystem::path &source, Compute &cs,InstanceWindow *window=nullptr);
}
