#define NIBBLER_TEST_SUITE "TestModelManifest"
#include "NibblerTest.h"
#include "TempDir.h"

#include "core/utils/Paths.h"
#include "core/utils/StringUtils.h"
#include "server/ModelManifest.h"

#include <string>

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
      "size": 26083,
      "sha256": "a8ef46632c62dbc4a69372d806da844df0a7add1da899a8c9d4b973666f684e7",
      "source": {
        "repo": "RadixArk/Qwen4-35B-A3B-NVFP4",
        "commit": "7d83fac3c8f038eebf69d6373e332853fb5001a7",
        "path": "config.json"
      }
    },
    {
      "dir": "qwen4-nvfp4",
      "name": "model-00006-of-00011.safetensors",
      "size": 5001858732,
      "sha256": "ffb28872f4e6b7ded5d607543b3efe7a2e4227997cd6688b8d3a22da18c4899f",
      "source": {
        "repo": "RadixArk/Qwen4-35B-A3B-NVFP4",
        "commit": "7d83fac3c8f038eebf69d6373e332853fb5001a7",
        "path": "model-00006-of-00011.safetensors"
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
    NIBBLER_COMPARE(config.size, int64_t(26083));
    NIBBLER_COMPARE(config.sha256, std::string("a8ef46632c62dbc4a69372d806da844d"
                                               "f0a7add1da899a8c9d4b973666f684e7"));
    NIBBLER_COMPARE(config.repo, std::string("RadixArk/Qwen4-35B-A3B-NVFP4"));
    NIBBLER_COMPARE(config.commit, std::string("7d83fac3c8f038eebf69d6373e332853fb5001a7"));
    NIBBLER_COMPARE(config.path, std::string("config.json"));
    NIBBLER_VERIFY(!config.bundled);
    NIBBLER_COMPARE(config.key(), std::string("qwen4-nvfp4/config.json"));

    // Past 32 bits, as the weights are.
    NIBBLER_COMPARE(manifest->files[1].size, int64_t(5001858732));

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

    NIBBLER_COMPARE(manifest->totalBytes(), int64_t(26083) + 5001858732 + 2072 + 17);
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
