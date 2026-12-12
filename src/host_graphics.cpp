// The EFMI importer slot shares the basename of the Windows graphics
// library. The login UI imports these functions even in a Vulkan game.
#include <windows.h>
#include <d3d11.h>
#include <string>

namespace {
HMODULE host_graphics() {
    static HMODULE system=[]() -> HMODULE {
        wchar_t dir[MAX_PATH];
        UINT size=GetSystemDirectoryW(dir,MAX_PATH);
        if (!size || size>=MAX_PATH) return nullptr;
        const auto path=std::wstring(dir,size)+L"\\d3d11.dll";
        // The absolute path distinguishes the OS library from this module.
        return LoadLibraryExW(path.c_str(),nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    }();
    return system;
}
}

extern "C" HRESULT WINAPI HostCreateDevice(
    IDXGIAdapter *adapter,D3D_DRIVER_TYPE type,HMODULE software,UINT flags,
    const D3D_FEATURE_LEVEL *levels,UINT count,UINT sdk,ID3D11Device **device,
    D3D_FEATURE_LEVEL *level,ID3D11DeviceContext **context) {
    static auto create=reinterpret_cast<PFN_D3D11_CREATE_DEVICE>(
        GetProcAddress(host_graphics(),"D3D11CreateDevice"));
    if (!create || create==&HostCreateDevice) return HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
    return create(adapter,type,software,flags,levels,count,sdk,device,level,context);
}

extern "C" HRESULT WINAPI HostCreateDeviceAndSwapChain(
    IDXGIAdapter *adapter,D3D_DRIVER_TYPE type,HMODULE software,UINT flags,
    const D3D_FEATURE_LEVEL *levels,UINT count,UINT sdk,const DXGI_SWAP_CHAIN_DESC *desc,
    IDXGISwapChain **swapchain,ID3D11Device **device,D3D_FEATURE_LEVEL *level,
    ID3D11DeviceContext **context) {
    static auto create=reinterpret_cast<PFN_D3D11_CREATE_DEVICE_AND_SWAP_CHAIN>(
        GetProcAddress(host_graphics(),"D3D11CreateDeviceAndSwapChain"));
    if (!create || create==&HostCreateDeviceAndSwapChain) return HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
    return create(adapter,type,software,flags,levels,count,sdk,desc,swapchain,device,level,context);
}
