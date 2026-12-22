#include "recording/RecordingFile.h"

#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wchar.h>

namespace luna {
namespace {

constexpr int kMaxAttempts = 1000;

bool exists(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

std::wstring withSuffix(const std::wstring& stem, int attempt) {
    return attempt == 0 ? stem : stem + L"_" + std::to_wstring(attempt + 1);
}

}  // namespace

HRESULT moveRecording(HWND owner, const std::wstring& from, const std::wstring& to) {
    if (from == to) return S_OK;
    if (MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING)) return S_OK;
    if (GetLastError() != ERROR_NOT_SAME_DEVICE) return HRESULT_FROM_WIN32(GetLastError());

    const size_t slash = to.find_last_of(L'\\');
    ComPtr<IFileOperation> operation;
    ComPtr<IShellItem> file, folder;
    LUNA_CHECK(CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&operation)));
    LUNA_CHECK(operation->SetOperationFlags(FOF_NOCONFIRMATION | FOF_NOERRORUI));
    LUNA_CHECK(operation->SetOwnerWindow(owner));
    LUNA_CHECK(SHCreateItemFromParsingName(from.c_str(), nullptr, IID_PPV_ARGS(&file)));
    LUNA_CHECK(SHCreateItemFromParsingName(to.substr(0, slash + 1).c_str(), nullptr, IID_PPV_ARGS(&folder)));
    LUNA_CHECK(operation->MoveItem(file.Get(), folder.Get(), to.c_str() + slash + 1, nullptr));
    LUNA_CHECK(operation->PerformOperations());
    BOOL aborted = FALSE;
    operation->GetAnyOperationsAborted(&aborted);
    if (aborted) return HRESULT_FROM_WIN32(ERROR_CANCELLED);
    return exists(to) && !exists(from) ? S_OK : E_FAIL;
}

HRESULT recycle(const std::wstring& path) {
    if (!exists(path)) return S_OK;
    const std::wstring list = path + L'\0';  // a list of names, ended by an empty one
    SHFILEOPSTRUCTW operation{};
    operation.wFunc = FO_DELETE;
    operation.pFrom = list.c_str();
    operation.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_WANTNUKEWARNING | FOF_SILENT | FOF_NOERRORUI;
    SHFileOperationW(&operation);  // its result codes are not Windows errors
    return exists(path) ? HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION) : S_OK;
}

HRESULT createFolders(const std::wstring& path) {
    const int error = SHCreateDirectoryExW(nullptr, path.c_str(), nullptr);
    if (error == ERROR_SUCCESS) return S_OK;
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY)) return S_OK;
    return HRESULT_FROM_WIN32(error);
}

uint64_t freeSpace(const std::wstring& folder) {
    ULARGE_INTEGER available{};
    return GetDiskFreeSpaceExW(folder.c_str(), &available, nullptr, nullptr) ? available.QuadPart : UINT64_MAX;
}

HRESULT RecordingFile::create(const std::wstring& folder, const wchar_t* extension) {
    LUNA_CHECK(createFolders(folder));
    folder_ = folder;
    extension_ = extension;
    if (folder_.back() != L'\\') folder_ += L'\\';
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t stem[64];
    swprintf_s(stem, L"Luna_%04u-%02u-%02u_%02u-%02u-%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    for (int i = 0; i < kMaxAttempts; ++i) {
        stem_ = withSuffix(stem, i);
        temporary_ = folder_ + stem_ + L".recording" + extension_;
        final_ = folder_ + stem_ + extension_;
        if (!exists(temporary_) && !exists(final_)) return S_OK;
    }
    return HRESULT_FROM_WIN32(ERROR_FILE_EXISTS);
}

HRESULT RecordingFile::commit() {
    DWORD error = ERROR_SUCCESS;
    for (int i = 0; i < kMaxAttempts; ++i) {
        final_ = folder_ + withSuffix(stem_, i) + extension_;
        if (MoveFileExW(temporary_.c_str(), final_.c_str(), 0)) return S_OK;
        error = GetLastError();
        if (error != ERROR_ALREADY_EXISTS && error != ERROR_FILE_EXISTS) break;
    }
    return HRESULT_FROM_WIN32(error);
}

void RecordingFile::discard() { DeleteFileW(temporary_.c_str()); }

}  // namespace luna
