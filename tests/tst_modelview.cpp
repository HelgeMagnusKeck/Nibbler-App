#define NIBBLER_TEST_SUITE "TestModelView"
// Before anything that brings in windows.h: winsock2 has to come first.
#include "LoopbackHttpServer.h"

#include "NibblerTest.h"
#include "TempDir.h"
#include "TwoServers.h"

#include "app/FlyoutView.h"
#include "app/MainWindow.h"
#include "app/ModelViewPage.h"
#include "app/NibblerApp.h"
#include "app/RoutesFeed.h"
#include "app/ServerController.h"
#include "app/Services.h"
#include "app/TrayFlyout.h"
#include "core/MainThread.h"
#include "core/Timer.h"
#include "core/settings/SettingsManager.h"
#include "core/utils/Paths.h"
#include "server/ExpertOrder.h"
#include "server/ExpertRoutes.h"
#include "server/RoutesMonitor.h"
#include "theme/ThemeManager.h"
#include "ui/Application.h"
#include "ui/Layout.h"
#include "ui/Painter.h"
#include "widgets/ExpertGrid.h"
#include "widgets/InfoBar.h"
#include "widgets/NavigationView.h"
#include "widgets/PushButton.h"
#include "widgets/SpeedChart.h"

#include <imgui.h>

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <random>
#include <cstdio>
#include <algorithm>
#include <string>
#include <thread>
#include <vector>

using namespace nibbler;
using nibbler::test::LoopbackHttpServer;
using nibbler::test::TempDir;

// The Model view: the server's /api/routes read (every field, a 404, a
// reply without its fields, tokens dropped), the heat's fade -- the same
// over a second however many frames it takes -- the queue played out, the
// counts over the last tokens, the slot filter, the speed from the seq,
// the polling (only while the page is on show), and the page in the
// navigation. The server is a loopback stand-in; nothing reaches the real
// one.

