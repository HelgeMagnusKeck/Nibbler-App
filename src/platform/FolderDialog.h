#pragma once

#include <optional>
#include <string>

namespace nibbler {

class Window;

// Windows' own dialogs for picking a folder (IFileOpenDialog with
// FOS_PICKFOLDERS: the one Explorer's "Select folder" uses) and a file
// (IFileOpenDialog as Open asks for one).
//
// On Linux the desktop's own file chooser, asked through
// xdg-desktop-portal's FileChooser over the session bus; where no portal
// is there, zenity's or kdialog's (FolderDialogLinux.cpp).
namespace FolderDialog {

// Asks for a folder, over `owner`, with `title` as the dialog's caption
// and the dialog opened in `initialFolder` where it exists. The folder
// chosen, with forward slashes, or nothing if the dialog was cancelled or
// could not be shown. Modal: it returns once the user is done, and the
// application's frames wait for it.
std::optional<std::string> pick(Window* owner, const std::string& title,
                                const std::string& initialFolder = {});

// Asks for a file that is there, as pick() asks for a folder: opened where
// `initialPath` is -- the file's folder, with the file chosen, where it is
// a file -- and offering only the files `pattern` ("*.safetensors") takes,
// under `typeName`, where it is given.
std::optional<std::string> pickFile(Window* owner, const std::string& title,
                                    const std::string& initialPath = {},
                                    const std::string& typeName = {},
                                    const std::string& pattern = {});

// A path as the dialog hands it back -- backslashes, a trailing one on a
// drive's root -- as the application keeps paths: forward slashes, no
// separator at the end but a root's own ("D:/").
std::string normalise(const std::string& path);

} // namespace FolderDialog
} // namespace nibbler
