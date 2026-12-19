#pragma once

#include <string>

namespace nibbler {

// Hands something to Windows to open as it opens it from Explorer: a web
// page in the default browser, a folder in Explorer; and a text file in
// Notepad.
//
// On Linux each is handed to xdg-open, which opens it in what the desktop
// has chosen for it -- the text file too, as there is no Notepad
// (ShellOpenLinux.cpp).
namespace ShellOpen {

// Whether `url` is one to hand to the browser: http or https, and nothing
// that would make the shell run a program instead.
bool isWebUrl(const std::string& url);

// Opens `url` in the default browser. False where it is no web URL
// (isWebUrl()) or the shell could not open it.
bool openUrl(const std::string& url);

// Opens `folder` (UTF-8, either slash) in Explorer. False where it is not
// a folder, or the shell could not open it.
bool openFolder(const std::string& folder);

// Opens the text file `path` (UTF-8, either slash) in Notepad, which every
// Windows has -- not in what Explorer would choose, which for a .md file
// may be nothing yet, or a question. False where it is not a file, or
// Notepad could not be started.
bool openTextFile(const std::string& path);

} // namespace ShellOpen
} // namespace nibbler
