#include <windows.h>
#include <filesystem>

bool start_runtime(HMODULE loader, const std::filesystem::path &base);

// The launcher's existing import slot requires this entry point.
extern "C" __declspec(dllexport) LRESULT CALLBACK CBTProc(int code, WPARAM w, LPARAM l) {
    return CallNextHookEx(nullptr, code, w, l);
}

static DWORD WINAPI start(void *module) {
    try {
        wchar_t path[32768];
        const auto n = GetModuleFileNameW(static_cast<HMODULE>(module), path, std::size(path));
        if (n && n < std::size(path)) {
            auto loader = LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
            start_runtime(loader, std::filesystem::path(path).parent_path());
        }
    } catch (...) {
        OutputDebugStringW(L"EF-Vulkan-Libs could not start");
    }
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID) {
    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    wchar_t exe[MAX_PATH];
    DWORD length = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (!length || length >= MAX_PATH) return TRUE;
    const auto *last = wcsrchr(exe, L'\\');
    if (!last || _wcsicmp(last + 1, L"Endfield.exe")) return TRUE;
    HMODULE self;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(module), &self)) return FALSE;
    const auto thread = CreateThread(nullptr, 0, start, module, 0, nullptr);
    if (thread) CloseHandle(thread);
    return TRUE;
}
