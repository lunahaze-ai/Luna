#include "update/Update.h"

#include <bcrypt.h>
#include <winhttp.h>

#include <algorithm>
#include <vector>

#include "../../resources/resource.h"
#include "settings/Settings.h"
#include "update/PublicKey.h"

namespace luna::update {
namespace {

constexpr wchar_t kHost[] = L"github.com";
constexpr INTERNET_PORT kPort = INTERNET_DEFAULT_HTTPS_PORT;
constexpr DWORD kSecure = WINHTTP_FLAG_SECURE;
constexpr wchar_t kReleases[] = L"/lunahaze-ai/Luna/releases";
constexpr size_t kLargest = 16 << 20;

struct InternetCloser {
    using pointer = HINTERNET;
    void operator()(HINTERNET h) const noexcept { WinHttpCloseHandle(h); }
};
using Internet = std::unique_ptr<void, InternetCloser>;

std::wstring folder() {
    const std::wstring exe = executablePath();
    return exe.substr(0, exe.find_last_of(L'\\') + 1);
}
std::wstring fetchedFile() { return folder() + L"Luna.update"; }
std::wstring oldFile() { return folder() + L"Luna.old"; }

// "1.8.0" as 0x00010800, which also fits a process's exit code. 0 if it is anything else.
DWORD parse(const wchar_t* text) {
    unsigned a = 0, b = 0, c = 0;
    wchar_t rest = 0;
    if (swscanf_s(text, L"%3u.%3u.%3u%c", &a, &b, &c, &rest, 1) != 3 || a > 255 || b > 255 || c > 255) return 0;
    return a << 16 | b << 8 | c;
}
std::wstring format(DWORD v) {
    wchar_t text[16];
    swprintf_s(text, L"%lu.%lu.%lu", v >> 16 & 255, v >> 8 & 255, v & 255);
    return text;
}

// The answer to a GET request; follows redirections only when `body` is wanted.
Internet request(HINTERNET connection, const std::wstring& path, bool body, DWORD& status) {
    Internet r(WinHttpOpenRequest(connection, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, kSecure));
    if (!r) return r;
    DWORD never = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    if (!body && !WinHttpSetOption(r.get(), WINHTTP_OPTION_REDIRECT_POLICY, &never, sizeof(never))) return {};
    DWORD size = sizeof(status);
    if (!WinHttpSendRequest(r.get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(r.get(), nullptr) ||
        !WinHttpQueryHeaders(r.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX))
        return {};
    return r;
}

bool download(HINTERNET connection, const std::wstring& path, std::vector<BYTE>& data) {
    DWORD status = 0;
    const Internet r = request(connection, path, true, status);
    if (!r || status != 200) return false;
    for (;;) {
        DWORD read = 0;
        const size_t had = data.size();
        data.resize(had + 64 * 1024);
        if (!WinHttpReadData(r.get(), data.data() + had, 64 * 1024, &read)) return false;
        data.resize(had + read);
        if (!read) return true;
        if (data.size() > kLargest) return false;
    }
}

// GitHub answers "latest" with the address of the newest release's page.
DWORD latest(HINTERNET connection) {
    DWORD status = 0;
    const Internet r = request(connection, std::wstring(kReleases) + L"/latest", false, status);
    wchar_t address[512] = L"";
    DWORD size = sizeof(address);
    if (!r || status != 302 || !WinHttpQueryHeaders(r.get(), WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX, address, &size, WINHTTP_NO_HEADER_INDEX)) return 0;
    const wchar_t* tag = wcsstr(address, L"/releases/tag/v");
    return tag ? parse(tag + 15) : 0;
}

bool genuine(std::vector<BYTE>& file, std::vector<BYTE>& signature) {
    if (signature.size() != 64) return false;
    struct {
        BCRYPT_ECCKEY_BLOB header{BCRYPT_ECDSA_PUBLIC_P256_MAGIC, 32};
        BYTE point[64];
    } blob;
    memcpy(blob.point, kPublicKey, sizeof(blob.point));
    BYTE hash[32];
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_KEY_HANDLE key = nullptr;
    const bool valid =
        BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, file.data(), static_cast<ULONG>(file.size()), hash, sizeof(hash)) == 0 &&
        BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) == 0 &&
        BCryptImportKeyPair(algorithm, nullptr, BCRYPT_ECCPUBLIC_BLOB, &key, reinterpret_cast<BYTE*>(&blob), sizeof(blob), 0) == 0 &&
        BCryptVerifySignature(key, nullptr, hash, sizeof(hash), signature.data(), 64, 0) == 0;
    if (key) BCryptDestroyKey(key);
    if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
    return valid;
}

// The version inside the file: an old, genuine Luna must not pass for a new one.
DWORD versionOf(const std::wstring& path) {
    BYTE data[4096];
    VS_FIXEDFILEINFO* info = nullptr;
    UINT size = 0;
    if (!GetFileVersionInfoW(path.c_str(), 0, sizeof(data), data) || !VerQueryValueW(data, L"\\", reinterpret_cast<void**>(&info), &size) || size < sizeof(*info)) return 0;
    return HIWORD(info->dwFileVersionMS) << 16 | LOWORD(info->dwFileVersionMS) << 8 | HIWORD(info->dwFileVersionLS);
}

bool write(const std::wstring& path, const std::vector<BYTE>& data) {
    const UniqueHandle file(CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
    DWORD written = 0;
    return file.get() != INVALID_HANDLE_VALUE && WriteFile(file.get(), data.data(), static_cast<DWORD>(data.size()), &written, nullptr) &&
           written == data.size() && FlushFileBuffers(file.get());
}

HANDLE launch(const std::wstring& exe, const wchar_t* arguments) {
    std::wstring command = L"\"" + exe + L"\" " + arguments;
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_FORCEOFFFEEDBACK;  // no busy cursor
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process)) return nullptr;
    CloseHandle(process.hThread);
    return process.hProcess;
}

