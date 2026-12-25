#pragma once

#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <vector>

namespace nibbler {

// One of the server's model files, as models.json lists it: where it goes
// under <root>\models, how large it is, its SHA-256, and where Hugging Face
// has it.
struct ModelFile {
    // models\<dir>\<name>. Each is one plain file name: they become paths,
    // so the manifest is refused when either could climb out of the models
    // folder or name a device.
    std::string dir;
    std::string name;
    int64_t size = 0;
    // 64 lower-case hex digits: the file at the source's commit, which a
    // download is.
    std::string sha256;
    // Other versions of the same file that serve the server as well
    // (models.json's optional "sha256Also"): a later revision of the
    // checkpoint that changed only tensors the server never reads. A file
    // on the disk with one of these is right and kept; a download still
    // fetches the file of `sha256`. Each 64 lower-case hex digits, none
    // `sha256` itself; empty where the manifest names none.
    std::vector<std::string> sha256Also;
    // The file on Hugging Face: <repo> at <commit>, <path> inside it. Empty
    // for a bundled file.
    std::string repo;
    std::string commit;
    std::string path;
    // "source": "bundled": the file comes with the server's package, in its
    // models folder, and is never downloaded.
    bool bundled = false;

    // "dir/name": the file's key in models\.verified.json and in the logs,
    // as the server's own installer writes it.
    std::string key() const;
    // Whether a file whose SHA-256 is `digest` (hex, either case) is this
    // file: `sha256` or one of `sha256Also`. False for "". Every check of a
    // file's bytes goes through it.
    bool accepts(const std::string& digest) const;
    // `sha256`, then `sha256Also`: the digests accepts() takes.
    std::vector<std::string> digests() const;
    // <base>/<repo>/resolve/<commit>/<path>, each part percent-encoded
    // where a URL needs it. Empty for a bundled file.
    std::string url(const std::string& base = "https://huggingface.co") const;
};

// One of the quantized checkpoints models.json offers for its checkpoint
// folder: the same model's tensors, rounded another way, in files of
// their own.
struct ModelCheckpoint {
    // What the installers call it ("nvidia"), and what the setup shows.
    std::string id;
    std::string name;
    // Where it comes from on Hugging Face, and one sentence about it; for
    // the user's eyes only (each file names its own source).
    std::string repo;
    std::string detail;
    // Every file of the checkpoint, each in the checkpoint folder.
    std::vector<ModelFile> files;

    int64_t totalBytes() const;
};

// models.json's "checkpoints": the choice of checkpoint for one folder.
// "files" names one of them (for installers that know no choice); an
// installer that does replaces every file of `dir` in "files" with the
// chosen checkpoint's files.
struct ModelCheckpoints {
    // The folder under models the choice is about.
    std::string dir;
    // The id of the choice taken when none is in place.
    std::string defaultId;
    // At least one, ids unique.
    std::vector<ModelCheckpoint> choices;

    // The choice with that id, or null.
    const ModelCheckpoint* find(const std::string& id) const;
};

// models.json: the model files a version of the server needs. It ships
// with the server's package and is copied to <root>\models.json; the
// server's own installer and ModelInstaller both read it.
struct ModelManifest {
    // The format models.json declares; this code reads format 1.
    int format = 0;
    std::vector<ModelFile> files;
    // The choice of checkpoint, where the manifest offers one: older
    // server packages do not, and then "files" is all there is.
    std::optional<ModelCheckpoints> checkpoints;

    // The files to install with the checkpoint `id`: every file of "files"
    // outside the checkpoint folder, then that checkpoint's files, as the
    // server's installer puts them together. "files" itself where the
    // manifest offers no choice, or `id` is empty or not one of them.
    std::vector<ModelFile> filesFor(const std::string& id) const;
    // This manifest with filesFor(id) as its files and no choice left: the
    // one list ModelInstaller installs, inspects and looks for.
    ModelManifest withCheckpoint(const std::string& id) const;
    // This manifest with its default checkpoint as the only choice: what
    // the application offers and installs. Nibbler supports one
    // checkpoint; older server packages offer a second one as well, which
    // is no longer supported. An installation that has only that one is
    // one whose model is not in place: the setup installs the default
    // one, and the job removes the other's files from the models folder
    // (never from a folder of the user's own). As it is where the
    // manifest offers no choice.
    ModelManifest defaultCheckpointOnly() const;

    // The bytes of "files"; of filesFor(id).
    int64_t totalBytes() const;
    int64_t totalBytes(const std::string& id) const;

    // The dense W4 side file: the entries of "files" in kSideFileDir. The
    // server reads it where it is there and writes faster with it; without
    // it, it runs all the same, slower. The user may leave it out
    // (settings.json "w4": false), and then it is neither downloaded nor
    // needed. Empty where the manifest has none (or its choice of
    // checkpoint is about that folder, which makes it no side file).
    static constexpr const char* kSideFileDir = "w4";
    std::vector<ModelFile> sideFiles() const;
    int64_t sideFileBytes() const;
    // This manifest without the side file's entries, its choice of
    // checkpoint kept: what an installation that leaves the file out
    // installs, inspects and needs.
    ModelManifest withoutSideFile() const;
    // The side file's entries alone, no choice: for asking whether it is
    // there.
    ModelManifest sideFileOnly() const;

    // Reads models.json's text. Anything malformed -- a field missing or of
    // the wrong type, a hash that is not 64 hex digits (in "sha256", or in
    // a "sha256Also" list where a file has one), a name that is not
    // one plain file name, the same file twice, a format newer than this
    // code reads, a "checkpoints" that is not as the files are (see
    // ModelCheckpoints; its files each in its folder, none twice in one
    // choice, the default one of the ids) -- is refused as a whole, with `error` (where given)
    // saying what was wrong: a manifest that is half understood would
    // install half a server.
    static std::optional<ModelManifest> parse(const std::string& json, std::string* error);
    // Reads `path` (UTF-8) and parses it.
    static std::optional<ModelManifest> load(const std::string& path, std::string* error);

    // A manifest written in the code: `files` at the top of one repository
    // on Hugging Face at a fixed commit, installed into models\<dir>.
    struct RepoFile {
        const char* name;
        int64_t size;
        const char* sha256;
    };
    static ModelManifest ofRepo(const char* dir, const char* repo, const char* commit,
                                std::initializer_list<RepoFile> files);
};

} // namespace nibbler