namespace {

std::unique_ptr<Application> application;

bool waitFor(const std::function<bool()>& done, int ms)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (true) {
        MainThread::drain();
        // The page's timers too, which the frame loop would run.
        Timer::tick();
        if (done())
            return true;
        if (std::chrono::steady_clock::now() >= deadline)
            return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

void idle(int ms)
{
    waitFor([] { return false; }, ms);
}

int closedPort()
{
    LoopbackHttpServer gone([](const LoopbackHttpServer::Request&) { return LoopbackHttpServer::Reply(); });
    return gone.port();
}

// A token of `layers` layers, `topK` experts each: expert (base + k) % experts.
RouteToken token(int64_t seq, int slot, int layers, int experts, int topK, int base, const std::string& text = "x")
{
    RouteToken t;
    t.seq = seq;
    t.slot = slot;
    t.id = 100 + static_cast<int>(seq);
    t.text = text;
    for (int layer = 0; layer < layers; ++layer)
        for (int k = 0; k < topK; ++k)
            t.experts.push_back(static_cast<uint16_t>((base + k) % experts));
    return t;
}

std::string tokenJson(int64_t seq, int slot, int layers, int topK, int base, const std::string& text = "a")
{
    std::string out = "{\"seq\":" + std::to_string(seq) + ",\"slot\":" + std::to_string(slot) + ",\"id\":7,\"text\":\""
                    + text + "\",\"experts\":[";
    for (int i = 0; i < layers * topK; ++i) {
        if (i)
            out += ',';
        out += std::to_string((base + i) % 256);
    }
    return out + "]}";
}

std::string routesJson(int64_t next, bool dropped, const std::vector<std::string>& tokens)
{
    std::string out = "{\"layers\":40,\"experts\":256,\"next\":" + std::to_string(next)
                    + ",\"dropped\":" + (dropped ? "true" : "false") + ",\"tokens\":[";
    for (size_t i = 0; i < tokens.size(); ++i) {
        if (i)
            out += ',';
        out += tokens[i];
    }
    return out + "]}";
}

// The main window with the application's pages in it, the server's
// settings in a folder of the test's own.
struct AppFixture {
    TempDir dir { "nibbler-modelview" };
    std::unique_ptr<SettingsManager> settings;
    std::unique_ptr<MainWindow> window;
    std::unique_ptr<NibblerApp> app;

    AppFixture()
    {
        settings = std::make_unique<SettingsManager>(dir.path() + "/settings.db");
        settings->server()->setInstallFolder(dir.path() + "/Nibbler");
        window = std::make_unique<MainWindow>();
        app = std::make_unique<NibblerApp>(window.get(), nullptr, settings->server());
        // Never the user's server: a port nobody listens on.
        app->modelView()->setEndpoint(closedPort(), "");
    }
    ~AppFixture()
    {
        app.reset();
        window.reset();
    }
};

} // namespace

NIBBLER_INIT_TEST_CASE()
{
    MainThread::adopt();
    Services::instance().initialize();
    ThemeManager::instance().attachSettings(Services::instance().settings()->personalization());
    application = std::make_unique<Application>("Nibbler test", Size(1000, 800));
}

NIBBLER_CLEANUP_TEST_CASE()
{
    application.reset();
    Services::instance().shutdown();
}

// ---- reading the route ----

NIBBLER_TEST_CASE(aReplyIsReadWhole)
{
    const std::string body = routesJson(12, false, { tokenJson(10, 0, 40, 8, 0, "Hello"), tokenJson(11, 2, 40, 8, 5, " world") });
    const RoutesReply reply = parseRoutes(200, body);
    NIBBLER_VERIFY(reply.ok());
    NIBBLER_COMPARE(reply.layers, 40);
    NIBBLER_COMPARE(reply.experts, 256);
    NIBBLER_COMPARE(reply.topK, 8);
    NIBBLER_COMPARE(static_cast<long long>(reply.next), 12LL);
    NIBBLER_VERIFY(!reply.dropped);
    NIBBLER_COMPARE(reply.tokens.size(), size_t { 2 });
    const RouteToken& second = reply.tokens[1];
    NIBBLER_COMPARE(static_cast<long long>(second.seq), 11LL);
    NIBBLER_COMPARE(second.slot, 2);
    NIBBLER_COMPARE(second.id, 7);
    NIBBLER_COMPARE(second.text, std::string(" world"));
    NIBBLER_COMPARE(second.experts.size(), size_t { 320 });
    NIBBLER_COMPARE(static_cast<int>(second.experts[0]), 5);
    NIBBLER_COMPARE(static_cast<int>(second.experts[319]), (5 + 319) % 256);
}

NIBBLER_TEST_CASE(tokensDroppedAreSaid)
{
    NIBBLER_VERIFY(parseRoutes(200, routesJson(500, true, {})).dropped);
    NIBBLER_VERIFY(!parseRoutes(200, routesJson(500, false, {})).dropped);
    // Left out: none dropped.
    const RoutesReply plain = parseRoutes(200, R"({"layers":40,"experts":256,"next":3,"tokens":[]})");
    NIBBLER_VERIFY(plain.ok());
    NIBBLER_VERIFY(!plain.dropped);
    NIBBLER_COMPARE(plain.topK, 0);
}

NIBBLER_TEST_CASE(anOldServerAnswers404)
{
    const RoutesReply reply = parseRoutes(404, "Not Found");
    NIBBLER_VERIFY(reply.status == RoutesReply::Status::Unsupported);
    NIBBLER_VERIFY(parseRoutes(0, "").status == RoutesReply::Status::Unreachable);
    NIBBLER_VERIFY(parseRoutes(500, "{}").status == RoutesReply::Status::Invalid);
    NIBBLER_VERIFY(parseRoutes(401, "{}").status == RoutesReply::Status::Invalid);
}

NIBBLER_TEST_CASE(aReplyWithoutItsFieldsIsInvalid)
{
    const char* bodies[] = {
        "not json",
        "[]",
        R"({"experts":256,"next":1,"tokens":[]})",
        R"({"layers":40,"next":1,"tokens":[]})",
        R"({"layers":40,"experts":256,"tokens":[]})",
        R"({"layers":40,"experts":256,"next":1})",
        R"({"layers":"40","experts":256,"next":1,"tokens":[]})",
        R"({"layers":0,"experts":256,"next":1,"tokens":[]})",
        R"({"layers":40,"experts":256,"next":-1,"tokens":[]})",
    };
    for (const char* body : bodies) {
        NIBBLER_DATA_ROW(body);
        const RoutesReply reply = parseRoutes(200, body);
        NIBBLER_VERIFY(reply.status == RoutesReply::Status::Invalid);
        NIBBLER_VERIFY(!reply.error.empty());
    }
}

NIBBLER_TEST_CASE(aBrokenTokenIsLeftOut)
{
    const std::string good = tokenJson(1, 0, 40, 8, 0);
    const std::string body = routesJson(9, false, {
        good,
        R"({"seq":2,"slot":0,"id":1,"text":"a"})",                       // no experts
        tokenJson(3, 0, 40, 8, 0).replace(tokenJson(3, 0, 40, 8, 0).find("[") + 1, 2, ""), // 319 ids
        R"({"seq":4,"slot":0,"id":1,"text":"a","experts":[1,2]})",       // not 40 lists
        tokenJson(5, 0, 40, 4, 0),                                       // 4 a layer, not 8
        R"({"slot":0,"id":1,"text":"a","experts":[]})",                  // no seq
        "\"a string\"",
    });
    std::string outOfRange = tokenJson(6, 0, 40, 8, 0);
    outOfRange.replace(outOfRange.find("[") + 1, 1, "256");
    const std::string withRange = body.substr(0, body.size() - 2) + "," + outOfRange + "]}";
    const RoutesReply reply = parseRoutes(200, withRange);
    NIBBLER_VERIFY(reply.ok());
    NIBBLER_COMPARE(reply.tokens.size(), size_t { 1 });
    NIBBLER_COMPARE(static_cast<long long>(reply.tokens[0].seq), 1LL);
    NIBBLER_COMPARE(reply.topK, 8);
}

// ---- the heat ----

NIBBLER_TEST_CASE(theFadeIsTheSameAtAnyFrameRate)
{
    NIBBLER_VERIFY(std::abs(ExpertActivity::fadeFactor(0.4) * ExpertActivity::fadeFactor(0.6)
                            - ExpertActivity::fadeFactor(1.0)) < 1e-6);
    NIBBLER_COMPARE(ExpertActivity::fadeFactor(0.0), 1.0f);

    auto lit = [] {
        ExpertActivity a;
        a.setShape(4, 16, 2);
        a.push(token(1, 0, 4, 16, 2, 3));
        a.flush();
        return a;
    };
    ExpertActivity once = lit();
    ExpertActivity at60 = lit();
    ExpertActivity at144 = lit();
    NIBBLER_COMPARE(once.heat(0, 3), 1.0f);
    NIBBLER_COMPARE(once.heat(0, 0), 0.0f);
    once.advance(1.0);
    for (int i = 0; i < 60; ++i)
        at60.advance(1.0 / 60.0);
    for (int i = 0; i < 144; ++i)
        at144.advance(1.0 / 144.0);
    NIBBLER_VERIFY(std::abs(once.heat(0, 3) - at60.heat(0, 3)) < 1e-5f);
    NIBBLER_VERIFY(std::abs(once.heat(2, 4) - at144.heat(2, 4)) < 1e-5f);
    // About a second: nearly gone after one, still bright after a tenth.
    NIBBLER_VERIFY(once.heat(0, 3) < 0.05f);
    ExpertActivity short_ = lit();
    short_.advance(0.1);
    NIBBLER_VERIFY(short_.heat(0, 3) > 0.6f);
}

NIBBLER_TEST_CASE(aBurstIsPlayedOutTokenByToken)
{
    ExpertActivity a;
    a.setShape(2, 16, 1);
    for (int i = 0; i < 10; ++i)
        a.push(token(i + 1, 0, 2, 16, 1, i, "t" + std::to_string(i)));
    NIBBLER_COMPARE(a.queued(), 10);
    NIBBLER_VERIFY(a.idle() == false);
    a.advance(0.02);
    // ceil(10 * 0.02 / 0.08): three of the ten.
    NIBBLER_COMPARE(a.queued(), 7);
    NIBBLER_COMPARE(a.windowTokens(), 3);
    NIBBLER_COMPARE(static_cast<int>(a.currentExperts()[0]), 2);
    for (int i = 0; i < 20 && a.queued() > 0; ++i)
        a.advance(1.0 / 60.0);
    NIBBLER_COMPARE(a.queued(), 0);
    NIBBLER_COMPARE(a.windowTokens(), 10);
    NIBBLER_COMPARE(static_cast<int>(a.currentExperts()[0]), 9);
    NIBBLER_COMPARE(a.recentText().back(), std::string("t9"));
    NIBBLER_VERIFY(a.animating());
    // Nothing more: idle once kIdleSeconds pass.
    a.advance(ExpertActivity::kIdleSeconds);
    NIBBLER_VERIFY(a.idle());
    NIBBLER_VERIFY(!a.animating());
}

NIBBLER_TEST_CASE(usesAreCountedOverTheLastTokens)
{
    ExpertActivity a;
    a.setShape(2, 256, 2);
    // Expert 0 and 1 in every layer of 300 tokens.
    for (int i = 0; i < 300; ++i)
        a.push(token(i, 0, 2, 256, 2, 0));
    a.flush();
    NIBBLER_COMPARE(a.windowTokens(), ExpertActivity::kWindow);
    NIBBLER_COMPARE(a.uses(0, 0), 256);
    NIBBLER_COMPARE(a.uses(1, 1), 256);
    NIBBLER_COMPARE(a.uses(0, 2), 0);
    NIBBLER_VERIFY(std::abs(a.distinctShare(0) - 2.0 / 256.0) < 1e-9);
    // 32 tokens on other experts: the share's window holds them alone.
    for (int i = 0; i < ExpertActivity::kShareWindow; ++i)
        a.push(token(1000 + i, 0, 2, 256, 2, 2 + 2 * i));
    a.flush();
    NIBBLER_VERIFY(std::abs(a.distinctShare(1) - 64.0 / 256.0) < 1e-9);
    NIBBLER_COMPARE(a.uses(0, 0), 256 - ExpertActivity::kShareWindow);
    NIBBLER_COMPARE(a.uses(0, 2), 1);
    NIBBLER_COMPARE(static_cast<int>(a.recentText().size()), ExpertActivity::kRecentTokens);
}

NIBBLER_TEST_CASE(aTokensTextIsKeptOnOneLine)
{
    NIBBLER_COMPARE(ExpertActivity::lineText("a\nb"), std::string("a\xC2\xB6" "b"));
    NIBBLER_COMPARE(ExpertActivity::lineText("a\r\n\tb"), std::string("a\xC2\xB6 b"));
    NIBBLER_COMPARE(ExpertActivity::lineText(" caf\xC3\xA9"), std::string(" caf\xC3\xA9"));
}

// ---- the slot filter ----

NIBBLER_TEST_CASE(theSlotFilterKeepsOneRequest)
{
    ExpertActivity a;
    a.setShape(2, 16, 1);
    a.push(token(1, 0, 2, 16, 1, 1));
    a.push(token(2, 1, 2, 16, 1, 2));
    a.push(token(3, 0, 2, 16, 1, 3));
    a.flush();
    // All: every slot's tokens overlaid.
    NIBBLER_COMPARE(a.windowTokens(), 3);
    NIBBLER_COMPARE(a.recentSlots(), (std::vector<int> { 0, 1 }));

    a.setSlotFilter(1);
    NIBBLER_COMPARE(a.slotFilter(), 1);
    // Started over.
    NIBBLER_COMPARE(a.windowTokens(), 0);
    NIBBLER_COMPARE(a.heat(0, 1), 0.0f);
    NIBBLER_VERIFY(a.accepts(1));
    NIBBLER_VERIFY(!a.accepts(0));
    a.push(token(4, 0, 2, 16, 1, 4));
    a.push(token(5, 1, 2, 16, 1, 5));
    a.push(token(6, 2, 2, 16, 1, 6));
    a.flush();
    NIBBLER_COMPARE(a.windowTokens(), 1);
    NIBBLER_COMPARE(a.uses(0, 5), 1);
    NIBBLER_COMPARE(a.uses(0, 4), 0);
    // Every slot is still seen, for the selector.
    NIBBLER_COMPARE(a.recentSlots(), (std::vector<int> { 0, 1, 2 }));

    a.setSlotFilter(ExpertActivity::kAllSlots);
    NIBBLER_VERIFY(a.accepts(0) && a.accepts(2));
}

// ---- the speed ----

NIBBLER_TEST_CASE(theSpeedComesFromTheSeq)
{
    TokenRate rate;
    NIBBLER_COMPARE(rate.perSecond(), 0.0);
    // The first answer only sets where the count stands, however high.
    rate.add(10.0, 5000);
    NIBBLER_COMPARE(rate.perSecond(), 0.0);
    rate.add(10.5, 5100);
    NIBBLER_VERIFY(std::abs(rate.perSecond() - 200.0) < 1e-9);
    for (int i = 1; i <= 10; ++i)
        rate.add(10.5 + 0.1 * i, 5100 + 25 * i);
    // Over the last second: 250 a second.
    NIBBLER_VERIFY(std::abs(rate.perSecond() - 250.0) < 1e-6);
    // Standing still for a second: none.
    for (int i = 1; i <= 12; ++i)
        rate.add(11.5 + 0.1 * i, 5350);
    NIBBLER_COMPARE(rate.perSecond(), 0.0);
    // A server started again counts from the start: no negative speed.
    rate.add(13.0, 10);
    NIBBLER_COMPARE(rate.perSecond(), 0.0);
    rate.add(13.5, 60);
    NIBBLER_VERIFY(std::abs(rate.perSecond() - 100.0) < 1e-9);
}

// ---- the polling ----

NIBBLER_TEST_CASE(theMonitorAsksOnFromNext)
{
    std::mutex mutex;
    std::vector<std::string> paths;
    std::vector<std::string> keys;
    std::atomic<int> answered { 0 };
    LoopbackHttpServer server([&](const LoopbackHttpServer::Request& r) {
        {
            std::lock_guard lock(mutex);
            paths.push_back(r.path);
            keys.push_back(r.header("authorization"));
        }
        LoopbackHttpServer::Reply reply;
        reply.contentType = "application/json";
        const int n = ++answered;
        reply.body = routesJson(100 + n, false, { tokenJson(99 + n, 0, 40, 8, n) });
        return reply;
    });
    RoutesMonitor monitor;
    std::vector<RoutesReply> replies;
    monitor.received.connect(&monitor, [&replies](const RoutesReply& r) { replies.push_back(r); });
    monitor.setEndpoint(server.port(), "secret");
    monitor.start();
    NIBBLER_VERIFY(waitFor([&] { return replies.size() >= 3; }, 5000));
    monitor.stop();
    NIBBLER_VERIFY(replies[0].ok());
    NIBBLER_COMPARE(replies[0].tokens.size(), size_t { 1 });
    std::lock_guard lock(mutex);
    NIBBLER_COMPARE(paths[0], std::string("/api/routes?since=0"));
    NIBBLER_COMPARE(paths[1], std::string("/api/routes?since=101"));
    NIBBLER_COMPARE(paths[2], std::string("/api/routes?since=102"));
    NIBBLER_COMPARE(keys[0], std::string("Bearer secret"));
}

NIBBLER_TEST_CASE(anOldServerIsAskedRarely)
{
    std::atomic<int> asked { 0 };
    LoopbackHttpServer server([&](const LoopbackHttpServer::Request&) {
        ++asked;
        LoopbackHttpServer::Reply reply;
        reply.status = 404;
        reply.body = "Not Found";
        return reply;
    });
    RoutesMonitor monitor;
    std::vector<RoutesReply> replies;
    monitor.received.connect(&monitor, [&replies](const RoutesReply& r) { replies.push_back(r); });
    monitor.setEndpoint(server.port(), "");
    monitor.start();
    NIBBLER_VERIFY(waitFor([&] { return !replies.empty(); }, 5000));
    idle(400);
    monitor.stop();
    NIBBLER_VERIFY(replies.front().status == RoutesReply::Status::Unsupported);
    // Once in the 400 ms, not eight times.
    NIBBLER_COMPARE(asked.load(), 1);
    NIBBLER_COMPARE(replies.size(), size_t { 1 });
}

NIBBLER_TEST_CASE(thePageSaysWhenTheServerCannotReport)
{
    ModelViewPage page(nullptr);
    NIBBLER_VERIFY(page.notice()->isHidden());
    page.apply(parseRoutes(404, ""), 1.0);
    NIBBLER_VERIFY(!page.notice()->isHidden());
    NIBBLER_COMPARE(page.notice()->message(), std::string(ModelViewPage::kUnsupportedText));
    // A server that reports again: the notice goes.
    page.apply(parseRoutes(200, routesJson(10, false, {})), 2.0);
    NIBBLER_VERIFY(page.notice()->isHidden());
    NIBBLER_COMPARE(page.rateText(), std::string("0 tok/s"));
    page.apply(parseRoutes(200, routesJson(30, false, {})), 2.5);
    NIBBLER_COMPARE(page.rateText(), std::string("40 tok/s"));
}

NIBBLER_TEST_CASE(theSlotSelectorShowsWithSeveralRequests)
{
    ModelViewPage page(nullptr);
    page.apply(parseRoutes(200, routesJson(2, false, { tokenJson(1, 0, 40, 8, 0) })), 1.0);
    // One request: nothing to choose.
    NIBBLER_VERIFY(page.slotButtons().empty());
    page.apply(parseRoutes(200, routesJson(4, false, { tokenJson(2, 1, 40, 8, 0), tokenJson(3, 0, 40, 8, 9) })), 1.05);
    const std::vector<PushButton*> buttons = page.slotButtons();
    NIBBLER_COMPARE(buttons.size(), size_t { 3 });
    NIBBLER_COMPARE(buttons[0]->text(), std::string("All"));
    NIBBLER_COMPARE(buttons[1]->text(), std::string("Slot 0"));
    NIBBLER_COMPARE(buttons[2]->text(), std::string("Slot 1"));
    NIBBLER_VERIFY(buttons[0]->kind() == PushButton::Kind::Accent);
    buttons[2]->clicked.emit();
    NIBBLER_COMPARE(page.activity().slotFilter(), 1);
    NIBBLER_VERIFY(buttons[2]->kind() == PushButton::Kind::Accent);
    NIBBLER_VERIFY(buttons[0]->kind() == PushButton::Kind::Standard);
    // Only slot 1's tokens from now on.
    page.apply(parseRoutes(200, routesJson(6, false, { tokenJson(4, 0, 40, 8, 0), tokenJson(5, 1, 40, 8, 0) })), 1.1);
    NIBBLER_COMPARE(page.activity().queued(), 1);
}

NIBBLER_TEST_CASE(theGridSaysWhatACellStandsFor)
{
    ExpertActivity a;
    a.setShape(40, 256, 8);
    ExpertGrid grid(&a);
    grid.resize(1000, 400);
    NIBBLER_COMPARE(grid.cellText(3, 17), std::string("Layer 3, expert 17: no tokens yet"));
    a.push(token(1, 0, 40, 256, 8, 17));
    a.push(token(2, 0, 40, 256, 8, 100));
    a.flush();
    NIBBLER_COMPARE(grid.cellText(3, 17), std::string("Layer 3, expert 17: used by 1 of the last 2 tokens"));
    int layer = -1;
    int expert = -1;
    NIBBLER_VERIFY(!grid.cellAt(Point(0, 0), layer, expert));
    NIBBLER_VERIFY(grid.cellAt(Point(500, 5), layer, expert));
    NIBBLER_COMPARE(layer, 0);
    NIBBLER_VERIFY(expert > 64 && expert < 192);
}

NIBBLER_TEST_CASE(cellsAreTwoDevicePixelsApart)
{
    ExpertActivity a;
    a.setShape(40, 256, 8);
    ExpertGrid grid(&a);
    // Short rows (4.x logical) and tall ones, at 100 % and 150 %.
    const Size sizes[] = { Size(1000, 200), Size(1263, 937) };
    for (const float dpr : { 1.0f, 1.5f }) {
        for (const Size& size : sizes) {
            NIBBLER_DATA_ROW("dpr " + std::to_string(dpr) + ", " + std::to_string(size.width) + " x "
                             + std::to_string(size.height));
            grid.setDevicePixelRatio(dpr);
            grid.resize(size.width, size.height);
            NIBBLER_COMPARE(grid.devicePixelRatio(), dpr);
            auto device = [dpr](float v) { return v * dpr; };
            auto whole = [&](float v) { return std::abs(device(v) - std::round(device(v))) < 0.01f; };
            float least = 1e9f;
            float most = 0.0f;
            for (int c = 0; c < 256; ++c) {
                const RectF r = grid.cellRect(7, static_cast<float>(c));
                NIBBLER_VERIFY(whole(r.x) && whole(r.width) && whole(r.y) && whole(r.height));
                NIBBLER_VERIFY(device(r.width) >= 1.0f);
                least = std::min(least, device(r.width));
                most = std::max(most, device(r.width));
                if (c > 0) {
                    const RectF left = grid.cellRect(7, static_cast<float>(c - 1));
                    NIBBLER_COMPARE(std::lround(device(r.x - left.right())), 2L);
                }
            }
            // The remainder spread: cells differ by a pixel at most.
            NIBBLER_VERIFY(most - least <= 1.01f);
            for (int layer = 1; layer < 40; ++layer) {
                const RectF r = grid.cellRect(layer, 100.0f);
                const RectF above = grid.cellRect(layer - 1, 100.0f);
                NIBBLER_COMPARE(std::lround(device(r.y - above.bottom())), 2L);
                NIBBLER_VERIFY(device(r.height) >= 1.0f);
            }
            // The grid fills its room: the last row ends near the labels.
            const RectF last = grid.cellRect(39, 0.0f);
            NIBBLER_VERIFY(last.bottom() > static_cast<float>(size.height) * 0.8f);
            // Paths and hit tests keep to the cells' centres.
            for (const int expert : { 0, 1, 77, 128, 255 }) {
                for (const int layer : { 0, 13, 39 }) {
                    const PointF centre = grid.cellCentre(layer, expert);
                    const RectF r = grid.cellRect(layer, static_cast<float>(expert));
                    NIBBLER_VERIFY(std::abs(centre.x - r.center().x) < 0.001f);
                    NIBBLER_VERIFY(std::abs(centre.y - r.center().y) < 0.001f);
                    int l = -1;
                    int e = -1;
                    NIBBLER_VERIFY(grid.cellAt(Point(static_cast<int>(centre.x), static_cast<int>(centre.y)), l, e));
                    NIBBLER_COMPARE(l, layer);
                    NIBBLER_COMPARE(e, expert);
                }
            }
        }
    }
}

NIBBLER_TEST_CASE(thePageIsInTheNavigation)
{
    NIBBLER_NEEDS_ALL_SERVERS();
    AppFixture f;
    NavigationView* nav = f.app->navigation();
    ModelViewPage* page = f.app->modelView();
    NIBBLER_VERIFY(nav != nullptr);
    NIBBLER_VERIFY(page != nullptr);
    // The last item, after the benchmark.
    const int last = nav->count() - 1;
    NIBBLER_COMPARE(nav->itemText(last), std::string("Live view"));
    NIBBLER_COMPARE(nav->itemText(last - 1), std::string("Benchmark"));
    NIBBLER_VERIFY(page->isHidden());
    nav->setSelectedIndex(last);
    NIBBLER_VERIFY(!page->isHidden());
    nav->setSelectedIndex(last - 1);
    NIBBLER_VERIFY(page->isHidden());
}

NIBBLER_TEST_CASE(itPollsOnlyWhileOnShow)
{
    NIBBLER_NEEDS_ALL_SERVERS();
    AppFixture f;
    NavigationView* nav = f.app->navigation();
    ModelViewPage* page = f.app->modelView();
    nav->show();
    nav->setSelectedIndex(nav->count() - 1);
    // The window put away: nothing asked.
    NIBBLER_VERIFY(!page->isPolling());
    f.window->present();
    nav->setSelectedIndex(0);
    nav->setSelectedIndex(nav->count() - 1);
    NIBBLER_VERIFY(page->isPolling());
    // Left: stopped at once.
    nav->setSelectedIndex(0);
    NIBBLER_VERIFY(!page->isPolling());
    nav->setSelectedIndex(nav->count() - 1);
    NIBBLER_VERIFY(page->isPolling());
    // Nobody listens there: it says so, calmly.
    NIBBLER_VERIFY(waitFor([&] { return !page->notice()->isHidden(); }, 5000));
    f.window->hideWindow();
    idle(600);
    NIBBLER_VERIFY(!page->isPolling());
}

// ---- the paths ----

namespace {

// A token whose rank-0 expert in layer L is (base + 3 L) % experts, its
// other experts the next ones up.
RouteToken pathToken(int64_t seq, int slot, int layers, int experts, int topK, int base, const std::string& text = "p")
{
    RouteToken t;
    t.seq = seq;
    t.slot = slot;
    t.text = text;
    for (int layer = 0; layer < layers; ++layer)
        for (int k = 0; k < topK; ++k)
            t.experts.push_back(static_cast<uint16_t>((base + 3 * layer + 40 * k) % experts));
    return t;
}

MouseEvent mouseAt(int x, int y, MouseButton button = MouseButton::None)
{
    MouseEvent e;
    e.pos = Point(x, y);
    e.button = button;
    return e;
}

} // namespace

NIBBLER_TEST_CASE(aPathRunsThroughEachLayersFirstChoice)
{
    ExpertActivity a;
    a.setShape(40, 256, 8);
    ExpertGrid grid(&a);
    grid.resize(1000, 400);
    const RouteToken t = pathToken(1, 0, 40, 256, 8, 10);
    std::vector<PointF> points;
    grid.pathPoints(t.experts.data(), points);
    NIBBLER_COMPARE(points.size(), size_t { 40 });
    for (int layer = 0; layer < 40; ++layer) {
        NIBBLER_DATA_ROW("layer " + std::to_string(layer));
        const int expert = (10 + 3 * layer) % 256;
        NIBBLER_COMPARE(a.rankZero(t.experts.data(), layer), expert);
        const PointF centre = grid.cellCentre(layer, expert);
        NIBBLER_COMPARE(points[layer].x, centre.x);
        NIBBLER_COMPARE(points[layer].y, centre.y);
        // The point lies in that layer's row, in that expert's column.
        int l = -1;
        int e = -1;
        NIBBLER_VERIFY(grid.cellAt(Point(static_cast<int>(points[layer].x), static_cast<int>(points[layer].y)), l, e));
        NIBBLER_COMPARE(l, layer);
        NIBBLER_COMPARE(e, expert);
        if (layer > 0)
            NIBBLER_VERIFY(points[layer].y > points[layer - 1].y);
    }
    // Further right for a higher expert.
    NIBBLER_VERIFY(grid.cellCentre(0, 200).x > grid.cellCentre(0, 100).x);
    // No record, no points.
    grid.pathPoints(nullptr, points);
    NIBBLER_VERIFY(points.empty());
}

NIBBLER_TEST_CASE(theTrailIsTheNewestTokensFading)
{
    ExpertActivity a;
    a.setShape(4, 64, 2);
    NIBBLER_COMPARE(a.trailCount(), 0);
    NIBBLER_VERIFY(a.trailExperts(0) == nullptr);
    for (int i = 1; i <= 12; ++i)
        a.push(pathToken(i, 0, 4, 64, 2, i));
    a.flush();
    NIBBLER_COMPARE(a.trailCount(), ExpertActivity::kTrailPaths);
    // Newest first.
    for (int age = 0; age < a.trailCount(); ++age) {
        NIBBLER_DATA_ROW("age " + std::to_string(age));
        NIBBLER_COMPARE(static_cast<long long>(a.trailSeq(age)), 12LL - age);
        NIBBLER_COMPARE(a.rankZero(a.trailExperts(age), 0), 12 - age);
        NIBBLER_COMPARE(a.rankZero(a.trailExperts(age), 3), 12 - age + 9);
    }
    NIBBLER_VERIFY(a.trailExperts(ExpertActivity::kTrailPaths) == nullptr);
    // Played in one go, they still differ: each starts back from where
    // it stood -- all but the one just before the newest, which starts
    // where the newest is and glides back from there.
    NIBBLER_COMPARE(a.trailStrength(1), a.trailStrength(0));
    for (int age = 2; age < a.trailCount(); ++age)
        NIBBLER_VERIFY(a.trailStrength(age) < a.trailStrength(age - 1));
    // Settled: each path at its age, the newest at full strength.
    a.advance(0.25);
    NIBBLER_COMPARE(a.trailStrength(0), 1.0f);
    for (int age = 1; age < a.trailCount(); ++age) {
        NIBBLER_VERIFY(std::abs(a.trailAge(age) - static_cast<float>(age)) < 0.05f);
        NIBBLER_VERIFY(a.trailStrength(age) < a.trailStrength(age - 1));
    }
    NIBBLER_VERIFY(a.trailStrength(ExpertActivity::kTrailPaths - 1) < 0.1f);

    // A new token: the one before slides back smoothly, not at once.
    a.push(pathToken(13, 0, 4, 64, 2, 13));
    a.flush();
    NIBBLER_COMPARE(a.trailAge(0), 0.0f);
    NIBBLER_VERIFY(a.trailAge(1) < 0.01f);
    a.advance(0.03);
    NIBBLER_VERIFY(a.trailAge(1) > 0.2f && a.trailAge(1) < 0.8f);
    a.advance(0.2);
    NIBBLER_VERIFY(std::abs(a.trailAge(1) - 1.0f) < 0.05f);

    // Nothing more written: the whole trail fades out.
    a.advance(ExpertActivity::kIdleSeconds);
    NIBBLER_VERIFY(a.trailStrength(0) < 0.05f);
}

NIBBLER_TEST_CASE(theTrailFadesAlikeAtAnyFrameRate)
{
    auto burst = [] {
        ExpertActivity a;
        a.setShape(4, 64, 2);
        for (int i = 1; i <= 5; ++i)
            a.push(pathToken(i, 0, 4, 64, 2, i));
        a.flush();
        return a;
    };
    ExpertActivity once = burst();
    ExpertActivity at60 = burst();
    ExpertActivity at144 = burst();
    // Through the glide and into the fade.
    once.advance(0.5);
    for (int i = 0; i < 30; ++i)
        at60.advance(1.0 / 60.0);
    for (int i = 0; i < 72; ++i)
        at144.advance(1.0 / 144.0);
    for (int age = 0; age < once.trailCount(); ++age) {
        NIBBLER_DATA_ROW("age " + std::to_string(age));
        NIBBLER_VERIFY(std::abs(once.trailStrength(age) - at60.trailStrength(age)) < 1e-4f);
        NIBBLER_VERIFY(std::abs(once.trailStrength(age) - at144.trailStrength(age)) < 1e-4f);
    }
    NIBBLER_VERIFY(once.trailFade() < 1.0f && once.trailFade() > 0.0f);
}

NIBBLER_TEST_CASE(theSlotFilterMakesTheTrail)
{
    ExpertActivity a;
    a.setShape(4, 64, 2);
    a.setSlotFilter(1);
    for (int i = 1; i <= 10; ++i)
        a.push(pathToken(i, i % 2, 4, 64, 2, i));
    a.flush();
    // Only slot 1's: seqs 9, 7, 5, 3, 1.
    NIBBLER_COMPARE(a.trailCount(), 5);
    for (int age = 0; age < a.trailCount(); ++age)
        NIBBLER_COMPARE(static_cast<long long>(a.trailSeq(age)), 9LL - 2 * age);
    // Another slot: the trail starts over.
    a.setSlotFilter(0);
    NIBBLER_COMPARE(a.trailCount(), 0);
    a.push(pathToken(11, 1, 4, 64, 2, 11));
    a.push(pathToken(12, 0, 4, 64, 2, 12));
    a.flush();
    NIBBLER_COMPARE(a.trailCount(), 1);
    NIBBLER_COMPARE(static_cast<long long>(a.trailSeq(0)), 12LL);
}

NIBBLER_TEST_CASE(hoverHighlightsAndAClickPins)
{
    ExpertActivity a;
    a.setShape(4, 64, 2);
    for (int i = 1; i <= 5; ++i)
        a.push(pathToken(i, 0, 4, 64, 2, i, "tok" + std::to_string(i)));
    a.flush();
    ExpertGrid grid(&a);
    grid.resize(800, 200);
    TokenLine line(&a);
    line.resize(800, line.sizeHint().height);
    const int y = line.height() / 2;
    // The newest at the right edge, the one before left of it.
    NIBBLER_COMPARE(line.tokenAt(Point(799, y)), 4);
    int x3 = 799;
    while (x3 > 0 && line.tokenAt(Point(x3, y)) == 4)
        --x3;
    NIBBLER_COMPARE(line.tokenAt(Point(x3, y)), 3);
    NIBBLER_COMPARE(line.tokenAt(Point(0, y)), -1);

    // Hovering: highlighted, not pinned.
    MouseEvent move = mouseAt(799, y);
    line.dispatchMouseMove(move);
    NIBBLER_COMPARE(static_cast<long long>(a.hoveredSeq()), 5LL);
    NIBBLER_VERIFY(a.hoveredExperts() != nullptr);
    NIBBLER_COMPARE(a.rankZero(a.hoveredExperts(), 1), 5 + 3);
    NIBBLER_VERIFY(!a.hasPin());
    NIBBLER_COMPARE(grid.pathLabel(), std::string("\xE2\x80\x9Ctok5\xE2\x80\x9D"));
    line.dispatchLeave();
    NIBBLER_COMPARE(static_cast<long long>(a.hoveredSeq()), static_cast<long long>(ExpertActivity::kNoToken));
    NIBBLER_VERIFY(grid.pathLabel().empty());

    // A click pins; the same again lets it go.
    MouseEvent press = mouseAt(799, y, MouseButton::Left);
    line.dispatchMousePress(press);
    NIBBLER_VERIFY(a.hasPin());
    NIBBLER_COMPARE(static_cast<long long>(a.pinnedSeq()), 5LL);
    NIBBLER_COMPARE(a.pinnedText(), std::string("tok5"));
    line.dispatchLeave();
    // Still there with the pointer gone.
    NIBBLER_VERIFY(a.hasPin());
    NIBBLER_COMPARE(grid.pathLabel(), std::string("\xE2\x80\x9Ctok5\xE2\x80\x9D \xC2\xB7 pinned"));
    press = mouseAt(799, y, MouseButton::Left);
    line.dispatchMousePress(press);
    NIBBLER_VERIFY(!a.hasPin());

    // Another token clicked takes the pin over.
    press = mouseAt(799, y, MouseButton::Left);
    line.dispatchMousePress(press);
    press = mouseAt(x3, y, MouseButton::Left);
    line.dispatchMousePress(press);
    NIBBLER_COMPARE(static_cast<long long>(a.pinnedSeq()), 4LL);
    // The right button does nothing.
    press = mouseAt(799, y, MouseButton::Right);
    line.dispatchMousePress(press);
    NIBBLER_COMPARE(static_cast<long long>(a.pinnedSeq()), 4LL);
    // A click beside the tokens neither.
    press = mouseAt(0, y, MouseButton::Left);
    line.dispatchMousePress(press);
    NIBBLER_COMPARE(static_cast<long long>(a.pinnedSeq()), 4LL);

    // Esc lets it go.
    NIBBLER_VERIFY(grid.cancelPin());
    NIBBLER_VERIFY(!a.hasPin());
    NIBBLER_VERIFY(!grid.cancelPin());
}

NIBBLER_TEST_CASE(aPinnedPathOutlivesItsToken)
{
    ExpertActivity a;
    a.setShape(4, 64, 2);
    a.push(pathToken(1, 0, 4, 64, 2, 7, "first"));
    a.flush();
    a.pin(0);
    NIBBLER_COMPARE(static_cast<long long>(a.pinnedSeq()), 1LL);
    // Far out of the trail, the recent tokens and the window.
    for (int i = 2; i < 2 + ExpertActivity::kWindow + 10; ++i)
        a.push(pathToken(i, 0, 4, 64, 2, i));
    a.flush();
    NIBBLER_COMPARE(a.recentIndexOf(1), -1);
    NIBBLER_VERIFY(a.hasPin());
    const uint16_t* pinned = a.pinnedExperts();
    NIBBLER_VERIFY(pinned != nullptr);
    for (int layer = 0; layer < 4; ++layer)
        NIBBLER_COMPARE(a.rankZero(pinned, layer), 7 + 3 * layer);
    NIBBLER_COMPARE(static_cast<int>(pinned[1]), 7 + 40);
    NIBBLER_COMPARE(a.pinnedText(), std::string("first"));
    // Nor does another slot's filter let it go; a new shape does.
    a.setSlotFilter(3);
    NIBBLER_VERIFY(a.hasPin());
    a.setSlotFilter(ExpertActivity::kAllSlots);
    a.setShape(4, 64, 2);
    NIBBLER_VERIFY(a.hasPin());
    a.setShape(5, 64, 2);
    NIBBLER_VERIFY(!a.hasPin());
    NIBBLER_VERIFY(a.pinnedExperts() == nullptr);
}

NIBBLER_TEST_CASE(thePathsCanBeSwitchedOff)
{
    ModelViewPage page(nullptr);
    PushButton* paths = page.pathsButton();
    NIBBLER_VERIFY(paths != nullptr);
    NIBBLER_COMPARE(paths->text(), std::string("Paths"));
    // On by default, in the selected style.
    NIBBLER_VERIFY(page.grid()->showPaths());
    NIBBLER_VERIFY(paths->kind() == PushButton::Kind::Accent);
    paths->clicked.emit();
    NIBBLER_VERIFY(!page.grid()->showPaths());
    NIBBLER_VERIFY(paths->kind() == PushButton::Kind::Standard);
    paths->clicked.emit();
    NIBBLER_VERIFY(page.grid()->showPaths());
    NIBBLER_VERIFY(paths->kind() == PushButton::Kind::Accent);
    // A pinned token is named by its path.
    ExpertActivity& a = page.activity();
    a.push(pathToken(1, 0, 40, 256, 8, 0, "x"));
    a.flush();
    a.pin(0);
    NIBBLER_VERIFY(!page.grid()->pathLabel().empty());
}

NIBBLER_TEST_CASE(aTokenTracedPutsThePathsOn)
{
    // With the paths off a pinned token was marked in the line and nothing
    // showed in the grid (seen live, 2026-12-15): tracing one puts them on.
    ModelViewPage page(nullptr);
    ExpertActivity& a = page.activity();
    for (int i = 1; i <= 5; ++i)
        a.push(pathToken(i, 0, 40, 256, 8, i, "tok" + std::to_string(i)));
    a.flush();
    TokenLine* line = page.tokenLine();
    NIBBLER_VERIFY(line != nullptr);
    line->resize(800, line->sizeHint().height);
    const int y = line->height() / 2;

    // Pointing at a token.
    page.pathsButton()->clicked.emit();
    NIBBLER_VERIFY(!page.grid()->showPaths());
    // Beside the tokens: still off.
    MouseEvent move = mouseAt(0, y);
    line->dispatchMouseMove(move);
    NIBBLER_VERIFY(!page.grid()->showPaths());
    move = mouseAt(799, y);
    line->dispatchMouseMove(move);
    NIBBLER_COMPARE(static_cast<long long>(a.hoveredSeq()), 5LL);
    NIBBLER_VERIFY(page.grid()->showPaths());
    NIBBLER_VERIFY(page.pathsButton()->kind() == PushButton::Kind::Accent);
    line->dispatchLeave();

    // Clicking one, the pointer already over it.
    page.pathsButton()->clicked.emit();
    NIBBLER_VERIFY(!page.grid()->showPaths());
    NIBBLER_VERIFY(page.pathsButton()->kind() == PushButton::Kind::Standard);
    MouseEvent press = mouseAt(799, y, MouseButton::Left);
    line->dispatchMousePress(press);
    NIBBLER_VERIFY(a.hasPin());
    NIBBLER_VERIFY(page.grid()->showPaths());
    NIBBLER_VERIFY(page.pathsButton()->kind() == PushButton::Kind::Accent);
    // Switched off again, they stay off while the token stays pinned.
    page.pathsButton()->clicked.emit();
    NIBBLER_VERIFY(!page.grid()->showPaths());
    NIBBLER_VERIFY(a.hasPin());
}

NIBBLER_TEST_CASE(thePageSaysWhatTheLineIs)
{
    const std::string text = ModelViewPage::descriptionText();
    NIBBLER_VERIFY(text.find("highest-weighted expert") != std::string::npos);
    NIBBLER_VERIFY(text.find("summed") != std::string::npos);
    NIBBLER_VERIFY(text.find("not a wire between experts") != std::string::npos);
}

// ---- the order of the columns ----

namespace {

// Tokens for the order: `highways` fixed sequences of experts down the
// layers, which `share` of the tokens follow with their rank-0 expert, the
// rest of their experts at random; the other tokens wholly at random.
struct RouteStream {
    int layers;
    int experts;
    int topK;
    std::mt19937 random;
    std::vector<std::vector<uint16_t>> highways;