struct Check {
    HWND window;
    UINT message;
    HANDLE process;
};

DWORD WINAPI waitForFetch(void* parameter) {
    const std::unique_ptr<Check> c(static_cast<Check*>(parameter));
    const UniqueHandle process(c->process);
    DWORD version = 0;
    if (WaitForSingleObject(process.get(), 10 * 60 * 1000) != WAIT_OBJECT_0) {
        TerminateProcess(process.get(), 0);
    } else {
        GetExitCodeProcess(process.get(), &version);
    }
    PostMessageW(c->window, c->message, version, 0);
    return 0;
}

}  // namespace

bool available() {
    return std::any_of(std::begin(kPublicKey), std::end(kPublicKey), [](BYTE b) { return b != 0; });
}

DWORD fetch() {
    if (!available()) return 0;
    const Internet session(WinHttpOpen(L"Luna", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session) return 0;
    const Internet connection(WinHttpConnect(session.get(), kHost, kPort, 0));
    if (!connection) return 0;
    const DWORD version = latest(connection.get());
    if (version <= parse(L"" LUNA_VERSION)) return 0;

    const std::wstring name = std::wstring(kReleases) + L"/download/v" + format(version) + L"/Luna-" + format(version) + L".exe";
    std::vector<BYTE> signature, file;
    const std::wstring path = fetchedFile();
    if (!write(path, file)) return 0;  // a read-only folder: do not download in vain
    if (download(connection.get(), name + L".sig", signature) && download(connection.get(), name, file) && genuine(file, signature) &&
        write(path, file) && versionOf(path) == version) return version;
    DeleteFileW(path.c_str());
    return 0;
}

void check(HWND window, UINT message) {
    const HANDLE process = launch(executablePath(), kFetchSwitch);
    if (!process) return;
    const HANDLE thread = CreateThread(nullptr, 64 * 1024, waitForFetch, new Check{window, message, process}, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (thread) CloseHandle(thread);
}

bool install(DWORD version) {
    const std::wstring own = executablePath(), old = oldFile(), fetched = fetchedFile();
    if (versionOf(fetched) != version) return false;
    // A running program can be renamed but not overwritten. ReplaceFile also hands
    // the file's identity on, so that shortcuts find the new one.
    DeleteFileW(old.c_str());
    if (!ReplaceFileW(own.c_str(), fetched.c_str(), old.c_str(), REPLACEFILE_IGNORE_MERGE_ERRORS, nullptr, nullptr)) return false;
    // Luna-1.8.0.exe becomes Luna-1.9.0.exe; a name the user chose stays.
    std::wstring target = own;
    const std::wstring name = own.substr(folder().size());
    if (!_wcsicmp(name.c_str(), (L"Luna-" LUNA_VERSION L".exe"))) {
        target = folder() + L"Luna-" + format(version) + L".exe";
        if (!MoveFileExW(own.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING)) target = own;
    }
    if (const HANDLE process = launch(target, (std::wstring(kBackgroundSwitch) + L" " + kUpdatedSwitch).c_str())) {
        CloseHandle(process);
        return true;
    }
    if (target != own) DeleteFileW(target.c_str());
    MoveFileExW(old.c_str(), own.c_str(), MOVEFILE_REPLACE_EXISTING);
    return false;
}

void removeOld() { DeleteFileW(oldFile().c_str()); }

}  // namespace luna::update
