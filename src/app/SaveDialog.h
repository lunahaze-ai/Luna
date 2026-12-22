#pragma once
#include <shobjidl.h>

#include <string>

#include "platform/Common.h"

namespace luna {

// Windows' own "Save as" window for a finished recording. It asks before it
// replaces a file and opens in the folder used last.
class SaveDialog {
public:
    // Blocks, but keeps handling messages, until the user has answered. S_OK and the
    // chosen path, or ERROR_CANCELLED.
    HRESULT ask(HWND owner, const std::wstring& recording, std::wstring& target);
    void cancel();  // as if the user had

private:
    ComPtr<IFileSaveDialog> dialog_;
};

}  // namespace luna
