#define NIBBLER_TEST_SUITE "TestKernels"
#include "NibblerTest.h"

#include "FakeInstallation.h"

#include "core/Machine.h"
#include "server/Kernels.h"

using namespace nibbler;
using nibbler::test::contains;
using nibbler::test::FakeInstallation;
using Json = FakeInstallation::Json;

namespace {

std::string cardJson(const std::function<void(Json&)>& change)
{
    Json card = FakeInstallation::card("first", "First model");
    change(card);
    return card.dump();
}

} // namespace

NIBBLER_TEST_CASE(theOptionsAreRead)
{
    std::string error;
    const std::vector<Kernel> kernels = Kernels::parse(R"({"kernels":[
        {"name":"first","version":"2.1","commit":"abc","gpu":"nvidia","options":[
            {"name":"load-ms","key":"loadMs","title":"Loading time","help":"time","kind":"integer","default":"0","choices":[],"changes_output":false},
            {"name":"effort","key":"effort","help":"","kind":"choice","default":"low","choices":["low","high"],"changes_output":true},
            {"name":"later","key":"later","kind":"of a newer server","default":""}]},
        {"version":"no name"}]})", &error);
    NIBBLER_COMPARE(error, "");
    NIBBLER_COMPARE(kernels.size(), 1u);
    const Kernel& kernel = kernels.front();
    NIBBLER_COMPARE(kernel.version, "2.1");
    NIBBLER_COMPARE(kernel.options.size(), 3u);
    NIBBLER_VERIFY(kernel.option("loadMs") && kernel.option("loadMs") == kernel.option("load-ms"));
    NIBBLER_VERIFY(kernel.option("loadMs")->kind == KernelOption::Kind::Integer);
    NIBBLER_COMPARE(kernel.option("loadMs")->defaultText, "0");
    NIBBLER_COMPARE(kernel.option("loadMs")->title, "Loading time");
    NIBBLER_COMPARE(kernel.option("effort")->choices.size(), 2u);
    NIBBLER_VERIFY(kernel.option("effort")->changesOutput);
    NIBBLER_VERIFY(kernel.option("later")->kind == KernelOption::Kind::Text);
    NIBBLER_VERIFY(!kernel.option("nothing"));

    // None of them is in a section.
    NIBBLER_VERIFY(!kernel.sectionOf(*kernel.option("loadMs")) && !kernel.isSection(*kernel.option("loadMs")));

    NIBBLER_VERIFY(Kernels::parse("no JSON", &error).empty());
    NIBBLER_VERIFY(!error.empty());
}

NIBBLER_TEST_CASE(aFlagHasTheSectionOfThoseThatNameIt)
{
    const std::vector<Kernel> kernels = Kernels::parse(R"({"kernels":[{"name":"first","options":[
        {"name":"be-quick","key":"beQuick","kind":"flag","default":"off"},
        {"name":"part","key":"part","kind":"flag","default":"on","section":"be-quick"},
        {"name":"lost","key":"lost","kind":"flag","default":"on","section":"not-there"},
        {"name":"count","key":"count","kind":"integer","default":"1"},
        {"name":"of-a-number","key":"ofANumber","kind":"flag","default":"on","section":"count"},
        {"name":"deeper","key":"deeper","kind":"flag","default":"on","section":"part"}]}]})");
    NIBBLER_COMPARE(kernels.size(), 1u);
    const Kernel& kernel = kernels.front();
    NIBBLER_VERIFY(kernel.sectionOf(*kernel.option("part")) == kernel.option("beQuick"));
    NIBBLER_VERIFY(kernel.isSection(*kernel.option("beQuick")));
    // A section is a flag's that is there, and sections hold no sections.
    for (const char* key : { "beQuick", "lost", "count", "ofANumber", "deeper" })
        NIBBLER_VERIFY(!kernel.sectionOf(*kernel.option(key)));
    for (const char* key : { "part", "lost", "count" })
        NIBBLER_VERIFY(!kernel.isSection(*kernel.option(key)));
}

// The PC's name in packages and model.json.
NIBBLER_TEST_CASE(thisPcHasAName)
{
#ifdef _WIN32
    const std::string system = "win-";
#else
    const std::string system = "linux-";
#endif
    NIBBLER_COMPARE(Kernels::platform(), system + (Machine::kX64 ? "x64" : "arm64"));
}

