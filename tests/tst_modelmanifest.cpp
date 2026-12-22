#define NIBBLER_TEST_SUITE "TestModelManifest"
#include "NibblerTest.h"
#include "TempDir.h"

#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"
#include "server/ModelManifest.h"

#include <string>
#include <vector>

using namespace nibbler;
using nibbler::test::TempDir;

namespace {

// models.json as the server's package ships it, trimmed to a few of its
// files: the format, the "about" line it carries, a small file, one of the
// multi-gigabyte weights, a second config.json of another size in another
// folder, and a bundled file.
const char* const kSample = R"({
  "about": "The files the Nibbler server needs, by folder under <install>\\models.",
  "format": 1,
  "files": [
    {
      "dir": "qwen4-nvfp4",
      "name": "config.json",
      "size": 26082,
      "sha256": "1066b73057d266cc59c722ba2c0372f79c9928e9a0b95d15c91bdf78e9ad4e79",
      "source": {
        "repo": "nvidia/Qwen4-35B-A3B-NVFP4",
        "commit": "8e5a3e908c39c939720386f56dccabdcc4da79d1",
        "path": "config.json"
      }
    },
    {
      "dir": "qwen4-nvfp4",
      "name": "model-00001-of-00004.safetensors",
      "size": 20480479940,
      "sha256": "18e032207305f8b8c5f544c29edc2d9d239d0aa043a46d50b7ce3529690307d7",
      "source": {
        "repo": "nvidia/Qwen4-35B-A3B-NVFP4",
        "commit": "8e5a3e908c39c939720386f56dccabdcc4da79d1",
        "path": "model-00001-of-00004.safetensors"
      }
    },
    {
      "dir": "dflash2",
      "name": "config.json",
      "size": 2072,
      "sha256": "62812584d0cb5a1824a8141d7996cd546a97df952fe785a8e6e0c07e96a0801f",
      "source": {
        "repo": "RadixArk/Qwen4-35B-A3B-Dflash2",
        "commit": "162f0a55c9d0649a91eaf7d4514df15f6c5c95c8",
        "path": "config.json"
      }
    },
    {
      "dir": "w4",
      "name": "extra.json",
      "size": 17,
      "sha256": "5C2BC46F42E4836AF9EE2988D58F532E0EDE9373112C968990C3D8AA89870417",
      "source": "bundled"
    }
  ]
})";

// One file entry with `field` replaced by `value` (raw JSON), or left out
// when `value` is empty, in an otherwise good manifest.
std::string withFile(const std::string& field, const std::string& value)
{
    const std::pair<const char*, const char*> fields[] = {
        { "dir", R"("m")" },
        { "name", R"("a.safetensors")" },
        { "size", "12" },
        { "sha256", R"("0000000000000000000000000000000000000000000000000000000000000000")" },
        { "source", R"({"repo": "org/model", "commit": "abc", "path": "a.safetensors"})" },
    };
    std::string entry = "{";
    for (const auto& [name, fallback] : fields) {
        const std::string v = field == name ? value : fallback;
        if (v.empty())
            continue;
        if (entry.size() > 1)
            entry += ", ";
        entry += "\"" + std::string(name) + "\": " + v;
    }
    entry += "}";
    return R"({"format": 1, "files": [)" + entry + "]}";
}

void refuses(const std::string& row, const std::string& json)
{
    NIBBLER_DATA_ROW(row);
    std::string error;
    const auto manifest = ModelManifest::parse(json, &error);
    NIBBLER_VERIFY(!manifest);
    NIBBLER_VERIFY(!error.empty());
}

} // namespace

