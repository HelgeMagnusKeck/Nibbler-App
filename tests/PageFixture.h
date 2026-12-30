#pragma once

// What the tests of the application's pages share: an Application to draw
// with, a controller on an installation of the stand-in server
// (FakeInstallation.h), and the look for a widget on a page. Nothing here
// reaches the network: GitHub is a loopback server.

#include "FakeInstallation.h"

#include "app/ServerController.h"
#include "core/Machine.h"
#include "core/settings/SettingsManager.h"
#include "core/utils/Sha256.h"
#include "ui/Application.h"
#include "widgets/InfoBar.h"
#include "widgets/Label.h"
#include "widgets/PushButton.h"

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

namespace nibbler::test {

template <typename T>
void collect(Widget* root, std::vector<T*>& found)
{
    for (Widget* child : root->children()) {
        if (auto* match = dynamic_cast<T*>(child))
            found.push_back(match);
        collect(child, found);
    }
}

// The labels under `root`, depth first: the page's order, top to bottom.
inline std::vector<std::string> labelTexts(Widget* root)
{
    std::vector<Label*> labels;
    collect(root, labels);
    std::vector<std::string> texts;
    for (const Label* label : labels)
        texts.push_back(label->text());
    return texts;
}

inline ptrdiff_t indexOf(const std::vector<std::string>& texts, const std::string& text)
{
    const auto it = std::find(texts.begin(), texts.end(), text);
    return it == texts.end() ? -1 : it - texts.begin();
}

inline PushButton* button(Widget* root, const std::string& text)
{
    std::vector<PushButton*> buttons;
    collect(root, buttons);
    const auto it = std::find_if(buttons.begin(), buttons.end(), [&](PushButton* b) { return b->text() == text; });
    return it == buttons.end() ? nullptr : *it;
}

inline Label* labelSaying(Widget* root, const std::string& text)
{
    std::vector<Label*> labels;
    collect(root, labels);
    const auto it = std::find_if(labels.begin(), labels.end(), [&](Label* l) { return l->text() == text; });
    return it == labels.end() ? nullptr : *it;
}

inline std::unique_ptr<Application> theApplication;

// The application's object, once for a run: in NIBBLER_INIT_TEST_CASE. One
// that has drawn frames has to go before the run's end: endApplication() in
// NIBBLER_CLEANUP_TEST_CASE.
inline void startApplication()
{
    MainThread::adopt();
    endChildrenWithThisRun();
    clearSwitches();
    theApplication = std::make_unique<Application>("Nibbler test", Size(1000, 800));
}

inline void endApplication()
{
    theApplication.reset();
}

// A controller on a stand-in installation in a folder of its own, with a
// GitHub that has no release until `release` is set to one's JSON.
struct ServerFixture
{
    // `models`: with FakeInstallation::twoModels(), the first of which
    // loads in `loadMs`; `program` false: nothing installed.
    explicit ServerFixture(bool models = true, bool program = true, int loadMs = 0)
        : fake(program)
        , github([this](const LoopbackHttpServer::Request&) {
            LoopbackHttpServer::Reply reply;
            reply.contentType = "application/json";
            reply.status = release.empty() ? 404 : 200;
            reply.body = release.empty() ? "{\"message\":\"Not Found\"}" : release;
            return reply;
        })
        , settings(fake.dir.path() + "/settings.db")
    {
        if (models)
            fake.twoModels(loadMs);
        settings.server()->setFolder(fake.layout.root);
        controller = std::make_unique<ServerController>(settings.server());
        controller->setReleaseUrl(github.url("/latest"));
        known = waitFor([this] { return !controller->kernelsReading(); });
    }

    // Before the pages on it go.
    ~ServerFixture() { stop(); }

    bool stop()
    {
        controller->stop();
        return waitFor([this] { return !controller->serverActive(); });
    }
    bool start()
    {
        controller->start();
        return waitFor([this] { return controller->running() && controller->stats().reachable; });
    }
    bool loaded(const std::string& model, int ms = 20000)
    {
        return waitFor([&] {
            const ServerModel* its = controller->model(model);
            return its && its->state == ServerModel::State::Loaded && controller->modelBusy().empty();
        }, ms);
    }

    FakeInstallation fake;
    std::string release;
    LoopbackHttpServer github;
    SettingsManager settings;
    std::unique_ptr<ServerController> controller;
    // The kernels were read.
    bool known = false;
};

// This PC as the setup likes it.
inline PcFacts passingPc()
{
    PcFacts facts;
#ifdef _WIN32
    facts.architecture = Machine::kX64 ? "x64" : "ARM64";
#else
    facts.architecture = Machine::kX64 ? "x86_64" : "aarch64";
    facts.libcudaFound = 1;
#endif
    facts.nvidiaSmiFound = true;
    facts.gpus = { { Gpus::kNvidia, "12.1", "NVIDIA RTX Spark N1X", "621.47", 65536 } };
    facts.cudaSupported = PcCheck::kCuda;
    facts.memory.installedBytes = 128 * ServerMemory::kGiB;
    facts.memory.gpuBytes = 64 * ServerMemory::kGiB;
    facts.memory.ramBytes = 62 * ServerMemory::kGiB;
    facts.memory.mappableBytes = 46 * ServerMemory::kGiB;
    facts.freeDiskBytes = 500 * ServerMemory::kGiB;
    facts.diskName = "C:\\";
    return facts;
}

} // namespace nibbler::test
