#define NIBBLER_TEST_SUITE "TestOldInstallations"
#include "NibblerTest.h"

#include "FakeInstallation.h"

#include "server/OldInstallations.h"

using namespace nibbler;
using nibbler::test::contains;
using nibbler::test::FakeInstallation;
using Json = FakeInstallation::Json;

namespace {

// The rules' file, with every kind of rule once.
const char* const kRules = R"({
  "installations": [
    { "kernel": "qwen4", "title": "Server A", "windows": "Old-A", "linux": "Old-A", "modelDir": "modelDir",
      "options": {"ctx": "context"}, "values": {"wide": {"true": null, "false": 0}},
      "zeroIsUnset": ["chunk"], "negativeIsUnset": ["wide"], "onlyWith": {"more": "ultra"},
      "with": {"ultra": {"more": true}}, "switched": [{"switch": "side", "value": "sideGroups", "option": "side", "otherwise": "all"}],
      "disk": {"folder": "diskDir", "option": "diskGib", "gib": 8} },
    { "kernel": "nano5", "title": "Server B", "windows": "Old-B", "linux": "Old-B", "modelDir": "modelDir",
      "options": {}, "values": {}, "zeroIsUnset": [], "negativeIsUnset": [], "onlyWith": {}, "with": {}, "switched": [],
      "disk": null } ],
  "inPlace": {"kernel": "qwen4", "settings": "settings.earlier.json"},
  "host": {"port": "port", "listen": "host", "apiKey": "apiKey", "allowedHosts": "allowedHosts", "imageFetch": "imageFetch"},
  "name": "alias"
})";

struct Two : FakeInstallation
{
    Two()
    {
        write(layout.root + "/installer/earlier-settings.json", kRules);
        Json side { { "name", "side" }, { "title", "Side" }, { "folder", "side-files" }, { "option", "sideFile" },
                    { "file", "side.bin" }, { "files", Json::array({ file("side.bin") }) }, { "recommended", true },
                    { "with", { { "quick", true } } }, { "without", { { "side", "none" } } } };
        const Json options = Json::array({ option("chunk", "chunk", "integer", "512", ""),
                                           option("wide", "wide", "integer", "64", ""),
                                           option("ultra", "ultra", "flag", "off", ""),
                                           option("more", "more", "flag", "off", ""),
                                           option("quick", "quick", "flag", "off", ""),
                                           option("side", "side", "choice", "", "", false, { "none", "all", "half" }),
                                           option("side-file", "sideFile", "path", "", ""),
                                           option("disk-gib", "diskGib", "integer", "0", "") });
        Json its = Json::object();
        its["options"] = options;
        addKernel("qwen4", its, card("qwen4", "Model A", { side }));
        addKernel("nano5", Json::object(), card("nano5", "Model B"));
        kernels = Kernels::describe(layout);
        cards = Kernels::cards(layout);
    }

    std::string old(const char* folder) const { return dir.path() + "/" + folder; }
    void settings(const char* folder, const Json& json) { write(old(folder) + "/settings.json", json.dump()); }
    TakenOver take(const EarlierServerSettings& kept = {}, ServerSettings into = {})
    {
        return OldInstallations::takeOver(layout, kept, kernels, cards, { "nvidia:12.1" }, std::move(into));
    }

    std::vector<Kernel> kernels;
    std::vector<ModelCard> cards;
};

using Options = std::map<std::string, std::string>;

} // namespace

NIBBLER_TEST_CASE(nothingIsFoundWhereNothingWas)
{
    Two two;
    NIBBLER_COMPARE(two.kernels.size(), 2u);
    NIBBLER_COMPARE(two.cards.size(), 2u);
    NIBBLER_VERIFY(!OldInstallations::any(two.layout, {}));
    NIBBLER_VERIFY(two.take().models.empty());
    two.settings("Old-A", { { "ctx", 1 } });
    NIBBLER_VERIFY(OldInstallations::any(two.layout, {}));
    // Without the rules' file nothing can be said of them.
    std::filesystem::remove(Paths::toFsPath(two.layout.root + "/installer/earlier-settings.json"));
    NIBBLER_VERIFY(!OldInstallations::any(two.layout, {}));
}

NIBBLER_TEST_CASE(theOptionsHaveTheirNewNames)
{
    Two two;
    const std::string model = two.addModelFolder("model a");
    two.settings("Old-A", { { "modelDir", model }, { "ctx", 131072 }, { "chunk", 0 }, { "wide", true }, { "ultra", true },
                            { "side", true }, { "diskDir", "D:/kv" }, { "gone", 1 }, { "port", 9001 }, { "listen", "0.0.0.0" },
                            { "apiKey", "secret" }, { "allowedHosts", "pc, laptop" }, { "imageFetch", false },
                            { "alias", "my-model" } });
    const TakenOver taken = two.take();
    NIBBLER_COMPARE(taken.models.size(), 1u);
    NIBBLER_COMPARE(taken.models.front(), "my-model");
    const ModelEntry& entry = taken.settings.models.front();
    NIBBLER_COMPARE(entry.dir, model);
    NIBBLER_COMPARE(entry.kernel, "qwen4");
    // `more` came with `ultra` unsaid; the side files were not there, and
    // the switch the settings had is not touched for it.
    NIBBLER_VERIFY((entry.options == Options { { "context", "131072" }, { "ultra", "on" }, { "more", "on" }, { "side", "all" },
                                               { "diskGib", "8" } }));
    NIBBLER_COMPARE(taken.settings.port, 9001);
    NIBBLER_COMPARE(taken.settings.host, "0.0.0.0");
    NIBBLER_COMPARE(taken.settings.apiKey, "secret");
    NIBBLER_COMPARE(taken.settings.allowedHosts.size(), 2u);
    NIBBLER_VERIFY(!taken.settings.imageFetch);
    NIBBLER_COMPARE(taken.settings.defaultModel, "my-model");
    NIBBLER_COMPARE(taken.notes.size(), 1u);
    NIBBLER_COMPARE(taken.notes.front(), "Server A, not taken over: the conversations saved on the disk so far, gone.");
}

