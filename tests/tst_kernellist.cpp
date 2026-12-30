#define NIBBLER_TEST_SUITE "TestKernelList"
// Before anything that brings in windows.h: winsock2 has to come first.
#include "FakeKernelList.h"

#include "NibblerTest.h"

using namespace nibbler;
using namespace nibbler::test;
using Json = FakeInstallation::Json;
using Origin = KernelList::Origin;

// The list of kernels: what is taken from it and what is not, where it is
// read from, and which release is this PC's.

namespace {

const std::string kSum(64, 'a');

Json package(const std::string& url = "https://example.com/k.zip")
{
    return { { "url", url }, { "size", 1000 }, { "sha256", kSum } };
}

Json release(const std::string& name, const std::string& version, int api, const std::vector<std::string>& platforms)
{
    Json packages = Json::object();
    for (const std::string& platform : platforms)
        packages[platform] = package("https://example.com/" + version + "/" + platform);
    return { { "version", version }, { "interface", api }, { "model", FakeInstallation::card(name, "Model " + name) },
             { "packages", packages } };
}

Json listOf(const std::string& name, const Json& releases)
{
    return { { "format", 1 }, { "kernels", Json::array({ { { "name", name }, { "releases", releases } } }) } };
}

} // namespace

NIBBLER_CLEANUP()
{
    Kernels::setPlatform({});
}

NIBBLER_TEST_CASE(theReleaseGoesByInterfaceAndPlatform)
{
    Kernels::setPlatform("win-x64");
    const KernelList list = KernelList::parse(listOf("one", Json::array({
        release("one", "3.0.0", 3, { "win-arm64", "win-x64" }),
        release("one", "2.1.0", 2, { "win-arm64" }),
        release("one", "2.0.0", 2, { "win-x64" }),
        release("one", "1.0.0", 1, { "win-arm64" }),
    })).dump()).value_or(KernelList());
    const ListedKernel* one = list.kernel("one");
    NIBBLER_VERIFY(one != nullptr);
    NIBBLER_COMPARE(one->releases.size(), 4u);
    NIBBLER_COMPARE(one->releaseFor(3)->version, std::string("3.0.0"));
    NIBBLER_COMPARE(one->releaseFor(2)->version, std::string("2.0.0"));
    NIBBLER_COMPARE(one->releaseFor(2)->package()->url, std::string("https://example.com/2.0.0/win-x64"));
    NIBBLER_VERIFY(!one->releaseFor(1) && !one->releaseFor(4) && !one->releaseFor(0));
    Kernels::setPlatform("win-arm64");
    NIBBLER_COMPARE(one->releaseFor(2)->version, std::string("2.1.0"));
    NIBBLER_COMPARE(one->releaseFor(1)->card.title, std::string("Model one"));
}

NIBBLER_TEST_CASE(anUpdateIsNeverAnOlderOne)
{
    Kernels::setPlatform("win-x64");
    const KernelList list = KernelList::parse(listOf("one", Json::array({ release("one", "1.2.0", 2, { "win-x64" }) })).dump())
                                .value_or(KernelList());
    const auto updates = [&](const std::string& version, int api) {
        Kernels::Installed installed;
        installed.name = "one";
        installed.version = version;
        installed.api = api;
        return list.kernel("one")->updateFor(installed, 2) != nullptr;
    };
    NIBBLER_VERIFY(updates("1.1.9", 2) && updates("1.1.9", 1) && updates("", 0));
    NIBBLER_VERIFY(!updates("1.2.0", 2) && !updates("1.2.0", 0) && !updates("1.10.0", 2) && !updates("1.10.0", 1));
    // The same version, made for this server.
    NIBBLER_VERIFY(updates("1.2.0", 1));
}

