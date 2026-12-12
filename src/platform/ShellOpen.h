#pragma once

#include <string>

namespace nibbler {

// Hands something to Windows to open as it opens it from Explorer: a web
// page in the default browser, a folder in Explorer.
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

} // namespace ShellOpen
} // namespace nibbler
