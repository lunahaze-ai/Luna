#include "recording/RecordingFile.h"

#include <shellapi.h>
#include <shlobj.h>
#include <wchar.h>

namespace luna {
namespace {

constexpr int kMaxAttempts = 1000;

bool exists(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

std::wstring withSuffix(const std::wstring& stem, int attempt) {
    return attempt == 0 ? stem : stem + L"_" + std::to_wstring(attempt + 1);
}

// Windows reserves these names in every folder, with any extension.
bool isDeviceName(const std::wstring& name) {
    const std::wstring stem = name.substr(0, name.find(L'.'));
    for (const wchar_t* device : {L"CON", L"PRN", L"AUX", L"NUL"})
        if (!_wcsicmp(stem.c_str(), device)) return true;
    return stem.size() == 4 && (!_wcsnicmp(stem.c_str(), L"COM", 3) || !_wcsnicmp(stem.c_str(), L"LPT", 3)) && iswdigit(stem[3]);
}

}  // namespace

std::wstring cleanFileName(const std::wstring& typed) {
    constexpr size_t kMaxLength = 120;
    std::wstring name;
    for (const wchar_t c : typed) {
        if (c < 32 || c == 127 || wcschr(L"?*\"<>", c)) continue;
        name += wcschr(L"/\\:|", c) ? L'-' : c;
    }
    const auto trim = [&name] {
        name.erase(0, name.find_first_not_of(L' '));
        name.erase(name.find_last_not_of(L" .") + 1);
    };
    trim();
    for (const wchar_t* extension : {L".wmv", L".mp3"})
        if (name.size() >= 4 && !_wcsicmp(name.c_str() + name.size() - 4, extension)) name.resize(name.size() - 4);
    if (name.size() > kMaxLength) name.resize(kMaxLength);
    if (!name.empty() && IS_HIGH_SURROGATE(name.back())) name.pop_back();
    trim();
    return isDeviceName(name) ? L"_" + name : name;
}

HRESULT renameRecording(std::wstring& path, const std::wstring& typed) {
    const std::wstring name = cleanFileName(typed);
    if (name.empty()) return HRESULT_FROM_WIN32(ERROR_INVALID_NAME);
    const std::wstring target = path.substr(0, path.find_last_of(L'\\') + 1) + name + path.substr(path.find_last_of(L'.'));
    if (!exists(path)) return HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
    if (target == path) return S_FALSE;
    if (!MoveFileExW(path.c_str(), target.c_str(), 0)) return HRESULT_FROM_WIN32(GetLastError());
    path = target;
    return S_OK;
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
