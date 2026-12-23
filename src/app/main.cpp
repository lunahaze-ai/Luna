#include <objbase.h>

#include "app/Application.h"
#include "update/Update.h"

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR arguments, int) {
    HeapSetInformation(nullptr, HeapEnableTerminationOnCorruption, nullptr, 0);
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);

    if (wcsstr(arguments, luna::update::kFetchSwitch)) return static_cast<int>(luna::update::fetch());
    const bool background = wcsstr(arguments, luna::kBackgroundSwitch) != nullptr;
    const bool updated = wcsstr(arguments, luna::update::kUpdatedSwitch) != nullptr;

    luna::UniqueHandle mutex(CreateMutexW(nullptr, FALSE, L"Local\\LunaScreenRecorder"));
    bool taken = GetLastError() == ERROR_ALREADY_EXISTS;
    for (int i = 0; taken && updated && i < 100; ++i) {  // the old version is about to leave
        mutex.reset();
        Sleep(100);
        mutex.reset(CreateMutexW(nullptr, FALSE, L"Local\\LunaScreenRecorder"));
        taken = GetLastError() == ERROR_ALREADY_EXISTS;
    }
    if (taken) {
        const HWND running = FindWindowW(luna::Application::kWindowClass, nullptr);
        // Lets the running Luna bring its panel to the front.
        DWORD process = 0;
        if (running) GetWindowThreadProcessId(running, &process);
        AllowSetForegroundWindow(process);
        if (running) PostMessageW(running, luna::Application::alreadyRunningMessage(), 0, 0);
        return 0;
    }

    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) return 1;
    int code = 1;
    {
        luna::Application application;
        if (SUCCEEDED(application.create(instance, !background, updated))) {
            // Not when Windows itself started this one.
            if (!background || updated) luna::updateStartupPath();
            code = application.run();
        }
    }
    CoUninitialize();
    return code;
}
