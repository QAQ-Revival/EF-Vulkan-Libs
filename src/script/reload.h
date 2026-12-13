#pragma once
#include "scripts.h"

namespace ef {
// Only the frame thread calls this interface. Compilation reads files without
// access to the live VM, its GPU dispatcher, mapped buffers or pending writes.
class ScriptReload {
    struct Job;
    std::unique_ptr<Job> job;
    bool pending{};
public:
    enum class Status { Idle, Working, Ready, Failed };
    struct Build {
        std::vector<std::filesystem::path> shaders;
        double backgroundMs{};
        bool rulesChanged{};
    };
    ScriptReload();
    ~ScriptReload();
    bool active() const {return pending || bool(job);}
    Status poll(const std::filesystem::path &mods,bool request);
    bool activate(Scripts &current,Build &build);
    void discard();
    void close();
};
}
