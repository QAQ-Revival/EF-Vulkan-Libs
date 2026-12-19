#include "shader/postfx.h"
#include "shader/postfx_scene.h"
#include "postfx_scene_fixture.h"
#include <spirv-tools/libspirv.hpp>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>

#define CHECK(x) do { if (!(x)) {std::cerr<<"Failure line "<<__LINE__<<": " #x "\n";return 1;} } while(0)

namespace {
namespace fs=std::filesystem;
using namespace scene_fixture;

std::string variant(std::string text,std::string_view from,std::string_view to) {
    for (auto at=text.find(from);at!=text.npos;at=text.find(from,at+to.size())) text.replace(at,from.size(),to);
    return text;
}

std::vector<uint32_t> assemble(const std::string &text) {
    std::vector<uint32_t> words;
    spvtools::SpirvTools tools(SPV_ENV_VULKAN_1_1);
    if (!tools.Assemble(text,&words) || !tools.Validate(words)) throw std::runtime_error("invalid fixture");
    return words;
}

std::vector<uint32_t> read(const fs::path &file) {
    std::ifstream in(file,std::ios::binary|std::ios::ate);
    std::vector<uint32_t> words(in?size_t(in.tellg())/4:0);
    in.seekg(0);
    in.read(reinterpret_cast<char *>(words.data()),std::streamsize(words.size()*4));
    return words;
}

unsigned changed(const std::vector<uint32_t> &a,const std::vector<uint32_t> &b) {
    if (a.size()!=b.size()) return UINT32_MAX;
    unsigned n=0;
    for (size_t i=0;i<a.size();++i) n+=a[i]!=b[i];
    return n;
}

// The four final-pass programs seen in captures. Any other program in the
// folders must be left alone.
const std::set<std::string> known{"42ff0e60d8d424de","077b5442bfb2fcc1","c5b4b0aa36092f77","edfba2b5bc19d849"};

int captured(const fs::path &folder,unsigned &found,unsigned &files) {
    for (const auto &entry:fs::directory_iterator(folder)) {
        if (entry.path().extension()!=".spv") continue;
        ++files;
        const auto words=read(entry.path());
        const auto name=entry.path().filename().string();
        const auto hash=name.substr(0,16);
        const auto edit=ef::postfx_scene(words);
        if (!known.contains(hash)) {
            if (!edit.words.empty()) std::cerr<<"Unexpected "<<name<<'\n';
            CHECK(edit.words.empty());
            continue;
        }
        ++found;
        if (edit.words.empty()) std::cerr<<name<<" rejected="<<edit.rejected<<'\n';
        CHECK(!edit.words.empty() && edit.lutSet==3 && edit.lutBinding==2 && changed(words,edit.words)==4);
        // With the radial blur removed, the scene twin follows the game's twin.
        const auto blur=ef::postfx_edit(words);
        if (blur.effect==ef::Postfx::None) continue;
        const auto stacked=ef::postfx_scene(blur.words);
        CHECK(!stacked.words.empty() && stacked.lutSet==3 && stacked.lutBinding==2 && changed(blur.words,stacked.words)==4);
    }
    return 0;
}

std::vector<std::string> split(const std::string &line) {
    std::vector<std::string> out;
    std::stringstream in(line);
    for (std::string cell;std::getline(in,cell,'\t');) out.push_back(cell);
    if (!line.empty() && line.back()=='\t') out.emplace_back();
    return out;
}

// tests/postfx_scene --corpus <folder with variants.tsv and vk\>. Counts what
// the edit accepts per final-pass pass and fails on any other shader accepted.
int corpus(const fs::path &root) {
    std::ifstream table(root/"variants.tsv");
    if (!table) {std::cout<<"Postfx scene corpus missing, skipped\n";return 0;}
    std::string line;
    std::getline(table,line);
    const auto header=split(line);
    auto column=[&](std::string_view name) {
        for (size_t i=0;i<header.size();++i) if (header[i]==name) return i;
        throw std::runtime_error("variants.tsv column");
    };
    const auto shaderAt=column("shader"),passAt=column("pass_name"),fileAt=column("fs_file");
    constexpr std::string_view uber="HGRP/PostProcessing/UberPost";
    std::map<std::pair<std::string,std::string>,std::map<std::string,unsigned>> counts;
    std::map<std::pair<uint32_t,uint32_t>,unsigned> luts;
    std::map<std::string,unsigned> outside;
    unsigned rows=0,stacked=0;
    while (std::getline(table,line)) {
        const auto cells=split(line);
        if (cells.size()<=fileAt) continue;
        ++rows;
        const auto &shader=cells[shaderAt];
        if (cells[fileAt].empty()) continue;
        const auto words=read(root/"vk"/cells[fileAt]);
        const auto edit=ef::postfx_scene(words);
        const std::string reason=edit.words.empty()?edit.rejected:"accepted";
        if (shader==uber || reason!="no-logc") ++counts[{shader,cells[passAt]}][reason];
        if (edit.words.empty()) continue;
        ++luts[{edit.lutSet,edit.lutBinding}];
        if (shader!=uber) ++outside[shader+" / "+cells[passAt]];
        const auto blur=ef::postfx_edit(words);
        if (blur.effect==ef::Postfx::None) continue;
        CHECK(!ef::postfx_scene(blur.words).words.empty());
        ++stacked;
    }
    for (const auto &[key,reasons]:counts) {
        std::cout<<key.first<<" / "<<key.second;
        for (const auto &[reason,n]:reasons) std::cout<<' '<<reason<<'='<<n;
        std::cout<<'\n';
    }
    std::cout<<"lut";
    for (const auto &[slot,n]:luts) std::cout<<' '<<slot.first<<'.'<<slot.second<<'='<<n;
    std::cout<<"\nrows="<<rows<<" stackedOnRadialBlur="<<stacked<<'\n';
    for (const auto &[name,n]:outside) std::cout<<"accepted outside the final pass: "<<name<<'='<<n<<'\n';
    CHECK(outside.empty());
    return 0;
}
}

