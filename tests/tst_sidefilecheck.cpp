#define NIBBLER_TEST_SUITE "TestSideFileCheck"
#include "NibblerTest.h"
#include "TempDir.h"

#include "app/DisplayText.h"
#include "app/SideFileCheck.h"
#include "core/utils/Paths.h"
#include "server/ModelManifest.h"

#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

// The W4 file the settings name held against the side file models.json
// lists: a file has to have its size, and in a folder the side file is the
// file named as it is, else the one *.safetensors of its size -- never a
// checkpoint's shard, which is a .safetensors too. The disk is faked, as
// the settings page's form is given it; one case reads a real folder.

using namespace nibbler;
using nibbler::test::TempDir;

namespace {

constexpr int64_t kSideBytes = 764667344;
constexpr int64_t kShardBytes = 20480480000;

// A folder of files and their sizes, as the check sees a disk.
struct FakeDisk {
    // Paths with forward slashes.
    std::map<std::string, int64_t> files;

    static std::string key(std::string path)
    {
        for (char& c : path)
            if (c == '\\')
                c = '/';
        while (path.size() > 1 && path.back() == '/')
            path.pop_back();
        return path;
    }

    void add(const std::string& path, int64_t bytes) { files[key(path)] = bytes; }

    SideFileCheck check(int64_t size = kSideBytes) const
    {
        SideFileCheck c;
        c.size = size;
        c.fileSize = [this](const std::string& path) -> std::optional<int64_t> {
            const auto it = files.find(key(path));
            if (it == files.end())
                return std::nullopt;
            return it->second;
        };
        c.filesIn = [this](const std::string& folder) -> std::optional<std::vector<std::string>> {
            const std::string prefix = key(folder) + "/";
            std::vector<std::string> names;
            bool any = false;
            for (const auto& [path, bytes] : files) {
                if (path.rfind(prefix, 0) != 0)
                    continue;
                any = true;
                const std::string rest = path.substr(prefix.size());
                if (rest.find('/') == std::string::npos)
                    names.push_back(rest);
            }
            if (!any)
                return std::nullopt;
            return names;
        };
        return c;
    }
};

// The path the check hands back for `name` in `folder`.
std::string inside(const std::string& folder, const std::string& name)
{
    return Paths::toNative(folder + "/" + name);
}

void addShards(FakeDisk& disk, const std::string& folder)
{
    for (int i = 1; i <= 4; ++i)
        disk.add(folder + "/model-0000" + std::to_string(i) + "-of-00004.safetensors", kShardBytes + i);
    disk.add(folder + "/config.json", 4000);
}

const char* const kModels = "D:/Models/nvidia-Qwen4-35B-NVFP4";

} // namespace

// The folder's dense-nvfp4.safetensors, at the size models.json gives.
NIBBLER_TEST_CASE(aFolderWithTheSideFileGivesItsPath)
{
    FakeDisk disk;
    disk.add("D:/Models/w4/dense-nvfp4.safetensors", kSideBytes);
    disk.add("D:/Models/w4/notes.txt", 12);
    const SideFileCheck::Result found = disk.check().inFolder("D:/Models/w4");
    NIBBLER_VERIFY(found.ok());
    NIBBLER_COMPARE(found.file, inside("D:/Models/w4", "dense-nvfp4.safetensors"));
    NIBBLER_COMPARE(found.problem, std::string());
    // The same as a path typed with backslashes and a trailing one.
    const SideFileCheck::Result typed = disk.check().check("D:\\Models\\w4\\");
    NIBBLER_VERIFY(typed.ok());
    NIBBLER_COMPARE(typed.file, Paths::toNative(std::string("D:\\Models\\w4\\") + "dense-nvfp4.safetensors"));
    // Its name in other letters is the same name, as on Windows.
    FakeDisk upper;
    upper.add("D:/Models/w4/Dense-NVFP4.safetensors", kSideBytes);
    NIBBLER_COMPARE(upper.check().inFolder("D:/Models/w4").file, inside("D:/Models/w4", "Dense-NVFP4.safetensors"));
}

// Under another name, the one .safetensors of the side file's size.
NIBBLER_TEST_CASE(aFolderWithOneFileOfTheSizeGivesThatFile)
{
    FakeDisk disk;
    disk.add("E:/Downloads/w4-side.safetensors", kSideBytes);
    disk.add("E:/Downloads/other.safetensors", kSideBytes - 1);
    // Of the size, but no .safetensors.
    disk.add("E:/Downloads/w4-side.bin", kSideBytes);
    const SideFileCheck::Result found = disk.check().inFolder("E:/Downloads");
    NIBBLER_VERIFY(found.ok());
    NIBBLER_COMPARE(found.file, inside("E:/Downloads", "w4-side.safetensors"));
}

