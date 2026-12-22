#include "app/SaveDialog.h"

namespace luna {
namespace {

// Windows remembers the last folder and the window size under this id.
constexpr GUID kRemembered = {0x5b0a3c52, 0x7d1e, 0x4f0b, {0x9e, 0x3c, 0x2a, 0x61, 0x8d, 0x47, 0xb1, 0x05}};

}  // namespace

HRESULT SaveDialog::ask(HWND owner, const std::wstring& recording, std::wstring& target) {
    const size_t slash = recording.find_last_of(L'\\');
    const std::wstring extension = recording.substr(recording.find_last_of(L'.') + 1);
    const std::wstring pattern = L"*." + extension;
    const bool sound = extension == L"mp3";
    const COMDLG_FILTERSPEC type{sound ? L"MP3 audio" : L"Windows Media video", pattern.c_str()};

    ComPtr<IFileSaveDialog> dialog;
    LUNA_CHECK(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)));
    LUNA_CHECK(dialog->SetClientGuid(kRemembered));
    LUNA_CHECK(dialog->SetOptions(FOS_OVERWRITEPROMPT | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOREADONLYRETURN |
                                  FOS_STRICTFILETYPES | FOS_DONTADDTORECENT));
    dialog->SetTitle(sound ? L"Save sound recording" : L"Save recording");
    LUNA_CHECK(dialog->SetFileTypes(1, &type));
    LUNA_CHECK(dialog->SetDefaultExtension(extension.c_str()));
    LUNA_CHECK(dialog->SetFileName(recording.substr(slash + 1).c_str()));
    ComPtr<IShellItem> folder;
    if (SUCCEEDED(SHCreateItemFromParsingName(recording.substr(0, slash + 1).c_str(), nullptr, IID_PPV_ARGS(&folder))))
        dialog->SetDefaultFolder(folder.Get());

    dialog_ = dialog;
    const HRESULT shown = dialog->Show(owner);
    dialog_.Reset();
    LUNA_CHECK(shown);
    ComPtr<IShellItem> chosen;
    LUNA_CHECK(dialog->GetResult(&chosen));
    PWSTR raw = nullptr;
    LUNA_CHECK(chosen->GetDisplayName(SIGDN_FILESYSPATH, &raw));
    const UniqueCoTask<wchar_t> path(raw);
    target = raw;
    return S_OK;
}

void SaveDialog::cancel() {
    // IFileDialog::Close only works from inside the dialog's own callbacks.
    ComPtr<IOleWindow> dialog;
    HWND window = nullptr;
    if (dialog_ && SUCCEEDED(dialog_.As(&dialog)) && SUCCEEDED(dialog->GetWindow(&window))) PostMessageW(window, WM_COMMAND, IDCANCEL, 0);
}

}  // namespace luna
