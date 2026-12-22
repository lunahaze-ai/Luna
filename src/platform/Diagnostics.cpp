#include "platform/Diagnostics.h"

#ifdef LUNA_DIAGNOSTICS
#include <stdarg.h>
#include <stdio.h>
#include <windows.h>

#include <psapi.h>

namespace luna::diagnostics {

void log(const wchar_t* format, ...) {
    wchar_t text[1024];
    va_list args;
    va_start(args, format);
    _vsnwprintf_s(text, _TRUNCATE, format, args);
    va_end(args);
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    wcscat_s(path, L".log");
    FILE* file = nullptr;
    if (_wfopen_s(&file, path, L"a, ccs=UTF-8") || !file) return;
    fwprintf(file, L"%llu %s\n", GetTickCount64(), text);
    fclose(file);
}

void memory(const wchar_t* step) {
    PROCESS_MEMORY_COUNTERS_EX2 m{};
    m.cb = sizeof(m);
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m), sizeof(m));
    log(L"%-14s private WS %6.2f MB, commit %6.2f MB", step, m.PrivateWorkingSetSize / 1048576.0,
        m.PrivateUsage / 1048576.0);
}

}  // namespace luna::diagnostics
#endif