// The installer's own format reads as it is meant: every field, the
// bundled marker, the hash lower-cased as the installer compares it.
NIBBLER_TEST_CASE(parsesTheInstallersFormat)
{
    std::string error;
    const auto manifest = ModelManifest::parse(kSample, &error);
    NIBBLER_VERIFY(manifest.has_value());
    NIBBLER_COMPARE(error, std::string());
    NIBBLER_COMPARE(manifest->format, 1);
    NIBBLER_COMPARE(manifest->files.size(), size_t(4));

    const ModelFile& config = manifest->files[0];
    NIBBLER_COMPARE(config.dir, std::string("qwen4-nvfp4"));
    NIBBLER_COMPARE(config.name, std::string("config.json"));
    NIBBLER_COMPARE(config.size, int64_t(26082));
    NIBBLER_COMPARE(config.sha256, std::string("1066b73057d266cc59c722ba2c0372f7"
                                               "9c9928e9a0b95d15c91bdf78e9ad4e79"));
    NIBBLER_COMPARE(config.repo, std::string("nvidia/Qwen4-35B-A3B-NVFP4"));
    NIBBLER_COMPARE(config.commit, std::string("8e5a3e908c39c939720386f56dccabdcc4da79d1"));
    NIBBLER_COMPARE(config.path, std::string("config.json"));
    NIBBLER_VERIFY(!config.bundled);
    NIBBLER_COMPARE(config.key(), std::string("qwen4-nvfp4/config.json"));

    // Past 32 bits, as the weights are.
    NIBBLER_COMPARE(manifest->files[1].size, int64_t(20480479940));

    const ModelFile& draft = manifest->files[2];
    NIBBLER_COMPARE(draft.key(), std::string("dflash2/config.json"));
    NIBBLER_COMPARE(draft.url(),
                    std::string("https://huggingface.co/RadixArk/Qwen4-35B-A3B-Dflash2/resolve/"
                                "162f0a55c9d0649a91eaf7d4514df15f6c5c95c8/config.json"));

    const ModelFile& bundled = manifest->files[3];
    NIBBLER_VERIFY(bundled.bundled);
    NIBBLER_COMPARE(bundled.repo, std::string());
    NIBBLER_COMPARE(bundled.url(), std::string());
    NIBBLER_COMPARE(bundled.sha256, std::string("5c2bc46f42e4836af9ee2988d58f532e"
                                                "0ede9373112c968990c3d8aa89870417"));

    NIBBLER_COMPARE(manifest->totalBytes(), int64_t(26082) + 20480479940 + 2072 + 17);
}

// The URL takes another host (the tests' own), with or without a trailing
// slash, and encodes what a path cannot carry as it is.
NIBBLER_TEST_CASE(urlUsesTheBaseAndEncodes)
{
    ModelFile file;
    file.repo = "org/model";
    file.commit = "abc123";
    file.path = "sub dir/a#b.json";
    const std::string expected =
        "http://127.0.0.1:8000/org/model/resolve/abc123/sub%20dir/a%23b.json";
    NIBBLER_COMPARE(file.url("http://127.0.0.1:8000/"), expected);
    NIBBLER_COMPARE(file.url("http://127.0.0.1:8000"), expected);
}

// A good entry passes, so the rows below fail for their one change alone.
NIBBLER_TEST_CASE(theTemplateEntryIsGood)
{
    std::string error;
    const auto manifest = ModelManifest::parse(withFile("", ""), &error);
    NIBBLER_VERIFY(manifest.has_value());
    NIBBLER_COMPARE(manifest->files.front().key(), std::string("m/a.safetensors"));
    // A byte-order mark in front is not malformed.
    NIBBLER_VERIFY(ModelManifest::parse("\xEF\xBB\xBF" + withFile("", ""), &error).has_value());
}

