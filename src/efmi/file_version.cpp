#include "file_version.h"
#include <windows.h>
#include <winioctl.h>
#include <cstddef>

namespace ef {
namespace {
// A same-size write can share a clock tick with its predecessor. Without
// a journal sequence, re-read the file rather than assuming it is current.
USN change_number(HANDLE file) {
    READ_FILE_USN_DATA versions{2,3};
    struct {USN_RECORD_UNION record; WCHAR tail[MAX_PATH];} data{};
    DWORD count{};
    if (!DeviceIoControl(file,FSCTL_READ_FILE_USN_DATA,&versions,sizeof(versions),
                         &data,sizeof(data),&count,nullptr)) return 0;
    if (count>=offsetof(USN_RECORD_V2,FileName) && data.record.Header.MajorVersion==2) return data.record.V2.Usn;
    if (count>=offsetof(USN_RECORD_V3,FileName) && data.record.Header.MajorVersion==3) return data.record.V3.Usn;
    return 0;
}
}
FileVersion file_version(const std::filesystem::path &file) {
    auto handle=CreateFileW(file.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_DELETE,
                            nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (handle==INVALID_HANDLE_VALUE) return {};
    BY_HANDLE_FILE_INFORMATION info{};
    FILE_BASIC_INFO times{};
    const bool ok=GetFileInformationByHandle(handle,&info) &&
                  GetFileInformationByHandleEx(handle,FileBasicInfo,&times,sizeof(times));
    const auto usn=ok?change_number(handle):0;
    CloseHandle(handle);
    if (usn<=0 || (info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)) return {};
    return {info.dwVolumeSerialNumber,uint64_t(info.nFileIndexHigh)<<32|info.nFileIndexLow,
            uint64_t(info.nFileSizeHigh)<<32|info.nFileSizeLow,uint64_t(times.CreationTime.QuadPart),
            uint64_t(times.LastWriteTime.QuadPart),uint64_t(times.ChangeTime.QuadPart),uint64_t(usn)};
}
}