NIBBLER_TEST_CASE(theServerDescribesItsKernels)
{
    FakeInstallation fake;
    fake.twoModels();
    std::string error;
    const std::vector<Kernel> kernels = Kernels::describe(fake.layout, &error);
    NIBBLER_COMPARE(error, "");
    NIBBLER_COMPARE(kernels.size(), 2u);
    NIBBLER_COMPARE(kernels.front().name, "first");
    NIBBLER_COMPARE(kernels.front().option("context")->defaultText, "8192");

    const FakeInstallation empty(false);
    NIBBLER_VERIFY(Kernels::describe(empty.layout, &error).empty());
    NIBBLER_COMPARE(error, "the server is not installed");
}

NIBBLER_TEST_CASE(aModelsCardIsRead)
{
    std::string error;
    const std::optional<ModelCard> card = ModelCard::parse(cardJson([](Json& c) {
        c["gpus"] = { "nvidia:12.1", "nvidia:8.9", "amd:gfx1151" };
        c["memory"] = { { "gpu_gib", 40 }, { "ram_gib", 20 } };
        c["memory_on"] = { { "nvidia:8.9", { { "gpu_gib", 6 }, { "ram_gib", 13 } } },
                           { "amd:gfx1151", { { "gpu_gib", 30 }, { "ram_gib", 5 } } } };
        c["options"] = { { "slots", 4 }, { "fast", true } };
        Json side = c["parts"][0];
        side["name"] = "side";
        side["folder"] = "side";
        side["option"] = "sideFile";
        side["file"] = "weights.bin";
        side["required"] = false;
        side["recommended"] = true;
        side["with"] = { { "quick", "a,b" } };
        side["without"] = { { "side", false } };
        side["gpus"] = Json::array({ "nvidia:12.1" });
        side["files"][0]["sha256_also"] = Json::array({ std::string(64, 'A') });
        c["parts"].push_back(side);
    }), &error);
    NIBBLER_COMPARE(error, "");
    NIBBLER_VERIFY(card.has_value());
    NIBBLER_COMPARE(card->title, "First model");
    NIBBLER_COMPARE(card->license.name, "MIT");
    NIBBLER_VERIFY(card->runsOn({ "nvidia:8.9" }) && card->runsOn({}));
    NIBBLER_VERIFY(!card->runsOn({ "nvidia:9.0" }) && !card->runsOn({ "intel:" }) && !card->runsOn({ "nvidia:9.0", "amd:gfx1103" }));
    NIBBLER_COMPARE(card->memoryFor({ "nvidia:12.1" }).gpuGib, 40.0);
    NIBBLER_COMPARE(card->memoryFor({ "nvidia:8.9" }).gpuGib, 6.0);
    NIBBLER_COMPARE(card->memoryFor({ "nvidia:8.9" }).ramGib, 13.0);
    // Of several, by the PC's first that it names.
    NIBBLER_COMPARE(card->gpuOf({ "nvidia:9.0", "amd:gfx1151", "nvidia:8.9" }), std::string("amd:gfx1151"));
    NIBBLER_COMPARE(card->memoryFor({ "nvidia:9.0", "amd:gfx1151" }).gpuGib, 30.0);
    NIBBLER_COMPARE(card->memoryFor({ "nvidia:12.1", "amd:gfx1151" }).gpuGib, 40.0);
    NIBBLER_COMPARE(card->memoryFor({}).gpuGib, 40.0);
    NIBBLER_COMPARE(card->modelPart()->folder, "first-model");
    NIBBLER_COMPARE(card->partsFor({ "nvidia:12.1" }).size(), 2u);
    NIBBLER_COMPARE(card->partsFor({ "nvidia:8.9" }).size(), 1u);
    NIBBLER_COMPARE(card->partsFor({ "amd:gfx1151", "nvidia:12.1" }).size(), 1u);
    NIBBLER_COMPARE(card->partsFor({}).size(), 2u);
    // One of unknown architecture is no refusal, and as good as none.
    for (const std::vector<std::string>& pc : { std::vector<std::string> { "amd:" }, { "nvidia:", "amd:gfx1103" }, { "nvidia:9.0", "amd:" } }) {
        NIBBLER_VERIFY(card->runsOn(pc) && card->gpuOf(pc).empty() && !card->unsureOf(pc).empty());
        NIBBLER_COMPARE(card->partsFor(pc).size(), 2u);
        NIBBLER_COMPARE(card->memoryFor(pc).gpuGib, 40.0);
    }
    // One that it names goes before it.
    NIBBLER_COMPARE(card->unsureOf({ "nvidia:", "amd:gfx1151" }), std::string());
    NIBBLER_COMPARE(card->gpuOf({ "nvidia:", "amd:gfx1151" }), std::string("amd:gfx1151"));
    const ModelPart side = card->parts.back();
    NIBBLER_VERIFY(!side.required && side.recommended);
    NIBBLER_COMPARE(side.pathIn("D:/x"), "D:/x/weights.bin");
    const ModelFile& file = side.files.front();
    NIBBLER_VERIFY(file.accepts(std::string(64, 'a')) && file.accepts(file.sha256) && !file.accepts(""));
    NIBBLER_COMPARE(file.url("https://host"), "https://host/example/test/resolve/abc/config.json");
}

