#include "temporary_capture.h"
#include <array>
#include <windows.h>

namespace ef::vk {
namespace {
struct OpenRequest {
    HANDLE handle;
    BY_HANDLE_FILE_INFORMATION info{};
    OpenRequest(const std::filesystem::path &path,DWORD access)
        :handle(CreateFileW(path.c_str(),GENERIC_READ|access,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                            FILE_FLAG_OPEN_REPARSE_POINT,nullptr)) {}
    ~OpenRequest(){if (handle!=INVALID_HANDLE_VALUE) CloseHandle(handle);}
    std::uint64_t identity() const {
        return (std::uint64_t(info.nFileIndexHigh)<<32)|info.nFileIndexLow;
    }
    bool matches(std::string_view expected) {
        if (handle==INVALID_HANDLE_VALUE || !GetFileInformationByHandle(handle,&info) ||
            !identity() || info.nNumberOfLinks!=1 || info.nFileSizeHigh || info.nFileSizeLow!=expected.size() ||
            (info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_READONLY)))
            return false;
        std::array<char,4096> data;
        DWORD read{};
        return !expected.empty() && expected.size()<=data.size() &&
            ReadFile(handle,data.data(),DWORD(data.size()),&read,nullptr) && read==expected.size() &&
            std::string_view(data.data(),read)==expected;
    }
};
}

bool TemporaryCapture::arm(const std::filesystem::path &path,std::string_view original) {
    if (path.filename()!=L"ef-vulkan-hunting.ini") return false;
    OpenRequest current(path,0);
    if (!current.matches(original)) return false;
    file=path;bytes=original;id=current.identity();volume=current.info.dwVolumeSerialNumber;
    return true;
}

bool TemporaryCapture::consume() const noexcept {
    if (!id) return false;
    OpenRequest current(file,DELETE);
    if (!current.matches(bytes) || current.identity()!=id || current.info.dwVolumeSerialNumber!=volume) return false;
    FILE_DISPOSITION_INFO disposition{TRUE};
    return SetFileInformationByHandle(current.handle,FileDispositionInfo,&disposition,sizeof(disposition))!=FALSE;
}
} // namespace ef::vk
