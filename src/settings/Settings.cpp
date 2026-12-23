#include "settings/Settings.h"

#include <shlobj.h>

#include "recording/RecordingFile.h"

namespace luna {
namespace {

constexpr wchar_t kSection[] = L"Luna";
constexpr wchar_t kFolderKey[] = L"OutputDirectory";
constexpr wchar_t kScreenKey[] = L"Screen";
constexpr wchar_t kSoundKey[] = L"SoundOnly";
constexpr wchar_t kQualityKey[] = L"Quality";
constexpr wchar_t kNotifyKey[] = L"NotifyAfterSaving";
constexpr wchar_t kFloatingKey[] = L"FloatingStatus";
constexpr wchar_t kUpdateKey[] = L"AutoUpdate";
constexpr wchar_t kPlaceKey[] = L"FloatingStatusPlace";
constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kRunValue[] = L"Luna";
constexpr DWORD kMaxPath = 32768;

std::wstring knownFolder(REFKNOWNFOLDERID id) {
    PWSTR raw = nullptr;
    const HRESULT hr = SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &raw);
    const UniqueCoTask<wchar_t> path(raw);
    return SUCCEEDED(hr) ? std::wstring(raw) : std::wstring();
}

std::wstring portableIni() {
    const std::wstring exe = executablePath();
    return exe.substr(0, exe.find_last_of(L'\\') + 1) + L"Luna.ini";
}

std::wstring userIni() { return knownFolder(FOLDERID_LocalAppData) + L"\\Luna\\Luna.ini"; }

// Opens or creates the file for writing. New files get a UTF-16 byte order mark
// so that the profile API stores paths in any language.
bool prepare(const std::wstring& ini) {
    const UniqueHandle file(CreateFileW(ini.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                        OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (file.get() == INVALID_HANDLE_VALUE) return false;
    if (GetLastError() != ERROR_ALREADY_EXISTS) {
        const wchar_t mark = 0xFEFF;
        DWORD written = 0;
        WriteFile(file.get(), &mark, sizeof(mark), &written, nullptr);
    }
    return true;
}

std::wstring read(const std::wstring& ini, const wchar_t* key, const wchar_t* fallback) {
    std::wstring value(kMaxPath, L'\0');
    value.resize(GetPrivateProfileStringW(kSection, key, fallback, value.data(), kMaxPath, ini.c_str()));
    return value;
}

}  // namespace

std::wstring executablePath() {
    std::wstring path(kMaxPath, L'\0');
    path.resize(GetModuleFileNameW(nullptr, path.data(), kMaxPath));
    return path;
}

std::wstring defaultFolder() {
    const std::wstring videos = knownFolder(FOLDERID_Videos);
    return (videos.empty() ? knownFolder(FOLDERID_Profile) : videos) + L"\\Luna";
}

Settings loadSettings() {
    const std::wstring portable = portableIni();
    const std::wstring ini = GetFileAttributesW(portable.c_str()) != INVALID_FILE_ATTRIBUTES ? portable : userIni();
    Settings s;
    s.folder = read(ini, kFolderKey, L"");
    if (s.folder.empty()) s.folder = defaultFolder();
    s.screen = read(ini, kScreenKey, Settings::kPrimaryScreen);
    s.soundOnly = GetPrivateProfileIntW(kSection, kSoundKey, 0, ini.c_str()) != 0;
    s.notifyOnSave = GetPrivateProfileIntW(kSection, kNotifyKey, 1, ini.c_str()) != 0;
    s.floatingStatus = GetPrivateProfileIntW(kSection, kFloatingKey, 1, ini.c_str()) != 0;
    s.autoUpdate = GetPrivateProfileIntW(kSection, kUpdateKey, 1, ini.c_str()) != 0;
    const UINT place = GetPrivateProfileIntW(kSection, kPlaceKey, s.statusPlace, ini.c_str());
    if (place < 6) s.statusPlace = static_cast<int>(place);
    const std::wstring quality = read(ini, kQualityKey, L"");
    for (const Quality q : {Quality::Extreme, Quality::Compact, Quality::Clear})
        if (lstrcmpiW(quality.c_str(), profileFor(q).name) == 0) s.quality = q;
    return s;
}

bool saveSettings(const Settings& s) {
    std::wstring ini = portableIni();
    if (!prepare(ini)) {
        ini = userIni();
        createFolders(ini.substr(0, ini.find_last_of(L'\\')));
        if (!prepare(ini)) return false;
    }
    // The default folder is stored as empty so that it follows a moved Videos library.
    const wchar_t* folder = s.folder == defaultFolder() ? L"" : s.folder.c_str();
    return WritePrivateProfileStringW(kSection, kFolderKey, folder, ini.c_str()) &&
           WritePrivateProfileStringW(kSection, kScreenKey, s.screen.c_str(), ini.c_str()) &&
           WritePrivateProfileStringW(kSection, kSoundKey, s.soundOnly ? L"1" : L"0", ini.c_str()) &&
           WritePrivateProfileStringW(kSection, kQualityKey, profileFor(s.quality).name, ini.c_str()) &&
           WritePrivateProfileStringW(kSection, kNotifyKey, s.notifyOnSave ? L"1" : L"0", ini.c_str()) &&
           WritePrivateProfileStringW(kSection, kFloatingKey, s.floatingStatus ? L"1" : L"0", ini.c_str()) &&
           WritePrivateProfileStringW(kSection, kUpdateKey, s.autoUpdate ? L"1" : L"0", ini.c_str()) &&
           WritePrivateProfileStringW(kSection, kPlaceKey, std::to_wstring(s.statusPlace).c_str(), ini.c_str());
}

bool startsWithWindows() {
    return RegGetValueW(HKEY_CURRENT_USER, kRunKey, kRunValue, RRF_RT_REG_SZ, nullptr, nullptr, nullptr) ==
           ERROR_SUCCESS;
}

bool setStartsWithWindows(bool enabled) {
    if (!enabled) {
        const LSTATUS status = RegDeleteKeyValueW(HKEY_CURRENT_USER, kRunKey, kRunValue);
        return status == ERROR_SUCCESS || status == ERROR_FILE_NOT_FOUND;
    }
    const std::wstring command = L"\"" + executablePath() + L"\" " + kBackgroundSwitch;
    return RegSetKeyValueW(HKEY_CURRENT_USER, kRunKey, kRunValue, REG_SZ, command.c_str(),
                           static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}

void updateStartupPath() {
    std::wstring command(kMaxPath, L'\0');
    DWORD bytes = kMaxPath * sizeof(wchar_t);
    if (RegGetValueW(HKEY_CURRENT_USER, kRunKey, kRunValue, RRF_RT_REG_SZ, nullptr, command.data(), &bytes) != ERROR_SUCCESS) return;
    const size_t end = command[0] == L'"' ? command.find(L'"', 1) : std::wstring::npos;
    if (end == std::wstring::npos) return;
    const std::wstring old = command.substr(1, end - 1), own = executablePath();
    if (!_wcsicmp(old.c_str(), own.c_str())) return;
    const auto folder = [](const std::wstring& path) { return path.substr(0, path.find_last_of(L'\\') + 1); };
    if (!_wcsicmp(folder(old).c_str(), folder(own).c_str()) || GetFileAttributesW(old.c_str()) == INVALID_FILE_ATTRIBUTES)
        setStartsWithWindows(true);
}

}  // namespace luna