// One that names no GPU runs on every PC, and has none there: a part for
// some is left out as soon as the PC's are known.
NIBBLER_TEST_CASE(aCardWithoutGpusRunsEverywhere)
{
    const std::optional<ModelCard> card = ModelCard::parse(cardJson([](Json& c) {
        Json side = c["parts"][0];
        side["name"] = side["folder"] = side["option"] = "side";
        side["gpus"] = { "amd:gfx1151", "nvidia:12.1" };
        c["parts"].push_back(side);
    }));
    NIBBLER_VERIFY(card.has_value());
    for (const std::vector<std::string>& pc : { std::vector<std::string>(), { "nvidia:12.1" }, { "amd:" } }) {
        NIBBLER_VERIFY(card->runsOn(pc));
        NIBBLER_COMPARE(card->gpuOf(pc), std::string());
        NIBBLER_COMPARE(card->partsFor(pc).size(), pc.empty() ? 2u : 1u);
    }
}

// The options that go with a part come and go with it, and stay out of the
// way of those that are to be kept.
NIBBLER_TEST_CASE(aPartBringsItsOptions)
{
    using Options = std::map<std::string, std::string>;
    ModelPart part;
    part.option = "sideFile";
    part.with = { { "quick", "a,b" }, { "more", "on" } };
    part.without = { { "side", "off" } };
    Options options { { "slots", "4" } };
    part.put(options, "D:/side");
    NIBBLER_VERIFY((options == Options { { "slots", "4" }, { "sideFile", "D:/side" }, { "quick", "a,b" }, { "more", "on" } }));
    part.put(options, "");
    NIBBLER_VERIFY((options == Options { { "slots", "4" }, { "side", "off" } }));
    options["more"] = "off";
    part.put(options, "D:/side", { "more" });
    NIBBLER_VERIFY((options == Options { { "slots", "4" }, { "sideFile", "D:/side" }, { "quick", "a,b" }, { "more", "off" } }));

    ModelCard card;
    card.options = { { "slots", "8" } };
    card.parts = { part };
    Options fresh;
    card.startOptions(fresh, {});
    NIBBLER_VERIFY((fresh == Options { { "slots", "8" }, { "side", "off" } }));
}

NIBBLER_TEST_CASE(aWrongCardSaysWhatIsWrong)
{
    const auto refused = [](const std::function<void(Json&)>& change) {
        std::string error;
        return ModelCard::parse(cardJson(change), &error) ? std::string("taken") : error;
    };
    NIBBLER_VERIFY(contains(refused([](Json& c) { c["format"] = 2; }), "format"));
    NIBBLER_VERIFY(contains(refused([](Json& c) { c.erase("kernel"); }), "no kernel"));
    NIBBLER_VERIFY(contains(refused([](Json& c) { c["parts"][0]["folder"] = "../up"; }), "no folder"));
    NIBBLER_VERIFY(contains(refused([](Json& c) { c["parts"][0]["files"][0]["sha256"] = "12"; }), "lacks"));
    for (const char* name : { "../up", "a/../b", "/a", "a/", "a//b", "c:a" })
        NIBBLER_VERIFY(contains(refused([name](Json& c) { c["parts"][0]["files"][0]["name"] = name; }), "lacks"));
    NIBBLER_COMPARE(refused([](Json& c) { c["parts"][0]["files"][0]["name"] = "encoder/a.bin"; }), "taken");
    NIBBLER_VERIFY(contains(refused([](Json& c) { c["parts"][0]["files"] = Json::array(); }), "no files"));
}

NIBBLER_TEST_CASE(theCardsStandBesideTheKernels)
{
    FakeInstallation fake;
    fake.addKernel("b", Json::object(), FakeInstallation::card("b", "Alpha"));
    fake.addKernel("a", Json::object(), FakeInstallation::card("a", "Beta"));
    fake.addKernel("bare");
    FakeInstallation::write(fake.layout.kernelsDir() + "/wrong/model.json", "{");
    const std::vector<ModelCard> cards = Kernels::cards(fake.layout);
    NIBBLER_COMPARE(cards.size(), 2u);
    NIBBLER_COMPARE(cards.front().title, "Alpha");
}
