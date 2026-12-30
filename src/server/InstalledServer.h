#pragma once

#include "ServerLayout.h"

#include <string>
#include <utility>
#include <vector>

namespace nibbler {

// What an installation says of itself, in its package.json.
struct InstalledServer {
    // Its program is there.
    bool present = false;
    // The folder has a server for one model instead (InPlaceUpdate): nothing
    // of it runs as this one does, and an installation takes its place.
    bool earlier = false;
    // Empty where package.json does not say.
    std::string version;
    // "win-arm64", ...
    std::string platform;
    // The interface its kernels have to be made for; 0 where it is not known.
    int api = 0;
    // The kernels that came in its package: each one's name and version.
    std::vector<std::pair<std::string, std::string>> kernels;

    bool operator==(const InstalledServer&) const = default;

    static InstalledServer inspect(const ServerLayout& layout);
};

} // namespace nibbler
