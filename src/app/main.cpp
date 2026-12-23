#include <objbase.h>

#include "app/Application.h"

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR arguments, int) {
    HeapSetInformation(nullptr, HeapEnableTerminationOnCorruption, nullptr, 0);
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);

    const luna::UniqueHandle mutex(CreateMutexW(nullptr, FALSE, L"Local\\LunaScreenRecorder"));
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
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
        if (SUCCEEDED(application.create(instance, !wcsstr(arguments, luna::kBackgroundSwitch)))) {
            // Not when Windows itself started this one.
            if (!wcsstr(arguments, luna::kBackgroundSwitch)) luna::updateStartupPath();
            code = application.run();
        }
    }
    CoUninitialize();
    return code;
}
