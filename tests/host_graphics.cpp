#include <windows.h>
#include <d3d11.h>
#include <iostream>

int wmain(int argc,wchar_t **argv) {
    if (argc!=2) return 1;
    auto dll=LoadLibraryExW(argv[1],nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dll || !GetProcAddress(dll,"CBTProc") || !GetProcAddress(dll,"D3D11CreateDeviceAndSwapChain")) return 2;
    auto create=reinterpret_cast<PFN_D3D11_CREATE_DEVICE>(GetProcAddress(dll,"D3D11CreateDevice"));
    if (!create) return 3;
    ID3D11Device *device{};
    ID3D11DeviceContext *context{};
    auto result=create(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&context);
    if (FAILED(result) || !device || !context) {
        std::cerr<<"Windows graphics test failed: "<<std::hex<<result<<'\n';
        return 4;
    }
    context->Release();
    device->Release();
    FreeLibrary(dll);
    return 0;
}