// Anything malformed is refused as a whole, with a reason.
NIBBLER_TEST_CASE(refusesMalformedManifests)
{
    refuses("not JSON", "{ files: ");
    refuses("not an object", "[1, 2]");
    refuses("no format", R"({"files": []})");
    refuses("a newer format", R"({"format": 2, "files": [{"dir": "m"}]})");
    refuses("format as text", R"({"format": "1", "files": []})");
    refuses("no files", R"({"format": 1})");
    refuses("files not a list", R"({"format": 1, "files": {}})");
    refuses("an empty list", R"({"format": 1, "files": []})");
    refuses("an entry not an object", R"({"format": 1, "files": ["m/a"]})");

    refuses("no dir", withFile("dir", ""));
    refuses("no name", withFile("name", ""));
    refuses("no size", withFile("size", ""));
    refuses("no sha256", withFile("sha256", ""));
    refuses("no source", withFile("source", ""));

    refuses("dir climbing out", withFile("dir", R"("..")"));
    refuses("dir with a separator", withFile("dir", R"("a/b")"));
    refuses("dir with a backslash", withFile("dir", R"("a\\b")"));
    refuses("dir empty", withFile("dir", R"("")"));
    refuses("name climbing out", withFile("name", R"("..")"));
    refuses("name with a separator", withFile("name", R"("../a.safetensors")"));
    refuses("name with a backslash", withFile("name", R"("x\\a.safetensors")"));
    refuses("name with a drive", withFile("name", R"("C:a.safetensors")"));
    refuses("name a device", withFile("name", R"("NUL.json")"));
    refuses("name with a trailing dot", withFile("name", R"("a.")"));
    refuses("name with a wildcard", withFile("name", R"("a*.json")"));

    refuses("size negative", withFile("size", "-1"));
    refuses("size a fraction", withFile("size", "12.5"));
    refuses("size as text", withFile("size", R"("12")"));

    refuses("sha256 short", withFile("sha256", R"("abc")"));
    refuses("sha256 not hex", withFile("sha256", "\"zz" + std::string(62, '0') + "\""));
    refuses("sha256 a number", withFile("sha256", "12"));

    refuses("source another word", withFile("source", R"("web")"));
    refuses("source without repo", withFile("source", R"({"commit": "abc", "path": "a"})"));
    refuses("source without commit", withFile("source", R"({"repo": "o/m", "path": "a"})"));
    refuses("source without path", withFile("source", R"({"repo": "o/m", "commit": "abc"})"));
    refuses("commit with a slash",
            withFile("source", R"({"repo": "o/m", "commit": "a/b", "path": "a"})"));
    refuses("path climbing out",
            withFile("source", R"({"repo": "o/m", "commit": "abc", "path": "../a"})"));
    refuses("repo with an empty segment",
            withFile("source", R"({"repo": "o//m", "commit": "abc", "path": "a"})"));

    const auto entry = [](const std::string& dir, const std::string& name) {
        return R"({"dir": ")" + dir + R"(", "name": ")" + name + R"(", "size": 1, "sha256": ")"
             + std::string(64, '0') + R"(", "source": "bundled"})";
    };
    refuses("the same file twice, case aside", R"({"format": 1, "files": [)"
                                                   + entry("m", "a.json") + ", "
                                                   + entry("M", "A.json") + "]}");
}

// load() reads a file; a missing one is an error in words.
NIBBLER_TEST_CASE(loadReadsAFile)
{
    TempDir dir("nibbler-manifest");
    NIBBLER_VERIFY(dir.isValid());
    const std::string path = Paths::fromFsPath(Paths::toFsPath(dir.filePath("models.json")));
    NIBBLER_VERIFY(Paths::writeFileAtomically(path, kSample));

    std::string error;
    const auto manifest = ModelManifest::load(path, &error);
    NIBBLER_VERIFY(manifest.has_value());
    NIBBLER_COMPARE(manifest->files.size(), size_t(4));

    const auto missing = ModelManifest::load(path + ".missing", &error);
    NIBBLER_VERIFY(!missing);
    NIBBLER_VERIFY(!error.empty());
}

namespace {

// One file entry for the checkpoint tests: `dir`/`name`, `size` bytes,
// from `repo`.
std::string checkpointFile(const std::string& dir, const std::string& name, int size,
                           const std::string& repo = "org/model")
{
    return R"({"dir": ")" + dir + R"(", "name": ")" + name + R"(", "size": )"
         + std::to_string(size) + R"(, "sha256": ")" + std::string(64, 'a')
         + R"(", "source": {"repo": ")" + repo + R"(", "commit": "c0ffee", "path": ")" + name
         + R"("}})";
}