// The checkpoint's folder: its shards are no side file, and the message
// says what the side file is.
NIBBLER_TEST_CASE(theCheckpointsFolderHasNoSideFile)
{
    FakeDisk disk;
    addShards(disk, kModels);
    const SideFileCheck::Result found = disk.check().inFolder(kModels);
    NIBBLER_VERIFY(!found.ok());
    NIBBLER_COMPARE(static_cast<int>(found.verdict), static_cast<int>(SideFileCheck::Verdict::NoneInFolder));
    NIBBLER_COMPARE(found.file, std::string());
    NIBBLER_COMPARE(found.problem, "No W4 side file in this folder: it is dense-nvfp4.safetensors ("
                                       + DisplayText::bytes(kSideBytes)
                                       + "). The checkpoint's model-*.safetensors files are not a side file.");
    NIBBLER_COMPARE(DisplayText::bytes(kSideBytes), std::string("729 MB"));
    NIBBLER_VERIFY(found.wrong());
    // A folder with nothing of the kind says only what the side file is.
    FakeDisk empty;
    empty.add("D:/Empty/readme.txt", 10);
    NIBBLER_COMPARE(empty.check().inFolder("D:/Empty").problem,
                    std::string("No W4 side file in this folder: it is dense-nvfp4.safetensors (729 MB)."));
    // A folder that is not there holds none either.
    NIBBLER_COMPARE(static_cast<int>(empty.check().inFolder("D:/Gone").verdict),
                    static_cast<int>(SideFileCheck::Verdict::NoneInFolder));
}

// Two of the size: the one named as the side file is; neither, a message
// naming both.
NIBBLER_TEST_CASE(twoFilesOfTheSizeTakeTheOneNamedAsTheSideFile)
{
    FakeDisk disk;
    disk.add("D:/W4/copy.safetensors", kSideBytes);
    disk.add("D:/W4/dense-nvfp4.safetensors", kSideBytes);
    const SideFileCheck::Result found = disk.check().inFolder("D:/W4");
    NIBBLER_VERIFY(found.ok());
    NIBBLER_COMPARE(found.file, inside("D:/W4", "dense-nvfp4.safetensors"));

    FakeDisk two;
    two.add("D:/W4/b.safetensors", kSideBytes);
    two.add("D:/W4/a.safetensors", kSideBytes);
    const SideFileCheck::Result neither = two.check().inFolder("D:/W4");
    NIBBLER_VERIFY(!neither.ok());
    NIBBLER_COMPARE(static_cast<int>(neither.verdict), static_cast<int>(SideFileCheck::Verdict::Ambiguous));
    NIBBLER_COMPARE(neither.problem, std::string("More than one file in this folder has the W4 side file's size "
                                                 "(a.safetensors, b.safetensors): enter the full path of the one "
                                                 "to use."));
}

// The side file's name at another size: an unfinished download, or
// another file; not taken, and said so.
NIBBLER_TEST_CASE(theSideFilesNameAtAnotherSizeIsNotIt)
{
    FakeDisk disk;
    disk.add("D:/W4/dense-nvfp4.safetensors", 1000);
    const SideFileCheck::Result found = disk.check().inFolder("D:/W4");
    NIBBLER_VERIFY(!found.ok());
    NIBBLER_COMPARE(found.problem, std::string("The dense-nvfp4.safetensors in this folder has 1,000 bytes, not "
                                               "764,667,344: it is not the W4 side file, or not all of it."));
    // Beside one of the right size under another name: that one.
    disk.add("D:/W4/full.safetensors", kSideBytes);
    NIBBLER_COMPARE(disk.check().inFolder("D:/W4").file, inside("D:/W4", "full.safetensors"));
}

