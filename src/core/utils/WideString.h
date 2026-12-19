#pragma once

#include <string>
#include <string_view>

namespace nibbler {

// UTF-8, the encoding every string in the application is in, to and from
// the UTF-16 the wide Windows API takes. Text that is not well-formed
// converts with U+FFFD in place of what could not be read, never throws.
//
// For paths, Paths::toFsPath() is the way into std::filesystem; this is
// for the API calls that want a wide string: a command line, a URL, a
// registry value. On Linux, where a wchar_t is a whole code point
// (UTF-32), they convert to and from that, for the code both share.
std::wstring toWide(std::string_view utf8);
std::string fromWide(std::wstring_view utf16);

} // namespace nibbler