int main(int argc,char **argv) {
    try {
        if (argc==3 && std::string_view(argv[1])=="--corpus") return corpus(argv[2]);
        const auto words=assemble(variant(source,"FINAL",encode));
        const auto edit=ef::postfx_scene(words);
        CHECK(!edit.words.empty() && edit.lutSet==3 && edit.lutBinding==2);
        // Three lanes now read the LogC input and alpha is the constant 1.
        CHECK(changed(words,edit.words)==4);
        // The written colour is no longer graded, so nothing more to edit.
        CHECK(ef::postfx_scene(edit.words).words.empty());
        auto rejected=[](const std::string &text) {return std::string(ef::postfx_scene(assemble(text)).rejected?
            ef::postfx_scene(assemble(text)).rejected:"accepted");};
        CHECK(rejected(variant(source,"FINAL",userLut))=="lut");
        CHECK(rejected(variant(source,"FINAL",flash))=="graded");
        CHECK(rejected(variant(variant(source,"FINAL",encode),"0.0479959994554519653320312","0.05"))=="logc-input");
        CHECK(rejected(variant(variant(source,"FINAL",encode),"5.555555820465087890625","5.5"))=="no-logc");
        // Optional folders of saved programs; a missing folder is skipped.
        unsigned found=0,files=0;
        for (int i=1;i<argc;++i) {
            if (!fs::is_directory(argv[i])) {std::cout<<"Skipped missing "<<argv[i]<<'\n';continue;}
            if (captured(argv[i],found,files)) return 1;
        }
        std::cout<<"Postfx scene: fixture edited and near misses rejected; captured files="<<files<<" final passes="<<found<<'\n';
    } catch (const std::exception &e) {
        std::cerr<<e.what()<<'\n';
        return 1;
    }
    return 0;
}
