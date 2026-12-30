#define NIBBLER_TEST_SUITE "TestScreenshots"
// Before anything that brings in windows.h: winsock2 has to come first.
#include "FakeKernelList.h"
#include "PageFixture.h"

#include "NibblerTest.h"

#include "app/CardBuilder.h"
#include "app/FlyoutView.h"
#include "app/HomePage.h"
#include "app/MainWindow.h"
#include "app/ModelCards.h"
#include "app/ModelOptionsPage.h"
#include "app/ModelsPage.h"
#include "app/NibblerApp.h"
#include "app/Services.h"
#include "app/SetupPage.h"
#include "app/TrayFlyout.h"
#include "theme/ThemeManager.h"
#include "widgets/NavigationView.h"
#include "widgets/ScrollArea.h"

#include <cstdio>
#include <cstdlib>
#include <format>
#include <fstream>

using namespace nibbler;
using namespace nibbler::test;

// Not tests: with NIBBLER_SHOTS set to a folder, the application's pages,
// drawn in their window and saved there as BMP files; skipped without it.
// NIBBLER_SHOTS_SERVER names an installation of a server to show in place of
// the stand-in's -- a copy made for this, never the user's: its default
// model is loaded.

namespace {

// The window's client area as the screen shows it, to a 32-bit BMP.
bool captureWindow(Window& window, const std::string& path)
{
    const auto hwnd = static_cast<HWND>(window.platformHandleRaw());
    RECT client = {};
    if (!hwnd || !GetClientRect(hwnd, &client) || client.right <= 0 || client.bottom <= 0)
        return false;
    HDC screen = GetDC(nullptr);
    HDC memory = CreateCompatibleDC(screen);
    BITMAPINFO info = {};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = client.right;
    info.bmiHeader.biHeight = -client.bottom;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(memory, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old = SelectObject(memory, bitmap);
    // PW_CLIENTONLY | PW_RENDERFULLCONTENT: what DWM shows of a flip-model
    // swap chain.
    bool ok = PrintWindow(hwnd, memory, 0x1 | 0x2) && bits;
    if (ok) {
        BITMAPFILEHEADER file = {};
        file.bfType = 0x4D42;
        file.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
        const DWORD size = static_cast<DWORD>(client.right) * static_cast<DWORD>(client.bottom) * 4;
        file.bfSize = file.bfOffBits + size;
        std::ofstream out(Paths::toFsPath(path), std::ios::binary);
        out.write(reinterpret_cast<const char*>(&file), sizeof(file));
        out.write(reinterpret_cast<const char*>(&info.bmiHeader), sizeof(BITMAPINFOHEADER));
        out.write(static_cast<const char*>(bits), size);
        ok = static_cast<bool>(out);
    }
    SelectObject(memory, old);
    DeleteObject(bitmap);
    DeleteDC(memory);
    ReleaseDC(nullptr, screen);
    return ok;
}

// Frames drawn and the queue run until `done` holds, for `ms` at most.
bool drawUntil(const std::function<bool()>& done, int ms = 20000)
{
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (!done()) {
        if (std::chrono::steady_clock::now() >= end)
            return false;
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        MainThread::drain();
        Timer::tick();
        Application::instance().requestFrame();
        Application::instance().renderFrame();
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
    return true;
}

struct Shots
{
    Shots() : folder(std::getenv("NIBBLER_SHOTS") ? std::getenv("NIBBLER_SHOTS") : "")
    {
        if (!folder.empty())
            Paths::makePath(folder);
    }
    bool take(Window& window, const std::string& name)
    {
        drawUntil([] { return false; }, 600);
        const std::string path = folder + "/" + name + ".bmp";
        const bool ok = captureWindow(window, path);
        std::printf("   %s %s\n", ok ? "saved" : "FAILED", path.c_str());
        return ok;
    }
    std::string folder;
};

struct AppFixture : ServerFixture
{
    std::unique_ptr<MainWindow> window;
    std::unique_ptr<NibblerApp> app;

    explicit AppFixture(bool setupDone, bool models = true)
        : ServerFixture(models)
    {
        settings.server()->setSetupDone(setupDone);
        settings.server()->setStartOnLaunch(false);
        if (const char* server = std::getenv("NIBBLER_SHOTS_SERVER"); server && *server)
            settings.server()->setFolder(ServerLayout::normalized(server));
        window = std::make_unique<MainWindow>();
        app = std::make_unique<NibblerApp>(window.get(), nullptr, settings.server());
        app->controller()->setReleaseUrl(github.url("/latest"));
        app->start();
        window->present();
        drawUntil([this] { return !app->controller()->kernelsReading(); });
    }
    ~AppFixture()
    {
        app->controller()->stop();
        waitFor([this] { return !app->controller()->serverActive(); });
        app.reset();
        window.reset();
    }
};

ScrollArea* scrollAreaIn(const Widget* widget)
{
    for (Widget* child : widget->children()) {
        if (auto* scroll = dynamic_cast<ScrollArea*>(child))
            return scroll;
        if (ScrollArea* scroll = scrollAreaIn(child))
            return scroll;
    }
    return nullptr;
}

} // namespace

NIBBLER_INIT_TEST_CASE()
{
    startApplication();
    Services::instance().initialize();
    ThemeManager::instance().attachSettings(Services::instance().settings()->personalization());
}

NIBBLER_CLEANUP_TEST_CASE()
{
    nibbler::test::endApplication();
    Services::instance().shutdown();
}

NIBBLER_TEST_CASE(thePages)
{
    Shots shots;
    if (shots.folder.empty())
        NIBBLER_SKIP("NIBBLER_SHOTS not set");
    AppFixture f(true);
    ServerController& c = *f.app->controller();
    NavigationView* nav = f.app->navigation();
    const auto page = [&](const char* title) {
        for (int i = 0; i < nav->count(); ++i)
            if (nav->itemText(i) == title)
                nav->setSelectedIndex(i);
    };
    const std::string first = c.settings().defaultName();
    f.window->resizeWindow(1100, 860);
    NIBBLER_VERIFY(shots.take(*f.window, "home-stopped"));
    page("Models");
    drawUntil([&] { return c.plan(first) != nullptr; });
    NIBBLER_VERIFY(shots.take(*f.window, "models"));
    f.window->resizeWindow(1100, 1500);
    NIBBLER_VERIFY(shots.take(*f.window, "models-tall"));
    for (const ModelEntry& entry : c.settings().models) {
        f.app->modelsPage()->cards()->optionsRequested.emit(entry.name);
        drawUntil([&] { return !f.app->optionsPage()->memoryPreview().busy(); });
        NIBBLER_VERIFY(shots.take(*f.window, "options-" + entry.name));
        // The rest of it, a screen at a time.
        ScrollArea* scroll = scrollAreaIn(f.app->optionsPage());
        NIBBLER_VERIFY(scroll != nullptr);
        for (int part = 2; scroll->scrollPosition() < scroll->maximumScroll(); ++part) {
            scroll->setScrollPosition(scroll->scrollPosition() + scroll->height() - 40);
            NIBBLER_VERIFY(shots.take(*f.window, std::format("options-{}-{}", entry.name, part)));
        }
        scroll->setScrollPosition(0);
        // Its sections open, off and on.
        bool sections = false;
        const Kernel* kernel = c.kernel(entry.kernel);
        for (const char* state : { "off", "on" }) {
            for (const KernelOption& option : kernel ? kernel->options : std::vector<KernelOption>())
                if (ExpanderHeader* section = f.app->optionsPage()->section(option.key)) {
                    section->setOpen(true);
                    f.app->optionsPage()->setValue(option.key, state);
                    sections = true;
                }
            drawUntil([&] { return !f.app->optionsPage()->memoryPreview().busy(); });
            if (sections)
                NIBBLER_VERIFY(shots.take(*f.window, "options-" + entry.name + "-sections-" + state));
        }
        f.app->optionsPage()->discard();
    }
    page("Server");
    NIBBLER_VERIFY(shots.take(*f.window, "server"));
    f.window->resizeWindow(1100, 860);
    page("Home");
    c.load(first);
    if (drawUntil([&] { return c.currentModel() && c.currentModel()->state == ServerModel::State::Loading; }, 3000))
        NIBBLER_VERIFY(shots.take(*f.window, "home-loading"));
    NIBBLER_VERIFY(drawUntil([&] { return c.currentModel() && c.currentModel()->state == ServerModel::State::Loaded; }));
    NIBBLER_VERIFY(shots.take(*f.window, "home-loaded"));
    page("Models");
    NIBBLER_VERIFY(shots.take(*f.window, "models-loaded"));
    page("Benchmark");
    NIBBLER_VERIFY(shots.take(*f.window, "benchmark"));
    page("Live view");
    NIBBLER_VERIFY(shots.take(*f.window, "live-view"));
    f.app->flyout()->showOver(nullptr);
    NIBBLER_VERIFY(shots.take(*f.app->flyout(), "flyout"));
    f.app->flyout()->dismiss();
}

// The Models page with what the list of kernels brings: models to be had,
// an update, a kernel that does not fit and one from elsewhere.
NIBBLER_TEST_CASE(theListOfKernels)
{
    Shots shots;
    if (shots.folder.empty())
        NIBBLER_SKIP("NIBBLER_SHOTS not set");
    using Json = FakeInstallation::Json;
    const auto cardOf = [](const char* kernel, const char* title) {
        Json card = FakeInstallation::card(kernel, title);
        card["about"] = "A model for conversation, code and tools.";
        // As large as a real one, to be seen on its way.
        card["parts"][0]["files"][1]["size"] = 24'000'000'000;
        return card;
    };
    AppFixture f(true);
    ServerController& c = *f.app->controller();
    FakeKernelList online;
    online.add("extra", Json::object(), cardOf("extra", "Extra model"), [](PackedFiles& files) {
        std::mt19937 generator(7);
        std::string noise(3u << 20, ' ');
        for (char& c : noise)
            c = static_cast<char>(generator() & 0xff);
        files["NOTICES.md"] = noise;
    });
    online.add("first", { { "version", "1.1.0" } }, FakeInstallation::card("first", "First model"));
    online.add("apart", { { "interface", 2 } }, FakeInstallation::card("apart", "Model for another server"));
    f.fake.addKernel("apart", { { "interface", 2 } }, FakeInstallation::card("apart", "Model for another server"), false);
    f.fake.addKernel("mine", Json::object(), FakeInstallation::card("mine", "My own model"), false);
    ServerSettings settings = c.settings();
    settings.models.push_back({ .name = "apart", .dir = f.fake.addModelFolder("apart files"), .kernel = "apart" });
    // Its files in the installation, to be deleted with it.
    const std::string own = f.fake.layout.modelsDir() + "/mine-model";
    for (const char* file : { "config.json", "weights.bin" })
        FakeInstallation::write(own + "/" + file, FakeInstallation::weights(file));
    settings.models.push_back({ .name = "mine", .dir = own, .kernel = "mine" });
    c.saveSettings(settings);
    c.setPcFacts(passingPc());
    c.setKernelListSource(online.source());
    c.reinspect();
    c.refreshKernelList(true);
    NavigationView* nav = f.app->navigation();
    for (int i = 0; i < nav->count(); ++i)
        if (nav->itemText(i) == "Models")
            nav->setSelectedIndex(i);
    f.window->resizeWindow(1100, 860);
    drawUntil([&] { return !c.kernelListReading() && !c.kernelsReading(); });
    ModelCards& cards = *f.app->modelsPage()->cards();
    NIBBLER_VERIFY(shots.take(*f.window, "kernels"));
    const auto openOnly = [&cards](const char* name) {
        for (const char* each : { "first", "second", "apart", "mine", "extra" })
            cards.setOpen(each, std::string(each) == name);
    };
    openOnly("apart");
    NIBBLER_VERIFY(shots.take(*f.window, "kernels-apart"));
    f.window->resizeWindow(1100, 1100);
    openOnly("mine");
    cards.click("mine", "Remove");
    cards.setRemoveFiles(true);
    NIBBLER_VERIFY(shots.take(*f.window, "kernels-remove"));
    cards.click("mine", "Cancel");
    openOnly("extra");
    online.setDelay(150);
    cards.click("extra", "Download");
    drawUntil([&] { return c.modelInstallState().bytesDone > (1 << 20); });
    NIBBLER_VERIFY(shots.take(*f.window, "kernels-download"));
    c.cancelModelInstall();
    drawUntil([&] { return !c.installing(); });
    // With a server that runs.
    c.load("first");
    drawUntil([&] { return c.loadedModel("routes") != nullptr; });
    openOnly("first");
    NIBBLER_VERIFY(shots.take(*f.window, "kernels-update"));
}

// The setup's models on a PC whose package brought no kernel; then without
// the list.
NIBBLER_TEST_CASE(theSetupWithoutKernels)
{
    Shots shots;
    if (shots.folder.empty())
        NIBBLER_SKIP("NIBBLER_SHOTS not set");
    AppFixture f(false, false);
    ServerController& c = *f.app->controller();
    FakeKernelList online;
    auto card = FakeInstallation::card("extra", "Extra model");
    card["parts"][0]["files"][1]["size"] = 24'000'000'000;
    online.add("extra", FakeInstallation::Json::object(), card);
    c.setPcFacts(passingPc());
    c.setKernelListSource(online.source());
    f.window->resizeWindow(1100, 860);
    online.setGone(true);
    f.app->setup()->showStep(SetupPage::ModelStep);
    drawUntil([&] { return !c.kernelListReading(); });
    NIBBLER_VERIFY(shots.take(*f.window, "setup-offline"));
    online.setGone(false);
    c.refreshKernelList(true);
    drawUntil([&] { return !c.offers().empty(); });
    NIBBLER_VERIFY(shots.take(*f.window, "setup-list"));
}

NIBBLER_TEST_CASE(theSetup)
{
    Shots shots;
    if (shots.folder.empty())
        NIBBLER_SKIP("NIBBLER_SHOTS not set");
    AppFixture f(false);
    ServerController& c = *f.app->controller();
    f.window->resizeWindow(1100, 860);
    drawUntil([&] { return !c.pcCheckRunning(); });
    const char* const names[] = { "setup-1-pc", "setup-2-server", "setup-3-models", "setup-4-done" };
    for (int step = 0; step < SetupPage::StepCount; ++step) {
        f.app->setup()->showStep(static_cast<SetupPage::Step>(step));
        drawUntil([&] { return !c.releaseFetching() && !c.pcCheckRunning() && c.plan(c.settings().defaultName()); }, 5000);
        NIBBLER_VERIFY(shots.take(*f.window, names[step]));
    }
}