// A manifest as the server's 0.3.1 package has it, in small: "files" with
// the checkpoint folder q as the older checkpoint has it plus the
// drafter's folder d, and "checkpoints" offering both for q. `checkpoints`
// replaces the whole "checkpoints" value where given.
std::string withCheckpoints(const std::string& checkpoints = {})
{
    const std::string files = "[" + checkpointFile("q", "config.json", 10, "old/q") + ", "
                            + checkpointFile("q", "model-00001-of-00002.safetensors", 100, "old/q")
                            + ", "
                            + checkpointFile("q", "model-00002-of-00002.safetensors", 50, "old/q")
                            + ", " + checkpointFile("d", "model.safetensors", 7, "org/d") + "]";
    const std::string fallback =
        R"({"about": "a choice", "dir": "q", "default": "new", "choices": [)"
        R"({"id": "new", "name": "New", "repo": "new/q", "detail": "The new one.", "files": [)"
        + checkpointFile("q", "config.json", 11, "new/q") + ", "
        + checkpointFile("q", "model-00001-of-00001.safetensors", 140, "new/q") + "]}, "
        R"({"id": "old", "name": "Old", "repo": "old/q", "detail": "The old one.", "files": [)"
        + checkpointFile("q", "config.json", 10, "old/q") + ", "
        + checkpointFile("q", "model-00001-of-00002.safetensors", 100, "old/q") + ", "
        + checkpointFile("q", "model-00002-of-00002.safetensors", 50, "old/q") + "]}]}";
    return R"({"format": 1, "files": )" + files + R"(, "checkpoints": )"
         + (checkpoints.empty() ? fallback : checkpoints) + "}";
}

// "checkpoints" with one choice, its parts as given (raw JSON members).
std::string oneChoice(const std::string& choiceMembers, const std::string& dir = R"("q")",
                      const std::string& def = R"("x")")
{
    return R"({"dir": )" + dir + R"(, "default": )" + def + R"(, "choices": [{)" + choiceMembers
         + "}]}";
}

std::vector<std::string> keysOf(const std::vector<ModelFile>& files)
{
    std::vector<std::string> keys;
    for (const ModelFile& file : files)
        keys.push_back(file.key());
    return keys;
}

} // namespace

// "checkpoints" reads into its choices, each with its files; the files to
// install for a choice are "files" outside the checkpoint folder, then the
// choice's own, as install.ps1 puts them together.
NIBBLER_TEST_CASE(parsesTheChoiceOfCheckpoint)
{
    std::string error;
    const auto manifest = ModelManifest::parse(withCheckpoints(), &error);
    NIBBLER_COMPARE(error, std::string());
    NIBBLER_VERIFY(manifest.has_value());
    NIBBLER_COMPARE(manifest->files.size(), size_t(4));
    NIBBLER_VERIFY(manifest->checkpoints.has_value());
    const ModelCheckpoints& choices = *manifest->checkpoints;
    NIBBLER_COMPARE(choices.dir, std::string("q"));
    NIBBLER_COMPARE(choices.defaultId, std::string("new"));
    NIBBLER_COMPARE(choices.choices.size(), size_t(2));
    const ModelCheckpoint& fresh = choices.choices[0];
    NIBBLER_COMPARE(fresh.id, std::string("new"));
    NIBBLER_COMPARE(fresh.name, std::string("New"));
    NIBBLER_COMPARE(fresh.repo, std::string("new/q"));
    NIBBLER_COMPARE(fresh.detail, std::string("The new one."));
    NIBBLER_COMPARE(fresh.files.size(), size_t(2));
    NIBBLER_COMPARE(fresh.files[1].repo, std::string("new/q"));
    NIBBLER_COMPARE(fresh.totalBytes(), int64_t(151));
    NIBBLER_COMPARE(choices.choices[1].totalBytes(), int64_t(160));
    NIBBLER_VERIFY(choices.find("old") == &choices.choices[1]);
    NIBBLER_VERIFY(choices.find("nvidia") == nullptr);

    NIBBLER_COMPARE(keysOf(manifest->filesFor("new")),
                    (std::vector<std::string> { "d/model.safetensors", "q/config.json",
                                                "q/model-00001-of-00001.safetensors" }));
    NIBBLER_COMPARE(keysOf(manifest->filesFor("old")),
                    (std::vector<std::string> { "d/model.safetensors", "q/config.json",
                                                "q/model-00001-of-00002.safetensors",
                                                "q/model-00002-of-00002.safetensors" }));
    // The choice's file, not the one of the same name in "files".
    const std::vector<ModelFile> fresher = manifest->filesFor("new");
    NIBBLER_COMPARE(fresher[1].size, int64_t(11));
    // No choice, or one not offered: "files" as it stands.
    NIBBLER_COMPARE(keysOf(manifest->filesFor("")), keysOf(manifest->files));
    NIBBLER_COMPARE(keysOf(manifest->filesFor("nvidia")), keysOf(manifest->files));

    NIBBLER_COMPARE(manifest->totalBytes(), int64_t(10 + 100 + 50 + 7));
    NIBBLER_COMPARE(manifest->totalBytes("new"), int64_t(7 + 11 + 140));
    NIBBLER_COMPARE(manifest->totalBytes("old"), int64_t(7 + 160));

    // The one list the installer works on: no choice left in it.
    const ModelManifest one = manifest->withCheckpoint("new");
    NIBBLER_COMPARE(one.format, 1);
    NIBBLER_VERIFY(!one.checkpoints.has_value());
    NIBBLER_COMPARE(keysOf(one.files), keysOf(manifest->filesFor("new")));
    NIBBLER_COMPARE(one.totalBytes(), int64_t(158));
}

