#pragma once

#include <cstddef>
#include <string_view>

namespace nibbler {

// The files compiled into the binary: the title bar's icons
// (resources/assets/icons).
//
// Looked up by their path under ":/nibbler" -- ":/nibbler/icons/close.svg".
// The leading ':' is optional.
namespace Resources {

struct Entry {
    const char* path;
    const unsigned char* data;
    std::size_t size;
};

// Registers a table of entries. The generated resource object creates one
// of these at static-initialisation time (cmake/EmbedResources.cmake).
struct Registration {
    Registration(const Entry* entries, std::size_t count);
};

// The bytes behind `path`, or an empty view if there is no such file.
std::string_view data(std::string_view path);

} // namespace Resources
} // namespace nibbler
