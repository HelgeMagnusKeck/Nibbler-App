#pragma once

// The W4 file the settings name (settings.json's w4File, the server's
// --w4-file) held against what the dense W4 side file is -- models.json's
// entry, its name and size -- and found in a folder the user picks or
// types: a checkpoint's model-*.safetensors is a .safetensors too, and the
// server, which checks the side file by its SHA-256, goes without one that
// is not it.

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace nibbler {

struct ModelFile;

struct SideFileCheck {
    // The side file's name where models.json does not give one: the
    // server's own (models\w4\dense-nvfp4.safetensors).
    static constexpr const char* kDefaultName = "dense-nvfp4.safetensors";

    std::string name = kDefaultName;
    // Its bytes; 0 where the App has no models.json to say, and then no
    // file is held to a size.
    int64_t size = 0;
    // The file system as the check sees it, so the tests can fake it: the
    // bytes of the regular file at a path (none: no file there), and the
    // names of the regular files in a folder (none: no folder there).
    // Unset, nothing is looked for: only the text itself is checked.
    std::function<std::optional<int64_t>(const std::string& path)> fileSize;
    std::function<std::optional<std::vector<std::string>>(const std::string& folder)> filesIn;

    // The side file models.json lists (`sideFiles`, as ModelManifest::
    // sideFiles() gives them; empty without one), looked for on this
    // computer's disk.
    static SideFileCheck onDisk(const std::vector<ModelFile>& sideFiles);

    // Whether the disk is looked at.
    bool looks() const { return static_cast<bool>(fileSize) && static_cast<bool>(filesIn); }

    enum class Verdict {
        // The side file: `file` is its path.
        SideFile,
        // Nothing at the path: the server is given no --w4-file then and
        // reads the models folder's.
        Nothing,
        // A file of another size than the side file's.
        WrongSize,
        // A folder without a file that could be the side file.
        NoneInFolder,
        // A folder with more than one, none of them named as it is.
        Ambiguous,
    };
    struct Result {
        Verdict verdict = Verdict::Nothing;
        // The side file's full path -- the folder's file where a folder was
        // given -- with the separators the platform writes. Empty but for
        // SideFile.
        std::string file;
        // Why it is not the side file, in a sentence or two; empty for
        // SideFile.
        std::string problem;
        bool ok() const { return verdict == Verdict::SideFile; }
        // Something is there, and it is not the side file: the server, told
        // to read it, goes without the side file.
        bool wrong() const
        {
            return verdict == Verdict::WrongSize || verdict == Verdict::NoneInFolder
                || verdict == Verdict::Ambiguous;
        }
    };

    // `path`, a full path, as the W4 file: a file is the side file where it
    // has the side file's size (any size where that is not known); a folder
    // is taken as inFolder() takes it. Without looks(), every path is
    // taken as it is.
    Result check(const std::string& path) const;
    // The side file in `folder`: the file named as it is, where that has
    // its size; else the one *.safetensors of exactly its size (none is
    // looked for by size where the size is not known).
    Result inFolder(const std::string& folder) const;

    // "This is not the W4 side file: it has 20,480,480,000 bytes; ..."
    std::string wrongSizeProblem(int64_t bytes) const;
};

} // namespace nibbler