// A setting that had no effect is none now; one that is what the kernel
// does anyway is not written.
NIBBLER_TEST_CASE(whatHadNoEffectIsLeftOut)
{
    Two two;
    two.settings("Old-A", { { "modelDir", two.addModelFolder("model a") }, { "ultra", false }, { "more", true },
                            { "wide", -1 }, { "chunk", 512 }, { "side", false }, { "sideGroups", "half" } });
    const TakenOver taken = two.take();
    NIBBLER_COMPARE(taken.models.size(), 1u);
    NIBBLER_VERIFY((taken.settings.models.front().options == Options { { "side", "none" } }));
    NIBBLER_VERIFY(taken.notes.empty());
    NIBBLER_COMPARE(taken.models.front(), "qwen4");
}

// The files of its own folder are used where they are, the part beside the
// model as well, with the options that go with it.
NIBBLER_TEST_CASE(theFilesAreUsedWhereTheyLie)
{
    Two two;
    for (const char* name : { "config.json", "weights.bin" })
        FakeInstallation::write(two.old("Old-A") + "/models/other name/" + name, FakeInstallation::weights(name));
    FakeInstallation::write(two.old("Old-A") + "/models/side-files/side.bin", FakeInstallation::weights("side.bin"));
    two.settings("Old-A", Json::object());
    const TakenOver taken = two.take();
    NIBBLER_COMPARE(taken.models.size(), 1u);
    const ModelEntry& entry = taken.settings.models.front();
    NIBBLER_VERIFY(contains(entry.dir, "Old-A/models/other name"));
    NIBBLER_COMPARE(entry.options.size(), 2u);
    NIBBLER_COMPARE(entry.options.at("quick"), "on");
    NIBBLER_VERIFY(contains(entry.options.at("sideFile"), "Old-A/models/side-files/side.bin"));
}

// The one whose folder is this server's now: its settings have another name
// there, and this server's own are never taken for them.
NIBBLER_TEST_CASE(theOneInTheSameFolderIsFound)
{
    Two two;
    EarlierServerSettings kept;
    kept.qwen.folder = two.layout.root;
    FakeInstallation::write(two.layout.settingsFile(), "{\"port\": 5, \"models\": []}");
    NIBBLER_VERIFY(!OldInstallations::any(two.layout, kept));
    for (const char* name : { "config.json", "weights.bin" })
        FakeInstallation::write(two.layout.modelsDir() + "/model a/" + name, FakeInstallation::weights(name));
    FakeInstallation::write(two.layout.root + "/settings.earlier.json", "{\"port\": 9001, \"ctx\": 8192}");
    NIBBLER_VERIFY(OldInstallations::any(two.layout, kept));
    const TakenOver taken = two.take(kept);
    NIBBLER_COMPARE(taken.models.size(), 1u);
    NIBBLER_COMPARE(taken.settings.port, 9001);
    NIBBLER_COMPARE(taken.settings.models.front().options.at("context"), "8192");
    NIBBLER_VERIFY(contains(taken.settings.models.front().dir, "/models/model a"));

    // Not yet renamed they count as well, and before those kept.
    FakeInstallation::write(two.layout.settingsFile(), "\xEF\xBB\xBF{\"port\": 9002, \"ctx\": 16384, \"models\": []}");
    const TakenOver found = two.take(kept);
    NIBBLER_COMPARE(found.settings.port, 9002);
    NIBBLER_COMPARE(found.settings.models.front().options.at("context"), "16384");
}

// What the application kept: another folder, its own list of options, and
// which one ran last.
NIBBLER_TEST_CASE(whatTheApplicationKeptCounts)
{
    Two two;
    EarlierServerSettings kept;
    kept.kind = "mistral";
    kept.qwen.folder = two.dir.path() + "/elsewhere";
    kept.qwen.modelFolder = two.addModelFolder("model a");
    kept.qwen.options = R"({"ctx": 4096, "chunk": 1024, "port": 1000})";
    kept.mistral.modelFolder = two.addModelFolder("model b");
    kept.mistral.options = R"({"port": 2000})";
    NIBBLER_VERIFY(OldInstallations::any(two.layout, kept));
    TakenOver taken = two.take(kept);
    NIBBLER_COMPARE(taken.models.size(), 2u);
    NIBBLER_COMPARE(taken.settings.port, 2000);
    NIBBLER_COMPARE(taken.settings.defaultModel, "nano5");
    NIBBLER_COMPARE(taken.settings.models.front().options.at("chunk"), "1024");
    NIBBLER_VERIFY(!taken.settings.models.front().options.contains("context"));

    // A second time there is nothing new, and the server's own settings
    // stay.
    taken.settings.port = 7000;
    const TakenOver again = two.take(kept, taken.settings);
    NIBBLER_VERIFY(again.models.empty());
    NIBBLER_VERIFY(again.settings == taken.settings);
}

NIBBLER_TEST_CASE(aModelThatIsGoneIsSaid)
{
    Two two;
    two.settings("Old-A", { { "modelDir", "Z:/nowhere" } });
    const TakenOver taken = two.take();
    NIBBLER_VERIFY(taken.models.empty());
    NIBBLER_COMPARE(taken.notes.size(), 1u);
    NIBBLER_VERIFY(contains(taken.notes.front(), "were not found"));
    NIBBLER_COMPARE(taken.settings.port, ServerSettings::kDefaultPort);
}
