#include "FolderDialog.h"

#include "core/logging/LogCategories.h"
#include "core/logging/LogManager.h"
#include "core/utils/WideString.h"
#include "ui/Window.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shobjidl.h>

#include <algorithm>

namespace nibbler::FolderDialog {

namespace {

// Releases a COM interface as it goes out of scope.
template <typename T>
struct ComRef {
    T* p = nullptr;
    ~ComRef()
    {
        if (p)
            p->Release();
    }
    T** out() { return &p; }
    T* operator->() const { return p; }
    explicit operator bool() const { return p != nullptr; }
};

// COM for the calling thread, apartment-threaded as the shell's dialogs
// want it; left as it was where the thread has it already.
struct ComScope {
    bool own = false;
    ComScope()
    {
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        own = SUCCEEDED(hr);
    }
    ~ComScope()
    {
        if (own)
            CoUninitialize();
    }
};

} // namespace

std::string normalise(const std::string& path)
{
    std::string out = path;
    std::replace(out.begin(), out.end(), '\\', '/');
    // "D:/" keeps its slash: without it, it would be the drive's current
    // folder.
    while (out.size() > 1 && out.back() == '/' && !(out.size() == 3 && out[1] == ':'))
        out.pop_back();
    return out;
}

namespace {

// Opens `dialog` in the folder `path` names.
void openIn(IFileOpenDialog* dialog, const std::string& path)
{
    std::wstring folder = toWide(path);
    std::replace(folder.begin(), folder.end(), L'/', L'\\');
    ComRef<IShellItem> item;
    if (SUCCEEDED(SHCreateItemFromParsingName(folder.c_str(), nullptr, IID_PPV_ARGS(item.out()))))
        dialog->SetFolder(item.p);
}

// Shows `dialog` over `owner` and hands back what was chosen.
std::optional<std::string> run(IFileOpenDialog* dialog, Window* owner)
{
    HWND parent = owner ? static_cast<HWND>(owner->platformHandleRaw()) : nullptr;
    // Cancelled, among others: HRESULT_FROM_WIN32(ERROR_CANCELLED).
    if (FAILED(dialog->Show(parent)))
        return std::nullopt;

    ComRef<IShellItem> result;
    if (FAILED(dialog->GetResult(result.out())))
        return std::nullopt;
    PWSTR path = nullptr;
    if (FAILED(result->GetDisplayName(SIGDN_FILESYSPATH, &path)) || !path)
        return std::nullopt;
    const std::string chosen = normalise(fromWide(path));
    CoTaskMemFree(path);
    return chosen;
}

} // namespace

std::optional<std::string> pick(Window* owner, const std::string& title,
                                const std::string& initialFolder)
{
    ComScope com;
    ComRef<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(dialog.out())))) {
        logWarning(lcApp) << "the folder dialog could not be made";
        return std::nullopt;
    }

    FILEOPENDIALOGOPTIONS options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    if (!title.empty())
        dialog->SetTitle(toWide(title).c_str());
    if (!initialFolder.empty())
        openIn(dialog.p, initialFolder);
    return run(dialog.p, owner);
}

std::optional<std::string> pickFile(Window* owner, const std::string& title,
                                    const std::string& initialPath, const std::string& typeName,
                                    const std::string& pattern)
{
    ComScope com;
    ComRef<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(dialog.out())))) {
        logWarning(lcApp) << "the file dialog could not be made";
        return std::nullopt;
    }

    FILEOPENDIALOGOPTIONS options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_FILEMUSTEXIST);
    if (!title.empty())
        dialog->SetTitle(toWide(title).c_str());
    if (!pattern.empty()) {
        const std::wstring name = toWide(typeName.empty() ? pattern : typeName);
        const std::wstring spec = toWide(pattern);
        const COMDLG_FILTERSPEC types[] = { { name.c_str(), spec.c_str() },
                                            { L"All files", L"*.*" } };
        dialog->SetFileTypes(2, types);
        dialog->SetFileTypeIndex(1);
    }
    if (!initialPath.empty()) {
        // A file: its folder, and its name in the box.
        const std::string normal = normalise(initialPath);
        const DWORD attributes = GetFileAttributesW(toWide(normal).c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY)) {
            const size_t slash = normal.find_last_of('/');
            if (slash != std::string::npos) {
                openIn(dialog.p, slash == 2 && normal[1] == ':' ? normal.substr(0, 3)
                                                                 : normal.substr(0, slash));
                dialog->SetFileName(toWide(normal.substr(slash + 1)).c_str());
            }
        } else if (attributes != INVALID_FILE_ATTRIBUTES) {
            openIn(dialog.p, normal);
        }
    }
    return run(dialog.p, owner);
}

} // namespace nibbler::FolderDialog