// A path typed: a file of the size is the side file, a shard is not, a
// folder is the file in it, nothing is nothing.
NIBBLER_TEST_CASE(aPathIsAFileOfTheSizeOrAFolderWithIt)
{
    FakeDisk disk;
    addShards(disk, kModels);
    disk.add("D:/Models/w4/dense-nvfp4.safetensors", kSideBytes);
    const SideFileCheck check = disk.check();

    const std::string shard = std::string(kModels) + "/model-00001-of-00004.safetensors";
    const SideFileCheck::Result wrong = check.check(shard);
    NIBBLER_COMPARE(static_cast<int>(wrong.verdict), static_cast<int>(SideFileCheck::Verdict::WrongSize));
    NIBBLER_VERIFY(wrong.wrong());
    NIBBLER_COMPARE(wrong.problem, std::string("This is not the W4 side file: it has 20,480,480,001 bytes; "
                                               "dense-nvfp4.safetensors has 764,667,344. Checkpoint files don't "
                                               "work here."));

    const SideFileCheck::Result file = check.check("D:\\Models\\w4\\dense-nvfp4.safetensors");
    NIBBLER_VERIFY(file.ok());
    NIBBLER_COMPARE(file.file, std::string("D:\\Models\\w4\\dense-nvfp4.safetensors"));

    const SideFileCheck::Result folder = check.check("D:\\Models\\w4");
    NIBBLER_VERIFY(folder.ok());
    NIBBLER_COMPARE(folder.file, Paths::toNative("D:\\Models\\w4/dense-nvfp4.safetensors"));

    const SideFileCheck::Result checkpoint = check.check(kModels);
    NIBBLER_COMPARE(static_cast<int>(checkpoint.verdict), static_cast<int>(SideFileCheck::Verdict::NoneInFolder));

    const SideFileCheck::Result nothing = check.check("D:/Models/w4/gone.safetensors");
    NIBBLER_COMPARE(static_cast<int>(nothing.verdict), static_cast<int>(SideFileCheck::Verdict::Nothing));
    NIBBLER_VERIFY(!nothing.wrong());
    NIBBLER_COMPARE(nothing.problem, std::string("There is no file at this path."));
}

// Without models.json the size is not known: any file is taken, and a
// folder only by the side file's name.
NIBBLER_TEST_CASE(withoutModelsJsonNoSizeIsChecked)
{
    FakeDisk disk;
    addShards(disk, kModels);
    disk.add("D:/Models/w4/dense-nvfp4.safetensors", 5);
    const SideFileCheck check = disk.check(0);
    NIBBLER_VERIFY(check.check(std::string(kModels) + "/model-00001-of-00004.safetensors").ok());
    NIBBLER_COMPARE(check.inFolder("D:/Models/w4").file, inside("D:/Models/w4", "dense-nvfp4.safetensors"));
    NIBBLER_COMPARE(check.inFolder(kModels).problem,
                    std::string("No W4 side file in this folder: it is dense-nvfp4.safetensors. The checkpoint's "
                                "model-*.safetensors files are not a side file."));
    // Without a disk to look at, every path is taken as it is.
    const SideFileCheck blind;
    NIBBLER_VERIFY(!blind.looks());
    NIBBLER_VERIFY(blind.check("D:/anything").ok());
}

// The name and size models.json gives, and the real disk: a folder with
// the side file beside a shard.
NIBBLER_TEST_CASE(onDiskReadsModelsJsonsEntryAndTheFolder)
{
    ModelFile side;
    side.dir = ModelManifest::kSideFileDir;
    side.name = "w4-side.safetensors";
    side.size = 64;
    const SideFileCheck listed = SideFileCheck::onDisk({ side });
    NIBBLER_COMPARE(listed.name, std::string("w4-side.safetensors"));
    NIBBLER_COMPARE(listed.size, int64_t(64));
    NIBBLER_VERIFY(listed.looks());
    const SideFileCheck unlisted = SideFileCheck::onDisk({});
    NIBBLER_COMPARE(unlisted.name, std::string(SideFileCheck::kDefaultName));
    NIBBLER_COMPARE(unlisted.size, int64_t(0));

    TempDir dir("nibbler-sidefile");
    NIBBLER_VERIFY(dir.isValid());
    const std::string folder = Paths::fromFsPath(std::filesystem::path(dir.path()));
    const auto write = [&](const std::string& name, size_t bytes) {
        std::ofstream out(Paths::toFsPath(folder + "/" + name), std::ios::binary);
        out << std::string(bytes, 'x');
    };
    write("model-00001-of-00004.safetensors", 100);
    write("w4-side.safetensors", 64);
    std::filesystem::create_directories(Paths::toFsPath(folder + "/sub.safetensors"));
    const SideFileCheck::Result found = listed.inFolder(folder);
    NIBBLER_VERIFY(found.ok());
    NIBBLER_COMPARE(found.file, inside(folder, "w4-side.safetensors"));
    NIBBLER_COMPARE(listed.check(folder).file, found.file);
    NIBBLER_COMPARE(static_cast<int>(listed.check(folder + "/model-00001-of-00004.safetensors").verdict),
                    static_cast<int>(SideFileCheck::Verdict::WrongSize));
    NIBBLER_COMPARE(static_cast<int>(listed.check(folder + "/none.safetensors").verdict),
                    static_cast<int>(SideFileCheck::Verdict::Nothing));
}
