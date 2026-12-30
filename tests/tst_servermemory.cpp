#define NIBBLER_TEST_SUITE "TestServerMemory"
#include "NibblerTest.h"

#include "FakeInstallation.h"

#include "core/Machine.h"
#include "server/ServerMemory.h"

using namespace nibbler;
using nibbler::test::contains;
using nibbler::test::FakeInstallation;

namespace {

constexpr double kGiB = ServerMemory::kGiB;

} // namespace

NIBBLER_TEST_CASE(thePlanIsRead)
{
    std::string error = "before";
    const auto plans = ServerMemory::parsePlan(R"([
        {"model":"a","kernel":"first","context":131072,"slots":4,"device_fixed":1000,"pool_min":10,"pool_want":50,
         "pool_per_token":2.5,"pinned":300,"load_seconds":6.5,"detail":"","newer":1},
        {"model":"b","kernel":"","error":"no kernel can load D:/b"},
        {"model":"c","kernel":"first","detail":{"need":{"device":1},"options":{"reach":"off","piece":"8192","odd":3}}}])", &error);
    NIBBLER_VERIFY(plans.has_value());
    NIBBLER_COMPARE(error, "");
    NIBBLER_COMPARE(plans->size(), 3u);
    const ModelPlan& a = plans->front();
    NIBBLER_COMPARE(a.model, "a");
    NIBBLER_COMPARE(a.context, 131072);
    NIBBLER_COMPARE(a.slots, 4);
    NIBBLER_COMPARE(a.device(), 1050.0);
    NIBBLER_COMPARE(a.poolMin, 10.0);
    NIBBLER_COMPARE(a.poolPerToken, 2.5);
    NIBBLER_COMPARE(a.pinned, 300.0);
    NIBBLER_COMPARE(a.loadSeconds, 6.5);
    NIBBLER_VERIFY(a.options.empty());
    NIBBLER_COMPARE((*plans)[1].error, "No kernel can load D:/b.");
    NIBBLER_VERIFY((plans->back().options == std::map<std::string, std::string> { { "reach", "off" }, { "piece", "8192" } }));

    for (const char* wrong : { "", "{}", "error: x" }) {
        NIBBLER_DATA_ROW(wrong);
        error.clear();
        NIBBLER_VERIFY(!ServerMemory::parsePlan(wrong, &error));
        NIBBLER_VERIFY(!error.empty());
    }
}

// With the settings given, not the saved ones, whose file stays as it is. A
// model that cannot be loaded does not take the other's plan away.
NIBBLER_TEST_CASE(thePlanIsAskedOfTheServer)
{
    FakeInstallation fake;
    ServerSettings settings = fake.twoModels();
    std::string before;
    Paths::readFile(fake.layout.settingsFile(), &before);
    settings.models[0].options["context"] = "2048";
    settings.models[1].dir = fake.dir.path() + "/gone";
    std::string error;
    const auto plans = ServerMemory::plan(fake.layout, settings, &error);
    NIBBLER_COMPARE(error, "");
    NIBBLER_VERIFY(plans.has_value());
    NIBBLER_COMPARE(plans->size(), 2u);
    NIBBLER_COMPARE(plans->front().context, 2048);
    NIBBLER_COMPARE(plans->front().deviceFixed, 2 * kGiB);
    NIBBLER_COMPARE(plans->front().poolWant, kGiB / 8);
    NIBBLER_COMPARE(plans->front().pinned, kGiB / 4);
    NIBBLER_VERIFY(contains(plans->back().error, "has no config.json"));
    std::string after;
    Paths::readFile(fake.layout.settingsFile(), &after);
    NIBBLER_COMPARE(after, before);
}

NIBBLER_TEST_CASE(aPlanThatCannotBeHadSaysWhy)
{
    FakeInstallation empty(false);
    ServerSettings settings;
    settings.models = { { .name = "first", .dir = "D:/first", .kernel = "first" } };
    std::string error;
    NIBBLER_VERIFY(!ServerMemory::plan(empty.layout, settings, &error));
    NIBBLER_COMPARE(error, "the server is not installed");
}

NIBBLER_TEST_CASE(readsThisPc)
{
    const MemoryFacts facts = ServerMemory::read();
    NIBBLER_VERIFY(facts.ramBytes > kGiB);
    NIBBLER_VERIFY(facts.ramFreeBytes > 0 && facts.ramFreeBytes <= facts.ramBytes);
#ifdef _WIN32
    NIBBLER_VERIFY(facts.installedBytes >= facts.ramBytes);
    NIBBLER_VERIFY(!facts.unified);
#endif
}

#ifndef _WIN32
NIBBLER_TEST_CASE(meminfoIsRead)
{
    const MemoryFacts facts = ServerMemory::fromMeminfo("MemTotal:       125515776 kB\n"
                                                        "MemFree:        101234560 kB\n"
                                                        "MemAvailable:   104857600 kB\n"
                                                        "Hugepagesize:       2048 kB\n");
    NIBBLER_COMPARE(facts.ramBytes, 125515776.0 * 1024);
    NIBBLER_COMPARE(facts.ramFreeBytes, 100 * kGiB);
    // Arm's GPUs share it, a card in an x64 PC has its own.
    NIBBLER_COMPARE(facts.unified, !Machine::kX64);
}
#endif