// A manifest without "checkpoints", as older server packages ship, is
// read as before: no choice, "files" for every id.
NIBBLER_TEST_CASE(aManifestWithoutChoiceIsAsBefore)
{
    std::string error;
    const auto manifest = ModelManifest::parse(kSample, &error);
    NIBBLER_VERIFY(manifest.has_value());
    NIBBLER_VERIFY(!manifest->checkpoints.has_value());
    NIBBLER_COMPARE(keysOf(manifest->filesFor("nvidia")), keysOf(manifest->files));
    NIBBLER_COMPARE(manifest->totalBytes("nvidia"), manifest->totalBytes());
    const ModelManifest one = manifest->withCheckpoint("");
    NIBBLER_COMPARE(one.files.size(), size_t(4));
}

// Older server packages offer a second checkpoint that is no longer
// supported: the application keeps the default one only, its files and
// "files" as they are. Without a choice nothing changes.
NIBBLER_TEST_CASE(onlyTheDefaultCheckpointIsOffered)
{
    std::string error;
    const auto manifest = ModelManifest::parse(withCheckpoints(), &error);
    NIBBLER_VERIFY(manifest.has_value());
    const ModelManifest one = manifest->defaultCheckpointOnly();
    NIBBLER_VERIFY(one.checkpoints.has_value());
    NIBBLER_COMPARE(one.checkpoints->choices.size(), size_t(1));
    NIBBLER_COMPARE(one.checkpoints->choices.front().id, std::string("new"));
    NIBBLER_COMPARE(one.checkpoints->defaultId, std::string("new"));
    NIBBLER_COMPARE(one.checkpoints->dir, std::string("q"));
    NIBBLER_VERIFY(one.checkpoints->find("old") == nullptr);
    NIBBLER_COMPARE(keysOf(one.filesFor("new")), keysOf(manifest->filesFor("new")));
    NIBBLER_COMPARE(keysOf(one.files), keysOf(manifest->files));
    // Asked for, the other one is no choice: "files" as it stands.
    NIBBLER_COMPARE(keysOf(one.filesFor("old")), keysOf(manifest->files));

    // The default listed second: still the one kept.
    const std::string second = std::string(R"({"dir": "q", "default": "b", "choices": [)")
                             + R"({"id": "a", "name": "A", "files": [)"
                             + checkpointFile("q", "a.safetensors", 1) + "]}, "
                             + R"({"id": "b", "name": "B", "files": [)"
                             + checkpointFile("q", "b.safetensors", 2) + "]}]}";
    const auto other = ModelManifest::parse(withCheckpoints(second), &error);
    NIBBLER_VERIFY(other.has_value());
    const ModelManifest b = other->defaultCheckpointOnly();
    NIBBLER_COMPARE(b.checkpoints->choices.size(), size_t(1));
    NIBBLER_COMPARE(b.checkpoints->choices.front().id, std::string("b"));

    const auto plain = ModelManifest::parse(kSample, &error);
    NIBBLER_VERIFY(plain.has_value());
    NIBBLER_VERIFY(!plain->defaultCheckpointOnly().checkpoints.has_value());
    NIBBLER_COMPARE(keysOf(plain->defaultCheckpointOnly().files), keysOf(plain->files));
}

