#include "rules.h"
#include <fstream>
#include <iostream>

namespace fs = std::filesystem;
#define CHECK(x) do { if (!(x)) { std::cerr << "Check failed at " << __LINE__ << ": " #x "\n"; return 1; } } while (0)
int main() {
    CHECK(ef::crc32c("123456789", 9) == 0xe3069283);
    fs::path root = "fixtures";
    fs::create_directories(root / "DISABLED-sample");
    std::ofstream(root / "DISABLED-sample/a.ini") << "[TextureOverrideA]\nhash=12345678\nhandling=skip\n";
    std::ofstream(root / "a.ini") << "[TextureOverrideA]\nhash=12345678\nhandling=skip\n";
    std::ofstream(root / "mesh.ib") << "012345";
    std::ofstream(root / "a.vkini") <<
        "\xef\xbb\xbf[TextureOverrideMesh]\r\nhash = AABBCCDD ; comment\n"
        "match_index_count = 9\nmatch_first_index = 3\nhandling=skip\nib=ResourceMesh\ndrawindexed=3, 0, -1\n"
        "[ResourceMesh]\nfilename=mesh.ib\nformat=DXGI_FORMAT_R16_UINT\n"
        "[TextureOverrideUnsupported]\nhash=01234567\nmatch_index_count=6\nmatch_first_index=3\nif $enabled\n"
        "CommandList\\EFMIv1\\Callback_Component_DrawCustom = ref CommandListMesh\nhandling=skip\nendif\n"
        "[TextureOverrideMissing]\nhash=23456789\nhandling=skip\nib=ResourceOther\ndrawindexed=3,0,0\n"
        "[TextureOverrideSkip]\nhash=90abcdef\nmatch_index_count=18\nhandling=skip\n";
    auto p = ef::load(root);
    CHECK(!p.interested(12) && p.interested(9));
    CHECK(p.by_hash.size() == 2 && p.ignored == 2);
    CHECK(p.interested(6) && !p.match(0x01234567, 6, 3));
    CHECK(!p.pending_match(0x01234567, 6, 0) && !p.pending_match(0x01234567, 7, 3));
    CHECK(p.pending_match(0x01234567, 6, 3) && p.pending_match(0x01234567, 6, 3)->callback);
    CHECK(!p.match(0xaabbccdd, 9, 0) && !p.match(0xaabbccdd, 8, 3));
    auto *r = p.match(0xaabbccdd, 9, 3);
    CHECK(r && r->bindings.size() == 1 && r->bindings[0].stride == 2 && r->replacement->base == -1);
    CHECK(p.match(0x90abcdef, 18, 0)->skip);
    p.by_hash[0x90abcdef].push_back(*p.match(0x90abcdef, 18, 0));
    CHECK(!p.match(0x90abcdef, 18, 0));
    return 0;
}