    RouteStream(int layers_, int experts_, int topK_, int count, unsigned seed)
        : layers(layers_), experts(experts_), topK(topK_), random(seed)
    {
        for (int h = 0; h < count; ++h) {
            std::vector<uint16_t> path;
            for (int layer = 0; layer < layers; ++layer)
                path.push_back(static_cast<uint16_t>(random() % static_cast<unsigned>(experts)));
            highways.push_back(path);
        }
    }

    // A token's experts, layer-major; `highway` -1 for noise.
    std::vector<uint16_t> token(int highway)
    {
        std::vector<uint16_t> out;
        for (int layer = 0; layer < layers; ++layer) {
            const size_t start = out.size();
            if (highway >= 0)
                out.push_back(highways[static_cast<size_t>(highway)][static_cast<size_t>(layer)]);
            while (out.size() - start < static_cast<size_t>(topK)) {
                const auto e = static_cast<uint16_t>(random() % static_cast<unsigned>(experts));
                if (std::find(out.begin() + static_cast<std::ptrdiff_t>(start), out.end(), e) == out.end())
                    out.push_back(e);
            }
        }
        return out;
    }

    // Half the tokens on a highway, half noise.
    void feed(ExpertOrder& order, int tokens)
    {
        for (int i = 0; i < tokens; ++i) {
            const int highway = i % 2 == 0 ? static_cast<int>(random() % highways.size()) : -1;
            order.observe(token(highway).data());
        }
    }