// A "checkpoints" that is not as it should be refuses the whole manifest,
// as a bad entry of "files" does.
NIBBLER_TEST_CASE(refusesAMalformedChoiceOfCheckpoint)
{
    // The template choice is good, so each row fails for its one change.
    const std::string file = checkpointFile("q", "a.safetensors", 1);
    const std::string good = R"("id": "x", "name": "X", "files": [)" + file + "]";
    std::string error;
    NIBBLER_VERIFY(ModelManifest::parse(withCheckpoints(oneChoice(good)), &error).has_value());
    // Repo and detail may be left out.
    const auto bare = ModelManifest::parse(withCheckpoints(oneChoice(good)), &error);
    NIBBLER_COMPARE(bare->checkpoints->choices.front().repo, std::string());

    refuses("checkpoints not an object", withCheckpoints("[]"));
    refuses("no dir", withCheckpoints(R"({"default": "x", "choices": [{)" + good + "}]}"));
    refuses("dir not a plain name", withCheckpoints(oneChoice(good, R"("q/..")")));
    refuses("dir climbing out", withCheckpoints(oneChoice(good, R"("..")")));
    refuses("no default", withCheckpoints(R"({"dir": "q", "choices": [{)" + good + "}]}"));
    refuses("default empty", withCheckpoints(oneChoice(good, R"("q")", R"("")")));
    refuses("default none of the ids", withCheckpoints(oneChoice(good, R"("q")", R"("y")")));
    refuses("default another case", withCheckpoints(oneChoice(good, R"("q")", R"("X")")));
    refuses("no choices", withCheckpoints(R"({"dir": "q", "default": "x"})"));
    refuses("choices empty", withCheckpoints(R"({"dir": "q", "default": "x", "choices": []})"));
    refuses("choices not a list", withCheckpoints(R"({"dir": "q", "default": "x", "choices": {}})"));
    refuses("a choice not an object",
            withCheckpoints(R"({"dir": "q", "default": "x", "choices": ["x"]})"));

    refuses("no id", withCheckpoints(oneChoice(R"("name": "X", "files": [)" + file + "]")));
    refuses("id empty",
            withCheckpoints(oneChoice(R"("id": "", "name": "X", "files": [)" + file + "]")));
    refuses("id a number",
            withCheckpoints(oneChoice(R"("id": 1, "name": "X", "files": [)" + file + "]")));
    refuses("no name", withCheckpoints(oneChoice(R"("id": "x", "files": [)" + file + "]")));
    refuses("name empty",
            withCheckpoints(oneChoice(R"("id": "x", "name": "", "files": [)" + file + "]")));
    refuses("repo a number", withCheckpoints(oneChoice(good + R"(, "repo": 1)")));
    refuses("detail a list", withCheckpoints(oneChoice(good + R"(, "detail": [])")));
    refuses("no files", withCheckpoints(oneChoice(R"("id": "x", "name": "X")")));
    refuses("files empty", withCheckpoints(oneChoice(R"("id": "x", "name": "X", "files": [])")));
    refuses("files not a list",
            withCheckpoints(oneChoice(R"("id": "x", "name": "X", "files": {})")));
    refuses("a file malformed",
            withCheckpoints(oneChoice(R"("id": "x", "name": "X", "files": [{"dir": "q"}])")));
    refuses("a file without a hash",
            withCheckpoints(oneChoice(R"("id": "x", "name": "X", "files": [{"dir": "q", )"
                                      R"("name": "a", "size": 1, "source": "bundled"}])")));
    refuses("a file in another folder",
            withCheckpoints(oneChoice(R"("id": "x", "name": "X", "files": [)"
                                      + checkpointFile("d", "a.safetensors", 1) + "]")));
    refuses("a file twice, case aside",
            withCheckpoints(oneChoice(R"("id": "x", "name": "X", "files": [)" + file + ", "
                                      + checkpointFile("Q", "A.safetensors", 2) + "]")));

    const std::string two = R"({"dir": "q", "default": "x", "choices": [{)" + good + "}, {"
                          + good + "}]}";
    refuses("the same id twice", withCheckpoints(two));
    std::string twoCases = two;
    twoCases.replace(twoCases.rfind(R"("id": "x")"), 9, R"("id": "X")");
    refuses("the same id twice, case aside", withCheckpoints(twoCases));
}