NIBBLER_TEST_CASE(whatIsWrongIsLeftOut)
{
    const std::string platform = Kernels::platform();
    const auto good = [&] { return release("one", "1.0.0", 1, { platform }); };
    const std::pair<const char*, std::function<void(Json&)>> wrong[] = {
        { "no version", [](Json& r) { r.erase("version"); } },
        { "a version that is a path", [](Json& r) { r["version"] = "../1.0"; } },
        { "no interface", [](Json& r) { r["interface"] = "1"; } },
        { "interface 0", [](Json& r) { r["interface"] = 0; } },
        { "another kernel's model", [](Json& r) { r["model"]["kernel"] = "two"; } },
        { "no model", [](Json& r) { r.erase("model"); } },
        { "a model's folder outside", [](Json& r) { r["model"]["parts"][0]["folder"] = "../x"; } },
        { "a model's file outside", [](Json& r) { r["model"]["parts"][0]["files"][0]["name"] = "a/../../b"; } },
        { "a part's file outside", [](Json& r) { r["model"]["parts"][0]["file"] = "../b"; } },
        { "a file of no size", [](Json& r) { r["model"]["parts"][0]["files"][0]["size"] = 1e300; } },
    };
    for (const auto& [what, change] : wrong) {
        NIBBLER_DATA_ROW(what);
        Json bad = good();
        change(bad);
        NIBBLER_VERIFY(!KernelList::parse(listOf("one", Json::array({ bad })).dump())->kernel("one"));
        // The release beside it stays.
        const std::optional<KernelList> list = KernelList::parse(listOf("one", Json::array({ bad, good() })).dump());
        NIBBLER_COMPARE(list->kernel("one")->releases.size(), 1u);
    }

    const std::pair<const char*, Json> packages[] = {
        { "http", package("http://example.com/k.zip") },
        { "a host that looks local", package("http://127.0.0.1@example.com/k.zip") },
        { "another that does", package("http://localhost.example.com/k.zip") },
        { "a file", package("file:///C:/k.zip") },
        { "a space", package("https://example.com/k zip") },
        { "nothing", Json::object() },
        { "no size", { { "url", "https://example.com/k.zip" }, { "size", -1 }, { "sha256", kSum } } },
        { "size as text", { { "url", "https://example.com/k.zip" }, { "size", "1000" }, { "sha256", kSum } } },
        { "half a checksum", { { "url", "https://example.com/k.zip" }, { "size", 1000 }, { "sha256", "abc" } } },
        { "not even an object", 7 },
    };
    for (const auto& [what, entry] : packages) {
        NIBBLER_DATA_ROW(what);
        Json bad = good();
        bad["packages"][platform] = entry;
        const std::optional<KernelList> list = KernelList::parse(listOf("one", Json::array({ bad })).dump());
        NIBBLER_VERIFY(list && !list->kernel("one")->releaseFor(1));
    }

    for (const std::string name : { "", ".", "..", "a/b", "a\\b", "C:", "a b", "ends.", "\xc3\xa4", "x\ny" }) {
        NIBBLER_DATA_ROW(name);
        const std::optional<KernelList> list =
            KernelList::parse(listOf(name, Json::array({ release(name, "1.0.0", 1, { platform }) })).dump());
        NIBBLER_VERIFY(list && list->kernels.empty());
    }

    // Twice the same name, as Windows compares names: the first counts.
    Json twice = listOf("one", Json::array({ good() }));
    twice["kernels"].push_back({ { "name", "ONE" }, { "releases", Json::array({ release("ONE", "9.0.0", 1, { platform }) }) } });
    NIBBLER_COMPARE(KernelList::parse(twice.dump())->kernels.size(), 1u);
}

NIBBLER_TEST_CASE(whatIsNoListIsRefused)
{
    std::string error;
    for (const char* text : { "", "[]", "{", "<html>", "{\"format\": 1}", "{\"format\": 2, \"kernels\": []}",
                              "{\"kernels\": []}", "{\"format\": 1, \"kernels\": {}}" }) {
        NIBBLER_DATA_ROW(text);
        NIBBLER_VERIFY(!KernelList::parse(text, &error));
        NIBBLER_VERIFY(!error.empty());
    }
    // What it does not know is passed over.
    Json more = listOf("one", Json::array({ release("one", "1.0.0", 1, { Kernels::platform(), "amiga-68k" }) }));
    more["news"] = "soon";
    more["kernels"][0]["releases"][0]["stars"] = 5;
    more["kernels"].push_back(7);
    NIBBLER_COMPARE(KernelList::parse(more.dump(), &error)->kernels.size(), 1u);
    NIBBLER_COMPARE(error, std::string());
}

