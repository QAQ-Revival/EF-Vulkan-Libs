#include "rules.h"
#include "script.h"
#include <iostream>

int wmain(int argc, wchar_t **argv) {
    if ((argc != 2 && argc != 3) || !std::filesystem::is_directory(argv[1])) {
        std::cerr << "Supply the path to an EFMI Mods directory.\n";
        return 2;
    }
    auto p = ef::load(argv[1]);
    ef::Scripts vm;
    vm.load(argv[1]);
    vm.present();
    if (argc==3 && std::wstring_view(argv[2])==L"--probe") {
        auto make=[](int bytes,ef::u32 stride) {
            ef::View v{std::make_shared<ef::Data>()};
            v.data->bytes.resize(bytes);
            v.data->stride=stride;
            v.original=0;
            return v;
        };
        const auto cb=make(65536,16), bones=make(262144,16);
        auto words=reinterpret_cast<ef::u32 *>(cb.data->bytes.data());
        words[20]=1536; words[21]=4096;
        ef::Input input;
        input.width=1920; input.height=1080; input.vsSize[2]=4091;
        input.resolve=[&](std::string_view n)->ef::View {
            if(n=="vs-cb2" || n=="ps-cb2") return cb;
            if(n=="vs-t0") return bones;
            return {};
        };
        for (unsigned pass=0;pass<4;++pass) {
            size_t errors=0, changed=0, emitted=0, skips=0;
            for(auto &[hash,selectors]:p.pending) for(auto &t:selectors) {
                input.hash=hash; input.count=t.count; input.first=t.first.value_or(0);
                auto plan=vm.execute(input);
                errors+=plan.failed;
                skips+=plan.skip && plan.draws.empty();
                emitted+=plan.draws.size();
                changed+=std::any_of(plan.draws.begin(),plan.draws.end(),[](auto &d){return d.slots.ib.data && !d.slots.ib.data->file.empty();});
            }
            vm.present();
            std::cout << "Simulated pass " << pass << ": " << emitted << " draws, " << changed << " custom IB plans, "
                      << skips << " skips, " << errors << " failed\n";
        }
    }
    auto &s=vm.stats();
    std::cout << "Program: " << s.files << " files, " << s.actions << " commands, " << s.selectors
              << " IB selectors, " << s.callbacks << " callbacks, " << s.invalid << " uncompiled, "
              << s.errors << " execution failures\n" << vm.diagnostics(22);
    size_t hide = 0, mesh = 0;
    for (const auto &[_, rules] : p.by_hash) {
        for (auto &rule : rules) {
            if (rule.replacement) ++mesh;
            else ++hide;
        }
    }
    size_t filters = 0, callbacks = 0;
    for (const auto &[_, tests] : p.pending) for (auto &test : tests) {
        ++filters;
        if (test.callback) ++callbacks;
    }
    std::cout << "Static TextureOverride sections: " << hide << " skips, " << mesh
              << " mesh replacements, " << p.ignored << " unsupported. Distinct hashes: "
              << p.by_hash.size() << ".\nPending selectors: " << filters
              << " including " << callbacks << " EFMI callbacks.\n";
}
