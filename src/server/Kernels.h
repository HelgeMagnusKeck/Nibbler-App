#pragma once

// The kernels installed beside the server: each runs one kind of model.
// What the server says of them (`nibbler --describe`): their options as a
// table, from which the options page is built. And what stands beside the
// kernel's file, in its model.json: the model it is for, in words, and
// where its files are to be had.

#include "ServerLayout.h"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace nibbler {

struct KernelOption {
    enum class Kind { Flag, Integer, Real, Text, Path, Choice };

    // On the command line ("load-ms"), and in the settings file ("loadMs").
    std::string name;
    std::string key;
    // For its row; empty where the kernel gives none.
    std::string title;
    std::string help;
    Kind kind = Kind::Flag;
    // As text; empty where the kernel decides by itself (`help` says how).
    std::string defaultText;
    std::vector<std::string> choices;
    // Replies differ with it.
    bool changesOutput = false;
    // The flag it does nothing without, by its name or key, and whose
    // section it is shown in; empty for none.
    std::string section;
};

struct Kernel {
    std::string name;
    std::string version;
    std::string commit;
    std::vector<KernelOption> options;

    const KernelOption* option(std::string_view nameOrKey) const;
    // The flag whose section `option` is in; null for none.
    const KernelOption* sectionOf(const KernelOption& option) const;
    // Whether options are in `option`'s section.
    bool isSection(const KernelOption& option) const;
};

// A file to download, checked by its size and SHA-256.
struct ModelFile {
    std::string name;
    int64_t size = 0;
    std::string sha256;
    // Other versions of the file that do as well.
    std::vector<std::string> sha256Also;
    // Where it is: a repository, one state of it, and the path there.
    std::string repo;
    std::string commit;
    std::string path;

    bool accepts(const std::string& digest) const;
    std::vector<std::string> digests() const;
    // https://huggingface.co/<repo>/resolve/<commit>/<path>; empty where
    // the file does not say.
    std::string url(const std::string& base) const;
    bool operator==(const ModelFile&) const = default;
};

struct ModelLicense {
    std::string name;
    std::string url;
};

// A part of a model, one folder: the model itself, or a file beside it that
// one of the kernel's options names.
struct ModelPart {
    std::string name;
    std::string title;
    std::string about;
    // Below <root>/models.
    std::string folder;
    bool required = false;
    // Not required, and offered as chosen all the same.
    bool recommended = false;
    // The options that go with it: what to set where it is installed, and
    // where it is left out; keys and values.
    std::vector<std::pair<std::string, std::string>> with;
    std::vector<std::pair<std::string, std::string>> without;
    // The kernel's option that takes it (its key); empty: the model's own
    // folder.
    std::string option;
    // Where not empty, the option names this file rather than the folder.
    std::string file;
    ModelLicense license;
    std::vector<std::string> platforms;
    // Those of the model's it is for (Gpus.h); empty: every one.
    std::vector<std::string> gpus;
    std::vector<ModelFile> files;

    int64_t bytes() const;
    // Puts the part, at `path` (its folder, or its file in it), into a
    // model's options, or takes it out where that is empty. The options in
    // `kept` stay as they are.
    void put(std::map<std::string, std::string>& options, const std::string& path,
             const std::set<std::string>& kept = {}) const;
    // Its folder, or its file in it, as the option names it.
    std::string pathIn(const std::string& in) const { return file.empty() ? in : in + "/" + file; }
};

// A kernel's model.json. What a PC's GPUs decide is asked with the list of
// their texts (PcFacts::gpuTexts()); an empty one: none is known, and
// nothing speaks against the model.
struct ModelCard {
    std::string kernel;
    std::string title;
    std::string about;
    ModelLicense license;
    // Those it runs on (Gpus.h); empty: every PC, with or without one.
    std::vector<std::string> gpus;
    std::vector<std::string> platforms;
    struct Memory {
        double gpuGib = 0;
        double ramGib = 0;
    };
    // What it takes about, and where that differs, by GPU.
    Memory memory;
    std::map<std::string, Memory> memoryOn;
    // What a new installation sets beside the kernel's defaults: keys and
    // values as ModelEntry::options.
    std::vector<std::pair<std::string, std::string>> options;
    std::vector<ModelPart> parts;

    // The options of a new model, put into `options`, which has the places
    // of its parts.
    void startOptions(std::map<std::string, std::string>& options, const std::vector<std::string>& pcGpus) const;

    // The part that is the model's own folder; null where none is.
    const ModelPart* modelPart() const;
    // The model's GPU: the first of the PC's that it names; empty where
    // there is none.
    std::string gpuOf(const std::vector<std::string>& pcGpus) const;
    // Where there is none: the PC's first of unknown architecture whose
    // maker it names ("amd:"). Whether the model runs on it is not known.
    std::string unsureOf(const std::vector<std::string>& pcGpus) const;
    // The parts for this kind of PC and the model's GPU; those for any where
    // that is not known.
    std::vector<ModelPart> partsFor(const std::vector<std::string>& pcGpus) const;
    // False only where it is known not to.
    bool runsOn(const std::vector<std::string>& pcGpus) const;
    const Memory& memoryFor(const std::vector<std::string>& pcGpus) const;

    static std::optional<ModelCard> parse(std::string_view json, std::string* error = nullptr);
};

namespace Kernels {

// "win-arm64", "win-x64", "linux-arm64", "linux-x64": as the package and
// model.json name this PC.
std::string platform();
// For the tests: another one; empty for this PC's again.
void setPlatform(std::string name);

// A name of a file or a folder that stays where it is put.
bool isPlainName(const std::string& name);
bool isSha256(const std::string& text);

// The kernels of a --describe output, or of GET /api/kernels.
std::vector<Kernel> parse(std::string_view json, std::string* error = nullptr);
// Asks the installed server. Blocking, for a worker thread.
std::vector<Kernel> describe(const ServerLayout& layout, std::string* error = nullptr,
                             std::function<bool()> cancelled = {});
// The same of the program `exe` with the kernels in `folder`.
std::vector<Kernel> describeIn(const std::string& exe, const std::string& folder, std::string* error,
                               std::function<bool()> cancelled = {});

// A kernel's folder in an installation, and what its package.json says.
// Only the folder and the name are known of one put there without it.
struct Installed {
    std::string name;
    std::string folder;
    std::string version;
    std::string platform;
    // The interface it is made for; 0 where it is not known.
    int api = 0;

    bool operator==(const Installed&) const = default;
};
// Nothing where `folder` holds no kernel.
std::optional<Installed> inspect(const std::string& folder);
// Those of the installation, by name.
std::vector<Installed> installed(const ServerLayout& layout);
// Puts the kernel in the folder `from` in the place of the one of that name.
// False, `error` a phrase, where that fails; it is as it was then.
bool put(const ServerLayout& layout, const std::string& name, const std::string& from, std::string* error);

// The model.json of every kernel folder of the installation, by kernel
// name; one that is missing or wrong is left out (and logged).
std::vector<ModelCard> cards(const ServerLayout& layout);

} // namespace Kernels
} // namespace nibbler
