#pragma once

#include <cstdint>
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
    // 64 lower-case hex digits.
    std::string sha256;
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
    // <base>/<repo>/resolve/<commit>/<path>, each part percent-encoded
    // where a URL needs it. Empty for a bundled file.
    std::string url(const std::string& base = "https://huggingface.co") const;
};

// models.json: the model files a version of the server needs. It ships
// with the server's package and is copied to <root>\models.json; the
// server's own installer and ModelInstaller both read it.
struct ModelManifest {
    // The format models.json declares; this code reads format 1.
    int format = 0;
    std::vector<ModelFile> files;

    int64_t totalBytes() const;

    // Reads models.json's text. Anything malformed -- a field missing or of
    // the wrong type, a hash that is not 64 hex digits, a name that is not
    // one plain file name, the same file twice, a format newer than this
    // code reads -- is refused as a whole, with `error` (where given)
    // saying what was wrong: a manifest that is half understood would
    // install half a server.
    static std::optional<ModelManifest> parse(const std::string& json, std::string* error);
    // Reads `path` (UTF-8) and parses it.
    static std::optional<ModelManifest> load(const std::string& path, std::string* error);
};

} // namespace nibbler
