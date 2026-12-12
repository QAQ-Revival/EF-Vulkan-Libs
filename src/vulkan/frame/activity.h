#pragma once
#include "script/scripts.h"
#include <windows.h>
#include <bit>

namespace ef {
// Shared QAQR activity protocol. The reader verifies the version, generation
// and count and accepts only a stable, even publication sequence.
class Activity {
    HANDLE handle{};
    DWORD *words{};
    std::vector<std::string> names;
    float next{};
public:
    ~Activity() {close();}
    void close() {
        if(words) UnmapViewOfFile(words);
        if(handle) CloseHandle(handle);
        handle=nullptr;words=nullptr;
        names.clear();next=0;
    }
    void configure(const Scripts &scripts) {
        close();
        const float value=scripts.value("$\\qaqm\\activity\\token");
        if (!(value>=1 && value<=0xffffff) || value!=float(DWORD(value))) return;
        for(size_t i=0;i<4096;++i) {
            auto name="$\\qaqm\\activity\\m"+std::to_string(i);
            if (!scripts.defined(name)) break;
            names.push_back(std::move(name));
        }
        if (names.empty()) return;
        wchar_t key[64]{};
        swprintf_s(key,L"Local\\QAQR.Activity.v1.%u",unsigned(value));
        const DWORD bytes=DWORD(names.size()+6)*sizeof(DWORD);
        handle=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,bytes,key);
        if (!handle) return;
        words=static_cast<DWORD *>(MapViewOfFile(handle,FILE_MAP_WRITE,0,0,bytes));
        if (!words) {close();return;}
        auto seq=reinterpret_cast<volatile LONG *>(words+2);
        InterlockedExchange(seq,1);
        words[0]=0x31524151;words[1]=1;words[3]=DWORD(value);words[4]=0;words[5]=DWORD(names.size());
        std::fill_n(words+6,names.size(),0u);
        InterlockedExchange(seq,2);
    }
    void publish(const Scripts &scripts,float time) {
        if(!words || time<next) return;
        next=time+.25f;
        auto seq=reinterpret_cast<volatile LONG *>(words+2);
        InterlockedIncrement(seq);
        words[4]=std::bit_cast<DWORD>(time);
        for(size_t i=0;i<names.size();++i) words[i+6]=std::bit_cast<DWORD>(scripts.value(names[i]));
        InterlockedIncrement(seq);
    }
};
}