NIBBLER_TEST_CASE(filesComeFromHttpsOrThisComputer)
{
    for (const char* good : { "https://example.com/a.zip", "http://127.0.0.1:8000/a", "http://127.0.0.1/a",
                              "http://localhost:1/", "http://[::1]:9/a" })
        NIBBLER_VERIFY(KernelList::isAddress(good));
    for (const char* bad : { "", "https://", "https:///a", "http://example.com/a", "http://127.0.0.1", "http://127.0.0.1:80@x.com/a",
                             "http://127.0.0.10/a", "ftp://127.0.0.1/a", "C:/kernels.json", "https://a\nb" }) {
        NIBBLER_DATA_ROW(bad);
        NIBBLER_VERIFY(!KernelList::isAddress(bad));
    }
}

NIBBLER_TEST_CASE(theCopyStandsInForTheList)
{
    TempDir dir;
    const std::string copy = dir.path() + "/kernels.json";
    FakeInstallation::write(copy, listOf("old", Json::array({ release("old", "1.0.0", 1, { Kernels::platform() }) })).dump());
    FakeKernelList online;
    online.add("new", Json::object(), FakeInstallation::card("new", "New"));

    std::string error;
    KernelList list = KernelList::read(online.source(), copy, &error);
    NIBBLER_COMPARE(list.origin, Origin::Current);
    NIBBLER_VERIFY(list.kernel("new") && !list.kernel("old"));
    NIBBLER_COMPARE(error, std::string());

    online.setGone(true);
    list = KernelList::read(online.source(), copy, &error);
    NIBBLER_COMPARE(list.origin, Origin::Copy);
    NIBBLER_VERIFY(list.kernel("old") && !list.kernel("new"));
    NIBBLER_VERIFY(!error.empty());
    online.setGone(false);
    online.edit([](Json& served) { served["format"] = 2; });
    NIBBLER_COMPARE(KernelList::read(online.source(), copy, &error).origin, Origin::Copy);
    // Nor is one from over the network without a certificate.
    NIBBLER_COMPARE(KernelList::read({ "http://example.com/kernels.json", true }, copy, &error).origin, Origin::Copy);

    // One named by the user is the only one.
    NIBBLER_COMPARE(KernelList::read({ dir.path() + "/nowhere.json", false }, copy, &error).origin, Origin::None);
    NIBBLER_COMPARE(KernelList::read({ copy, false }, {}, &error).origin, Origin::Current);
    setSwitch("NIBBLER_KERNEL_LIST", copy);
    NIBBLER_COMPARE(KernelList::source().address, copy);
    NIBBLER_VERIFY(!KernelList::source().useCopy);
    setSwitch("NIBBLER_KERNEL_LIST", "");
    NIBBLER_VERIFY(KernelList::source().useCopy && KernelList::isAddress(KernelList::source().address));
}

NIBBLER_TEST_CASE(aSilentServerIsNotWaitedForLong)
{
    LoopbackHttpServer silent([](const LoopbackHttpServer::Request&) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1500));
        return LoopbackHttpServer::Reply();
    });
    // Broken off at once where nobody waits any more.
    std::atomic<bool> abort { false };
    std::thread later([&abort] {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        abort = true;
    });
    const auto begun = std::chrono::steady_clock::now();
    const KernelList list = KernelList::read({ silent.url("/"), false }, {}, nullptr, &abort);
    later.join();
    NIBBLER_COMPARE(list.origin, Origin::None);
    NIBBLER_VERIFY(std::chrono::steady_clock::now() - begun < std::chrono::milliseconds(1200));
}