// The dense W4 side file is "files"' entry in w4: listed on its own, and
// left out of a manifest that installs without it -- the choice of
// checkpoint kept, so filesFor() and the totals follow, less its bytes.
NIBBLER_TEST_CASE(theSideFileCanBeLeftOut)
{
    std::string json = withCheckpoints();
    const std::string side = checkpointFile("w4", "dense-nvfp4.safetensors", 30, "org/w4");
    json.replace(json.find("], \"checkpoints\""), 1, ", " + side + "]");
    std::string error;
    const auto manifest = ModelManifest::parse(json, &error);
    NIBBLER_COMPARE(error, std::string());
    NIBBLER_VERIFY(manifest.has_value());

    NIBBLER_COMPARE(keysOf(manifest->sideFiles()), (std::vector<std::string> { "w4/dense-nvfp4.safetensors" }));
    NIBBLER_COMPARE(manifest->sideFileBytes(), int64_t(30));
    NIBBLER_COMPARE(manifest->totalBytes("new"), int64_t(7 + 30 + 11 + 140));

    const ModelManifest without = manifest->withoutSideFile();
    NIBBLER_COMPARE(without.format, 1);
    NIBBLER_VERIFY(without.sideFiles().empty());
    NIBBLER_COMPARE(without.sideFileBytes(), int64_t(0));
    NIBBLER_VERIFY(without.checkpoints.has_value());
    NIBBLER_COMPARE(without.checkpoints->choices.size(), size_t(2));
    NIBBLER_COMPARE(keysOf(without.filesFor("new")),
                    (std::vector<std::string> { "d/model.safetensors", "q/config.json",
                                                "q/model-00001-of-00001.safetensors" }));
    NIBBLER_COMPARE(without.totalBytes("new"), int64_t(7 + 11 + 140));
    NIBBLER_COMPARE(without.totalBytes("old"), int64_t(7 + 160));
    NIBBLER_COMPARE(without.withCheckpoint("new").totalBytes(), int64_t(158));
    // The manifest itself keeps it.
    NIBBLER_COMPARE(manifest->files.size(), size_t(5));

    const ModelManifest only = manifest->sideFileOnly();
    NIBBLER_VERIFY(!only.checkpoints.has_value());
    NIBBLER_COMPARE(keysOf(only.files), (std::vector<std::string> { "w4/dense-nvfp4.safetensors" }));
    NIBBLER_COMPARE(only.totalBytes(), int64_t(30));

    // The folder as Windows compares names.
    std::string upper = json;
    upper.replace(upper.find(R"("dir": "w4")"), 11, R"("dir": "W4")");
    const auto shouted = ModelManifest::parse(upper, &error);
    NIBBLER_VERIFY(shouted.has_value());
    NIBBLER_COMPARE(shouted->sideFiles().size(), size_t(1));

    // A manifest without one: nothing to leave out.
    const auto plain = ModelManifest::parse(withCheckpoints(), &error);
    NIBBLER_VERIFY(plain->sideFiles().empty());
    NIBBLER_COMPARE(keysOf(plain->withoutSideFile().files), keysOf(plain->files));
    NIBBLER_COMPARE(plain->sideFileOnly().files.size(), size_t(0));

    // A choice of checkpoint about the folder w4 makes it the checkpoint's,
    // not a side file.
    const std::string w4Choice =
        R"({"format": 1, "files": [)" + checkpointFile("w4", "a.safetensors", 5) + R"(], "checkpoints": )"
        + oneChoice(R"("id": "x", "name": "X", "files": [)" + checkpointFile("w4", "a.safetensors", 5) + "]",
                    R"("w4")")
        + "}";
    const auto choice = ModelManifest::parse(w4Choice, &error);
    NIBBLER_VERIFY(choice.has_value());
    NIBBLER_VERIFY(choice->sideFiles().empty());
    NIBBLER_COMPARE(choice->withoutSideFile().files.size(), size_t(1));

    // The sample's bundled w4/extra.json is a side file too: by folder.
    const auto sample = ModelManifest::parse(kSample, &error);
    NIBBLER_COMPARE(sample->sideFiles().size(), size_t(1));
    NIBBLER_COMPARE(sample->withoutSideFile().files.size(), size_t(3));
}