    // The mean step of the highways' paths in the order's target columns.
    double highwayStep(const ExpertOrder& order) const
    {
        double sum = 0.0;
        for (const auto& path : highways) {
            std::vector<uint16_t> experts(static_cast<size_t>(layers * topK), 0);
            for (int layer = 0; layer < layers; ++layer)
                experts[static_cast<size_t>(layer * topK)] = path[static_cast<size_t>(layer)];
            sum += order.meanStep(experts.data());
        }
        return sum / static_cast<double>(highways.size());
    }
};

bool isPermutation(const ExpertOrder& order, int layer)
{
    std::vector<int> seen(static_cast<size_t>(order.experts()), 0);
    for (int e = 0; e < order.experts(); ++e) {
        const int c = order.sortedColumn(layer, e);
        if (c < 0 || c >= order.experts() || seen[static_cast<size_t>(c)]++)
            return false;
    }
    return true;
}

uint32_t fnv(std::string_view data)
{
    uint32_t h = 2166136261u;
    for (const char c : data) {
        h ^= static_cast<uint8_t>(c);
        h *= 16777619u;
    }
    return h;
}

// The file with its checksum made again after a change.
std::string resigned(std::string data)
{
    const uint32_t h = fnv(std::string_view(data).substr(0, data.size() - 4));
    for (int i = 0; i < 4; ++i)
        data[data.size() - 4 + static_cast<size_t>(i)] = static_cast<char>((h >> (8 * i)) & 0xFF);
    return data;
}

} // namespace

NIBBLER_TEST_CASE(theOrderIsAPermutationOfEachLayer)
{
    ExpertOrder order;
    order.setShape(40, 256, 8);
    // In number order before anything is learned.
    for (int layer = 0; layer < 40; layer += 13)
        for (int e = 0; e < 256; e += 51)
            NIBBLER_COMPARE(order.sortedColumn(layer, e), e);
    RouteStream stream(40, 256, 8, 12, 7);
    // Too few tokens: no layout yet.
    stream.feed(order, static_cast<int>(ExpertOrder::kLeastTokens) - 1);
    NIBBLER_VERIFY(!order.relayout());
    stream.feed(order, 600);
    NIBBLER_VERIFY(order.relayout());
    NIBBLER_COMPARE(order.tokensSinceLayout(), 0LL);
    for (int layer = 0; layer < 40; ++layer) {
        NIBBLER_DATA_ROW("layer " + std::to_string(layer));
        NIBBLER_VERIFY(isPermutation(order, layer));
    }
    // Settled, each column's expert is the one placed there.
    order.advance(1.0);
    NIBBLER_VERIFY(!order.animating());
    for (int layer = 0; layer < 40; layer += 7)
        for (int e = 0; e < 256; e += 17) {
            const int c = order.sortedColumn(layer, e);
            NIBBLER_COMPARE(order.column(layer, e), static_cast<float>(c));
            NIBBLER_COMPARE(order.expertAt(layer, static_cast<float>(c) + 0.5f), e);
        }
    NIBBLER_COMPARE(order.expertAt(0, -1.0f), -1);
    NIBBLER_COMPARE(order.expertAt(0, 256.0f), -1);
}

NIBBLER_TEST_CASE(highwaysAreLaidOutStraight)
{
    ExpertOrder order;
    order.setShape(40, 256, 8);
    RouteStream stream(40, 256, 8, 16, 11);
    const double byNumber = stream.highwayStep(order);
    stream.feed(order, 3000);
    const auto start = std::chrono::steady_clock::now();
    order.relayout();
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    const double sorted = stream.highwayStep(order);
    std::printf("  highways' mean step: %.1f columns by number, %.1f sorted (layout %.1f ms, debug build)\n",
                byNumber, sorted, ms);
    NIBBLER_VERIFY(byNumber > 50.0);
    NIBBLER_VERIFY(sorted < 8.0);
    // Noise is no highway: a random token's path is not straightened.
    double noise = 0.0;
    for (int i = 0; i < 50; ++i)
        noise += order.meanStep(stream.token(-1).data());
    noise /= 50.0;
    std::printf("  a random token's mean step: %.1f columns\n", noise);
    NIBBLER_VERIFY(noise > 4.0 * sorted);
    // By number shows the numbering again; the learned order stays.
    order.setSorted(false);
    order.advance(1.0);
    NIBBLER_COMPARE(stream.highwayStep(order), byNumber);
    order.setSorted(true);
    order.advance(1.0);
    NIBBLER_COMPARE(stream.highwayStep(order), sorted);
}

NIBBLER_TEST_CASE(aFewMoreTokensMoveColumnsLittle)
{
    ExpertOrder order;
    order.setShape(40, 256, 8);
    RouteStream stream(40, 256, 8, 16, 23);
    stream.feed(order, 3000);
    order.relayout();
    stream.feed(order, 500);
    order.relayout();
    std::vector<int> before;
    for (int layer = 0; layer < 40; ++layer)
        for (int e = 0; e < 256; ++e)
            before.push_back(order.sortedColumn(layer, e));
    const double straight = stream.highwayStep(order);
    // A few tokens at a time, laid out after each: what they add does not
    // lay the paths out any straighter, so nothing is reshuffled.
    for (int round = 0; round < 8; ++round) {
        stream.feed(order, 20);
        order.relayout();
    }
    double moved = 0.0;
    size_t i = 0;
    for (int layer = 0; layer < 40; ++layer)
        for (int e = 0; e < 256; ++e)
            moved += std::abs(order.sortedColumn(layer, e) - before[i++]);
    moved /= static_cast<double>(before.size());
    std::printf("  8 x 20 tokens more: a column moved %.2f places on average; step %.1f -> %.1f\n", moved, straight,
                stream.highwayStep(order));
    NIBBLER_VERIFY(moved < 1.0);
    NIBBLER_VERIFY(stream.highwayStep(order) < 8.0);

    // Routing that changes is learned, though: other highways take over.
    RouteStream other(40, 256, 8, 16, 99);
    const double otherBefore = other.highwayStep(order);
    for (int round = 0; round < 6; ++round) {
        other.feed(order, 500);
        order.relayout();
    }
    std::printf("  new highways: step %.1f -> %.1f\n", otherBefore, other.highwayStep(order));
    NIBBLER_VERIFY(other.highwayStep(order) < otherBefore / 2.0);
}

NIBBLER_TEST_CASE(theColumnsGlideAlikeAtAnyFrameRate)
{
    auto learned = [] {
        ExpertOrder order;
        order.setShape(8, 64, 4);
        RouteStream stream(8, 64, 4, 6, 5);
        stream.feed(order, 400);
        order.relayout();
        order.advance(1.0);
        return order;
    };
    ExpertOrder once = learned();
    ExpertOrder at60 = learned();
    ExpertOrder at144 = learned();
    // Some column has to move for the glide to show.
    int layer = -1;
    int expert = -1;
    for (int l = 0; l < 8 && layer < 0; ++l)
        for (int e = 0; e < 64; ++e)
            if (once.sortedColumn(l, e) != e) {
                layer = l;
                expert = e;
                break;
            }
    NIBBLER_VERIFY(layer >= 0);
    for (ExpertOrder* o : { &once, &at60, &at144 })
        o->setSorted(false);
    NIBBLER_VERIFY(once.animating());
    once.advance(0.25);
    for (int i = 0; i < 15; ++i)
        at60.advance(1.0 / 60.0);
    for (int i = 0; i < 36; ++i)
        at144.advance(1.0 / 144.0);
    const float from = static_cast<float>(once.sortedColumn(layer, expert));
    const float to = static_cast<float>(expert);
    // Half-way in time, half-way in place: the ease is symmetric.
    NIBBLER_VERIFY(std::abs(once.column(layer, expert) - (from + to) / 2.0f) < 1e-3f);
    for (int l = 0; l < 8; ++l)
        for (int e = 0; e < 64; ++e) {
            NIBBLER_VERIFY(std::abs(once.column(l, e) - at60.column(l, e)) < 1e-3f);
            NIBBLER_VERIFY(std::abs(once.column(l, e) - at144.column(l, e)) < 1e-3f);
        }
    // Over the glide's time it is done.
    once.advance(ExpertOrder::kGlideSeconds);
    NIBBLER_VERIFY(!once.animating());
    NIBBLER_COMPARE(once.column(layer, expert), to);
    // Mid-glide the expert under a column is the one nearest it.
    at60.advance(0.0);
    const float now = at60.column(layer, expert);
    NIBBLER_COMPARE(at60.expertAt(layer, now + 0.5f), expert);
}

NIBBLER_TEST_CASE(theOrderIsKeptInAFile)
{
    TempDir dir("nibbler-order");
    ExpertOrder order;
    order.setShape(40, 256, 8);
    RouteStream stream(40, 256, 8, 16, 3);
    stream.feed(order, 2000);
    order.relayout();
    const std::string data = order.serialize();
    std::printf("  the file: %zu bytes\n", data.size());
    NIBBLER_VERIFY(data.size() < 600 * 1024);
    const std::string path = dir.path() + "/sub/expert-order.bin";
    NIBBLER_VERIFY(order.save(path));

    ExpertOrder back;
    back.setShape(40, 256, 8);
    NIBBLER_VERIFY(back.load(path));
    NIBBLER_COMPARE(back.observedTokens(), order.observedTokens());
    for (int layer = 0; layer < 40; ++layer)
        for (int e = 0; e < 256; ++e)
            NIBBLER_COMPARE(back.sortedColumn(layer, e), order.sortedColumn(layer, e));
    // Shown at once, no glide from the numbers.
    NIBBLER_VERIFY(!back.animating());
    NIBBLER_COMPARE(back.column(5, 9), static_cast<float>(order.sortedColumn(5, 9)));
    // It learns on from there: the next layout keeps the highways straight.
    stream.feed(back, 100);
    back.relayout();
    NIBBLER_VERIFY(stream.highwayStep(back) < 8.0);
}

NIBBLER_TEST_CASE(aBadFileIsIgnored)
{
    ExpertOrder order;
    order.setShape(40, 256, 8);
    RouteStream stream(40, 256, 8, 16, 9);
    stream.feed(order, 1000);
    order.relayout();
    const std::string good = order.serialize();

    auto rejected = [](const std::string& data, int layers = 40, int experts = 256) {
        ExpertOrder o;
        o.setShape(layers, experts, 8);
        const bool taken = o.deserialize(data);
        // Nothing changed: still in number order, nothing counted.
        return !taken && o.sortedColumn(1, 5) == 5 && o.observedTokens() == 0;
    };
    NIBBLER_VERIFY(!rejected(good));
    NIBBLER_VERIFY(rejected(""));
    NIBBLER_VERIFY(rejected("not an order file at all, but long enough to have a header"));
    NIBBLER_VERIFY(rejected(good.substr(0, good.size() / 2)));
    std::string flipped = good;
    flipped[100] = static_cast<char>(flipped[100] ^ 0x40);
    NIBBLER_VERIFY(rejected(flipped));
    // Another shape's.
    NIBBLER_VERIFY(rejected(good, 40, 128));
    NIBBLER_VERIFY(rejected(good, 39, 256));
    // Another version, signed as if good.
    std::string version = good;
    version[8] = 2;
    NIBBLER_VERIFY(rejected(resigned(version)));
    // A layer whose columns are no permutation: column 0 twice.
    std::string twice = good;
    const size_t columns = 8 + 4 + 4 + 4 + 8;
    twice[columns + 2] = twice[columns];
    twice[columns + 3] = twice[columns + 1];
    NIBBLER_VERIFY(rejected(resigned(twice)));
    // Trailing bytes.
    std::string longer = good.substr(0, good.size() - 4) + "xx" + good.substr(good.size() - 4);
    NIBBLER_VERIFY(rejected(resigned(longer)));
    // A file that is not there.
    ExpertOrder none;
    none.setShape(40, 256, 8);
    NIBBLER_VERIFY(!none.load(TempDir("nibbler-order-none").path() + "/missing.bin"));
}

NIBBLER_TEST_CASE(theTooltipNamesTheRealExpert)
{
    ExpertActivity a;
    a.setShape(40, 256, 8);
    ExpertOrder order;
    order.setShape(40, 256, 8);
    RouteStream stream(40, 256, 8, 16, 13);
    stream.feed(order, 1500);
    order.relayout();
    order.advance(1.0);
    ExpertGrid grid(&a);
    grid.setOrder(&order);
    grid.resize(1300, 500);
    int checked = 0;
    for (int layer = 0; layer < 40; layer += 3)
        for (int e = 0; e < 256; e += 5) {
            if (order.sortedColumn(layer, e) == e)
                continue;
            ++checked;
            const PointF centre = grid.cellCentre(layer, e);
            NIBBLER_COMPARE(grid.columnOf(layer, e), static_cast<float>(order.sortedColumn(layer, e)));
            int l = -1;
            int x = -1;
            NIBBLER_VERIFY(grid.cellAt(Point(static_cast<int>(centre.x), static_cast<int>(centre.y)), l, x));
            NIBBLER_COMPARE(l, layer);
            NIBBLER_COMPARE(x, e);
            NIBBLER_VERIFY(grid.cellText(l, x).find("expert " + std::to_string(e) + ":") != std::string::npos);
        }
    NIBBLER_VERIFY(checked > 100);
    // A path runs through its experts' learned columns.
    const std::vector<uint16_t> t = stream.token(0);
    std::vector<PointF> points;
    grid.pathPoints(t.data(), points);
    for (int layer = 0; layer < 40; ++layer)
        NIBBLER_COMPARE(points[static_cast<size_t>(layer)].x, grid.cellCentre(layer, t[static_cast<size_t>(layer * 8)]).x);
    // An order of another shape is not followed.
    ExpertOrder other;
    other.setShape(40, 128, 8);
    grid.setOrder(&other);
    NIBBLER_COMPARE(grid.columnOf(3, 200), 200.0f);
}

NIBBLER_TEST_CASE(thePageTogglesAndResetsTheOrder)
{
    TempDir dir("nibbler-order-page");
    ModelViewPage page(nullptr);
    const std::string path = dir.path() + "/expert-order.bin";
    page.setOrderFile(path);
    NIBBLER_COMPARE(page.sortedButton()->text(), std::string("Sorted"));
    NIBBLER_COMPARE(page.numberButton()->text(), std::string("By number"));
    NIBBLER_COMPARE(page.resetOrderButton()->text(), std::string("Reset order"));
    // Sorted by default.
    NIBBLER_VERIFY(page.order().sorted());
    NIBBLER_VERIFY(page.sortedButton()->kind() == PushButton::Kind::Accent);
    NIBBLER_VERIFY(page.numberButton()->kind() == PushButton::Kind::Standard);
    page.numberButton()->clicked.emit();
    NIBBLER_VERIFY(!page.order().sorted());
    NIBBLER_VERIFY(page.sortedButton()->kind() == PushButton::Kind::Standard);
    NIBBLER_VERIFY(page.numberButton()->kind() == PushButton::Kind::Accent);
    page.sortedButton()->clicked.emit();
    NIBBLER_VERIFY(page.order().sorted());

    // Tokens over a few seconds: laid out every kRelayoutSeconds.
    RouteStream stream(40, 256, 8, 16, 17);
    int64_t seq = 1;
    for (int step = 0; step < 50; ++step) {
        std::vector<std::string> tokens;
        for (int i = 0; i < 20; ++i, ++seq) {
            const std::vector<uint16_t> experts = stream.token(i % 2 == 0 ? static_cast<int>((seq / 2) % 16) : -1);
            std::string json = "{\"seq\":" + std::to_string(seq) + ",\"slot\":0,\"id\":1,\"text\":\"a\",\"experts\":[";
            for (size_t k = 0; k < experts.size(); ++k)
                json += (k ? "," : "") + std::to_string(experts[k]);
            tokens.push_back(json + "]}");
        }
        page.apply(parseRoutes(200, routesJson(seq, false, tokens)), 0.1 * step);
    }
    NIBBLER_COMPARE(page.order().observedTokens(), 1000LL);
    NIBBLER_VERIFY(page.order().tokensSinceLayout() < 1000);
    std::printf("  the page: highways step %.1f columns\n", stream.highwayStep(page.order()));
    NIBBLER_VERIFY(stream.highwayStep(page.order()) < 20.0);
    // Written when asked (as on leaving the page), and read by a new page.
    NIBBLER_VERIFY(page.saveOrder());
    NIBBLER_VERIFY(Paths::isFile(path));
    {
        ModelViewPage again(nullptr);
        again.setOrderFile(path);
        NIBBLER_COMPARE(again.order().observedTokens(), page.order().observedTokens());
        NIBBLER_COMPARE(again.order().sortedColumn(7, 70), page.order().sortedColumn(7, 70));
    }
    // The reset forgets it, and the file with it.
    page.resetOrderButton()->clicked.emit();
    NIBBLER_COMPARE(page.order().observedTokens(), 0LL);
    NIBBLER_COMPARE(page.order().sortedColumn(7, 70), 70);
    ModelViewPage fresh(nullptr);
    fresh.setOrderFile(path);
    NIBBLER_COMPARE(fresh.order().observedTokens(), 0LL);
    NIBBLER_COMPARE(fresh.order().sortedColumn(7, 70), 70);
    // The page says the columns are reordered.
    NIBBLER_VERIFY(std::string(ModelViewPage::descriptionText()).find("reordered") != std::string::npos);
}

// ---- the tray flyout's grid ----

namespace {

// The grid painted into a draw list of the test's own, as a frame would;
// how many rectangles it drew (every cell, bar, glyph is one quad of 4
// vertices).
int paintedQuads(ExpertGrid& grid, float dpr = 1.5f)
{
    ImDrawList list(ImGui::GetDrawListSharedData());
    list._ResetForNewFrame();
    list._SetPixelDensity(1.0f);
    list.PushClipRect(ImVec2(0, 0), ImVec2(4000, 4000));
    list.PushTexture(ImGui::GetIO().Fonts->TexRef);
    {
        Painter painter(&list, PointF(0, 0), RectF(0, 0, 4000, 4000));
        painter.setDevicePixelRatio(dpr);
        grid.render(painter);
    }
    return list.VtxBuffer.Size / 4;
}

} // namespace

NIBBLER_TEST_CASE(cellsOnlyIsTheCellsAlone)
{
    ExpertActivity a;
    a.setShape(40, 256, 8);
    ExpertGrid grid(&a);
    grid.setDevicePixelRatio(1.5f);
    grid.resize(1263, 600);
    // The page's grid: the layer labels' gutter, the share bars, the
    // labels' line, the paths, the tooltip, the hint.
    NIBBLER_VERIFY(!grid.cellsOnly());
    ExpertGrid::Parts page = grid.parts();
    NIBBLER_VERIFY(page.gutter.width > 0.0f);
    NIBBLER_VERIFY(page.bars.width > 0.0f);
    NIBBLER_VERIFY(page.labels.height > 0.0f);
    NIBBLER_VERIFY(page.paths && page.tooltip && page.idleHint);
    NIBBLER_COMPARE(page.columnGap, ExpertGrid::kGapPixels);
    NIBBLER_COMPARE(page.rowGap, ExpertGrid::kGapPixels);
    // Idle: every cell's ground, the bars' tracks, and the labels and the
    // hint as text over them.
    const int cells = 40 * 256;
    const int pageQuads = paintedQuads(grid);
    std::printf("  the page's grid, idle: %d quads\n", pageQuads);
    NIBBLER_VERIFY(pageQuads > cells + 40 + 20);

    // Cells only: the cells take the whole widget, and nothing is round
    // them.
    grid.setCellsOnly(true);
    NIBBLER_VERIFY(grid.cellsOnly());
    ExpertGrid::Parts only = grid.parts();
    NIBBLER_VERIFY(only.gutter.isEmpty());
    NIBBLER_VERIFY(only.bars.isEmpty());
    NIBBLER_VERIFY(only.labels.isEmpty());
    NIBBLER_VERIFY(!only.paths && !only.tooltip && !only.idleHint);
    NIBBLER_COMPARE(only.cells.x, 0.0f);
    NIBBLER_COMPARE(only.cells.y, 0.0f);
    NIBBLER_VERIFY(std::abs(only.cells.width - 1263.0f) <= 1.0f);
    NIBBLER_VERIFY(std::abs(only.cells.height - 600.0f) <= 1.0f);
    // Room for the gaps both ways here: the page's two device pixels.
    NIBBLER_COMPARE(only.columnGap, ExpertGrid::kGapPixels);
    NIBBLER_COMPARE(only.rowGap, ExpertGrid::kGapPixels);
    const RectF c0 = grid.cellRect(5, 10.0f);
    const RectF c1 = grid.cellRect(5, 11.0f);
    NIBBLER_COMPARE(std::lround((c1.x - c0.right()) * 1.5f), 2L);
    // Idle, it draws the cells' grounds and nothing else: no hint, no
    // labels, no bars.
    NIBBLER_COMPARE(paintedQuads(grid), cells);
    // A token lit, pointed at and pinned: its 320 cells, under the heat and
    // on top, and still no path, label or tooltip.
    a.push(token(1, 0, 40, 256, 8, 17));
    a.flush();
    a.pin(a.recentIndexOf(1));
    a.setHovered(1);
    NIBBLER_COMPARE(paintedQuads(grid), cells + 2 * 40 * 8);
    // The pointer over a cell, were it to arrive (the window lets it
    // through to what lies beneath): no tooltip.
    MouseEvent move;
    move.pos = Point(100, 100);
    grid.dispatchMouseMove(move);
    NIBBLER_COMPARE(paintedQuads(grid), cells + 2 * 40 * 8);

    // The flyout's plot, 360 x 119 at 150 %: 40 rows fit their gaps, 256
    // columns do not (766 device pixels against 540) and are packed.
    grid.resize(360, 119);
    only = grid.parts();
    NIBBLER_COMPARE(only.rowGap, ExpertGrid::kGapPixels);
    NIBBLER_COMPARE(only.columnGap, 0);
    for (int c = 0; c < 256; ++c) {
        const RectF r = grid.cellRect(20, static_cast<float>(c));
        NIBBLER_VERIFY(r.width * 1.5f >= 1.99f);
        NIBBLER_VERIFY(r.right() <= 360.0f + 0.01f);
    }
    NIBBLER_VERIFY(grid.cellRect(39, 0.0f).bottom() <= 119.0f + 0.01f);

    // And back: the page's grid as it was.
    grid.setCellsOnly(false);
    grid.resize(1263, 600);
    a.clearPin();
    a.setHovered(ExpertActivity::kNoToken);
    const ExpertGrid::Parts back = grid.parts();
    NIBBLER_COMPARE(back.cells.x, page.cells.x);
    NIBBLER_COMPARE(back.cells.width, page.cells.width);
    NIBBLER_COMPARE(back.bars.x, page.bars.x);
}

NIBBLER_TEST_CASE(theFlyoutsGridAsksOnlyWhileUpAndShown)
{
    NIBBLER_NEEDS_ALL_SERVERS();
    // An installation with all its files: nothing lies over the flyout's
    // graph (FlyoutView::notice()).
    nibbler::test::TwoServers two;
    NIBBLER_VERIFY(two.ready);
    MainWindow window;
    NibblerApp app(&window, nullptr, two.settings.server());
    // Never the user's server: a port nobody listens on.
    app.modelView()->setEndpoint(closedPort(), "");
    NIBBLER_VERIFY(two.installQwenModel(*app.controller()));
    FlyoutView* view = app.flyoutView();
    TrayFlyout* flyout = app.flyout();
    ModelViewPage* page = app.modelView();
    RoutesFeed* feed = app.routesFeed();
    NIBBLER_VERIFY(view != nullptr && flyout != nullptr && feed != nullptr);
    // One feed and one order for both.
    NIBBLER_VERIFY(page->feed() == feed);
    NIBBLER_VERIFY(view->routesFeed() == feed);
    NIBBLER_VERIFY(view->expertGrid()->order() == &page->order());
    NIBBLER_VERIFY(view->expertGrid()->cellsOnly());
    NIBBLER_VERIFY(!page->grid()->cellsOnly());
    view->setSetupDone(true);

    // The speeds, the flyout put away: nothing asked.
    NIBBLER_VERIFY(!view->isPollingRoutes());
    NIBBLER_VERIFY(!feed->isPolling());
    // The grid chosen, the flyout still away: nothing.
    view->setGraph(FlyoutView::Graph::Experts);
    NIBBLER_VERIFY(!view->isPollingRoutes());
    NIBBLER_VERIFY(!feed->isPolling());
    // Up: asked.
    flyout->showOver(nullptr);
    NIBBLER_VERIFY(flyout->isWindowVisible());
    NIBBLER_VERIFY(view->isPollingRoutes());
    // Back to the speeds: stopped at once; and the grid again.
    view->toggleGraph();
    NIBBLER_VERIFY(!view->isPollingRoutes());
    NIBBLER_VERIFY(!feed->isPolling());
    view->toggleGraph();
    NIBBLER_VERIFY(view->isPollingRoutes());
    // Put away: stopped.
    flyout->dismiss();
    NIBBLER_VERIFY(!view->isPollingRoutes());
    NIBBLER_VERIFY(!feed->isPolling());

    // The page and the flyout at once: one poller for both.
    NavigationView* nav = app.navigation();
    nav->show();
    window.present();
    nav->setSelectedIndex(nav->count() - 1);
    NIBBLER_VERIFY(page->isPolling());
    flyout->showOver(nullptr);
    NIBBLER_VERIFY(view->isPollingRoutes());
    NIBBLER_VERIFY(page->isPolling());
    // The page left: the flyout still asks, through the same feed.
    nav->setSelectedIndex(0);
    NIBBLER_VERIFY(!page->isPolling());
    NIBBLER_VERIFY(view->isPollingRoutes());
    NIBBLER_VERIFY(feed->isPolling());
    // Nobody listens there: the grid stays empty, and says nothing.
    int answers = 0;
    ScopedConnection counting = feed->received.connect([&answers](const RoutesReply&, double) { ++answers; });
    NIBBLER_VERIFY(waitFor([&] { return answers > 0; }, 5000));
    NIBBLER_COMPARE(view->expertActivity().windowTokens(), 0);
    NIBBLER_COMPARE(view->expertActivity().queued(), 0);
    flyout->dismiss();
    NIBBLER_VERIFY(!feed->isPolling());
}

NIBBLER_TEST_CASE(theFlyoutsGridShowsTokensAndAnOldServerQuietly)
{
    NIBBLER_NEEDS_ALL_SERVERS();
    std::atomic<bool> old { true };
    std::atomic<int> seq { 1 };
    LoopbackHttpServer server([&](const LoopbackHttpServer::Request&) {
        LoopbackHttpServer::Reply reply;
        if (old) {
            reply.status = 404;
            reply.body = "Not Found";
            return reply;
        }
        reply.contentType = "application/json";
        const int n = seq++;
        reply.body = routesJson(n + 1, false, { tokenJson(n, 0, 40, 8, n) });
        return reply;
    });
    // An installation with all its files: nothing lies over the graph.
    nibbler::test::TwoServers two;
    NIBBLER_VERIFY(two.ready);
    SettingsManager& settings = two.settings;
    ServerController controller(settings.server());
    NIBBLER_VERIFY(two.installQwenModel(controller));
    auto feed = std::make_shared<RoutesFeed>(nullptr);
    feed->setEndpoint(server.port(), "");
    feed->setOrderFile(two.path() + "/expert-order.bin");
    // In a flyout of its own, as the application has it, put up.
    TrayFlyout flyout;
    auto* view = new FlyoutView(&controller, flyout.content(), feed, settings.uiInterface());
    auto* flyoutLayout = new VBoxLayout(flyout.content());
    flyoutLayout->setContentsMargins(0, 0, 0, 0);
    flyoutLayout->addWidget(view);
    view->setSetupDone(true);
    flyout.showOver(nullptr);
    std::vector<RoutesReply::Status> statuses;
    ScopedConnection counting =
        feed->received.connect([&statuses](const RoutesReply& r, double) { statuses.push_back(r.status); });

    // An old server: the grid's cells, empty; nothing said.
    view->setGraph(FlyoutView::Graph::Experts);
    NIBBLER_VERIFY(view->isPollingRoutes());
    NIBBLER_VERIFY(waitFor([&] { return !statuses.empty(); }, 5000));
    NIBBLER_VERIFY(statuses.front() == RoutesReply::Status::Unsupported);
    NIBBLER_COMPARE(view->expertActivity().queued(), 0);
    NIBBLER_COMPARE(view->expertActivity().windowTokens(), 0);
    NIBBLER_VERIFY(!view->expertGrid()->parts().idleHint);

    // A server that reports (asked again from the start): its tokens light
    // the grid, and teach the shared order.
    old = false;
    view->setGraph(FlyoutView::Graph::Speeds);
    NIBBLER_VERIFY(!view->isPollingRoutes());
    view->setGraph(FlyoutView::Graph::Experts);
    NIBBLER_VERIFY(waitFor([&] { return view->expertActivity().queued() >= 3; }, 5000));
    NIBBLER_VERIFY(feed->order().observedTokens() >= 3);
    view->setGraph(FlyoutView::Graph::Speeds);
    // Away, it takes none: the page may still be asking.
    const int queued = view->expertActivity().queued();
    feed->received.emit(parseRoutes(200, routesJson(500, false, { tokenJson(499, 0, 40, 8, 1) })), 1.0);
    NIBBLER_COMPARE(view->expertActivity().queued(), queued);
    flyout.dismiss();
}
