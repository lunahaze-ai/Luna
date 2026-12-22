#pragma once
#include <string>

#include "platform/Common.h"

namespace luna {

// Output naming. A recording is written under a temporary name and renamed once
// it has been finalized, so an interrupted one is easy to recognise and is kept.
class RecordingFile {
public:
    // Creates the folder and reserves unused names based on the current time.
    HRESULT create(const std::wstring& folder, const wchar_t* extension);
    // Renames the finished file; never replaces an existing one.
    HRESULT commit();
    // Removes the temporary file of a recording that never started.
    void discard();

    const std::wstring& temporaryPath() const { return temporary_; }
    const std::wstring& finalPath() const { return final_; }

private:
    std::wstring folder_;
    std::wstring extension_;
    std::wstring stem_;
    std::wstring temporary_;
    std::wstring final_;
};

// Turns what a person typed into a valid file name without extension; empty if
// nothing usable is left. "Call 10:30?" becomes "Call 10-30".
std::wstring cleanFileName(const std::wstring& typed);
// Gives a finished recording a new name with the same folder and extension and
// updates `path`.
// Never replaces another file. S_FALSE if the name stays the same.
HRESULT renameRecording(std::wstring& path, const std::wstring& typed);

// Moves a file to the Recycle Bin. Windows asks first if it has none on that drive.
HRESULT recycle(const std::wstring& path);

// Bytes free for the user on the volume holding `folder`. UINT64_MAX if unknown:
// a real shortage then shows up as a write error.
uint64_t freeSpace(const std::wstring& folder);
// Creates every missing directory of an absolute path.
HRESULT createFolders(const std::wstring& path);

}  // namespace luna