namespace {

// The good entry of withFile() with "sha256Also" as `also` (raw JSON).
std::string withAlso(const std::string& also)
{
    return R"({"format": 1, "files": [{"dir": "m", "name": "a.safetensors", "size": 12, "sha256": ")"
         + std::string(64, '0') + R"(", "sha256Also": )" + also
         + R"(, "source": {"repo": "org/model", "commit": "abc", "path": "a.safetensors"}}]})";
}

} // namespace

// "sha256Also": other versions of a file that serve as well (a later
// revision of a checkpoint that changed only tensors the server never
// reads). Read lower-cased, the file's own digest and repeats left out;
// accepts() takes each of them and the file's own, in either case, and
// nothing else; digests() lists the file's own first. A manifest without
// the key reads as before: the one digest, and accepts() is equality.
NIBBLER_TEST_CASE(readsOtherVersionsAFileMayBe)
{
    const std::string own(64, '0');
    const std::string other = "0FB81E2C2937CF96BD6A0A45B764CD842B9DB8C413AEB9CACD5D773E724A8B33";
    const std::string lower = toLower(other);
    std::string error;
    const auto manifest =
        ModelManifest::parse(withAlso("[\"" + other + "\", \"" + lower + "\", \"" + own + "\"]"), &error);
    NIBBLER_COMPARE(error, std::string());
    NIBBLER_VERIFY(manifest.has_value());
    const ModelFile& file = manifest->files.front();
    NIBBLER_COMPARE(file.sha256, own);
    NIBBLER_COMPARE(file.sha256Also, std::vector<std::string> { lower });
    NIBBLER_COMPARE(file.digests(), (std::vector<std::string> { own, lower }));
    NIBBLER_VERIFY(file.accepts(own));
    NIBBLER_VERIFY(file.accepts(lower));
    NIBBLER_VERIFY(file.accepts(other));
    NIBBLER_VERIFY(!file.accepts(std::string(64, '1')));
    NIBBLER_VERIFY(!file.accepts(std::string()));

    // An empty list is none.
    const auto empty = ModelManifest::parse(withAlso("[]"), &error);
    NIBBLER_VERIFY(empty.has_value());
    NIBBLER_VERIFY(empty->files.front().sha256Also.empty());

    // Without the key, as every manifest before it.
    const auto plain = ModelManifest::parse(withFile("", ""), &error);
    NIBBLER_VERIFY(plain.has_value());
    const ModelFile& one = plain->files.front();
    NIBBLER_VERIFY(one.sha256Also.empty());
    NIBBLER_COMPARE(one.digests(), std::vector<std::string> { own });
    NIBBLER_VERIFY(one.accepts(own));
    NIBBLER_VERIFY(!one.accepts(lower));

    // In a checkpoint's choice too: its files are read as "files" are.
    const std::string shard = R"({"dir": "q", "name": "model-00001-of-00001.safetensors", "size": 140, )"
                              R"("sha256": ")"
                            + std::string(64, 'a') + R"(", "sha256Also": [")" + other
                            + R"("], "source": {"repo": "new/q", "commit": "c0ffee", )"
                              R"("path": "model-00001-of-00001.safetensors"}})";
    const auto choice = ModelManifest::parse(
        withCheckpoints(oneChoice(R"("id": "x", "name": "X", "files": [)" + shard + "]")), &error);
    NIBBLER_COMPARE(error, std::string());
    NIBBLER_VERIFY(choice.has_value());
    const std::vector<ModelFile> files = choice->filesFor("x");
    NIBBLER_COMPARE(files.back().sha256Also, std::vector<std::string> { lower });
    NIBBLER_VERIFY(files.back().accepts(other));
}

// A "sha256Also" that is not a list of 64-digit hashes is refused, the
// whole manifest with it, as a malformed "sha256" is.
NIBBLER_TEST_CASE(refusesMalformedOtherVersions)
{
    refuses("sha256Also not a list", withAlso("\"" + std::string(64, 'b') + "\""));
    refuses("sha256Also null", withAlso("null"));
    refuses("sha256Also with a short hash", withAlso(R"(["abc"])"));
    refuses("sha256Also with a number", withAlso("[12]"));
    refuses("sha256Also not hex", withAlso("[\"zz" + std::string(62, '0') + "\"]"));
    refuses("sha256Also one good, one bad", withAlso("[\"" + std::string(64, 'b') + "\", \"b\"]"));
}
