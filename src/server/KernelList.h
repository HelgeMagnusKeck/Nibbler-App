#pragma once

// The list of kernels there are to install: kernels.json, kept in the
// server's repository, with a copy in every package of the server. Each
// kernel has its releases, each release its model.json and an archive per
// platform. The list comes over the network and names what is downloaded
// and run, so nothing of it is taken that is not as it has to be: an entry
// that is wrong is left out, and logged.

#include "Kernels.h"

#include <atomic>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace nibbler {

// An archive of a kernel: one folder with the kernel's name.
struct KernelPackage {
    std::string url;
    int64_t size = 0;
    std::string sha256;

    bool operator==(const KernelPackage&) const = default;
};

struct KernelRelease {
    std::string version;
    // The interface it is made for: a server takes only kernels for its own.
    int api = 0;
    ModelCard card;
    // By platform.
    std::map<std::string, KernelPackage> packages;

    // The one for this PC; null where there is none.
    const KernelPackage* package() const;
};

struct ListedKernel {
    std::string name;
    // The newest first.
    std::vector<KernelRelease> releases;

    // The first for this interface with a package for this PC; null where
    // there is none.
    const KernelRelease* releaseFor(int api) const;
    // The same, where it is an update of the kernel installed.
    const KernelRelease* updateFor(const Kernels::Installed& installed, int api) const;
};

struct KernelList {
    enum class Origin {
        // None could be read.
        None,
        // The copy of the installation: it may be older than what is
        // installed.
        Copy,
        // The list itself.
        Current,
    };
    Origin origin = Origin::None;
    std::vector<ListedKernel> kernels;

    const ListedKernel* kernel(const std::string& name) const;

    // A list's text. Nothing, `error` a phrase, where it is none this
    // version knows.
    static std::optional<KernelList> parse(std::string_view json, std::string* error = nullptr);

    // Where the list is: an address, or a file. The installation's copy
    // stands in for it where that is wanted.
    struct Source {
        std::string address;
        bool useCopy = true;
    };
    // The server's repository; NIBBLER_KERNEL_LIST in its place where that
    // is set, and then nothing stands in for it.
    static Source source();
    // Reads it, or else the file `copy`; `error` says why the list itself
    // was not to be had. Blocking, some seconds at most; `abort`, where
    // given, ends it at once.
    static KernelList read(const Source& source, const std::string& copy, std::string* error = nullptr,
                           const std::atomic<bool>* abort = nullptr);

    // Whether files may come from there: https, or this computer.
    static bool isAddress(const std::string& url);
};

} // namespace nibbler
