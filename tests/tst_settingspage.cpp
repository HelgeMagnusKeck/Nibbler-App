#define NIBBLER_TEST_SUITE "TestSettingsPage"
// Before anything that brings in windows.h: winsock2 has to come first.
#include "RunningStandIn.h"

#include "BuildServers.h"
#include "NibblerTest.h"
#include "TempDir.h"

#include "app/ServerController.h"
#include "app/SettingsPage.h"
#include "app/MemoryBar.h"
#include "core/MainThread.h"
#include "core/Timer.h"
#include "core/settings/SettingsManager.h"
#include "core/utils/Paths.h"
#include "core/utils/Resources.h"
#include "core/utils/Sha256.h"
#include "core/utils/WideString.h"
#include "app/DisplayText.h"
#include "server/ServerCommand.h"
#include "server/ServerInstallation.h"
#include "theme/PlatformStyle.h"
#include "ui/Application.h"
#include "app/CardBuilder.h"
#include "ui/Painter.h"
#include "widgets/ComboBox.h"
#include "widgets/InfoBar.h"
#include "widgets/Label.h"
#include "widgets/PushButton.h"
#include "widgets/ScrollArea.h"
#include "widgets/Slider.h"
#include "widgets/TextField.h"
#include "widgets/ToggleSwitch.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

// The settings page over a server installation of its own, its
// nibbler.exe the fake, which answers --help as the real server does: what
// the page shows of settings.json, what it says of what is typed, what it
// saves, and the rows it turns off for a server that does not take them.
// What is typed comes in as a text box says it (textEdited), as the page
// hears it from a real one.

using namespace nibbler;
using nibbler::test::TempDir;

namespace {

std::unique_ptr<Application> application;

bool waitFor(const std::function<bool()>& done, int timeoutMs = 20000)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        MainThread::drain();
        if (done())
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    MainThread::drain();
    return done();
}

void writeFile(const std::string& path, const std::string& text)
{
    std::filesystem::create_directories(Paths::toFsPath(path).parent_path());
    std::ofstream out(Paths::toFsPath(path), std::ios::binary);
    out << text;
}

std::string readFile(const std::string& path)
{
    std::ifstream in(Paths::toFsPath(path), std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

void setVariable(const char* name, const char* value)
{
    SetEnvironmentVariableW(toWide(name).c_str(), value ? toWide(value).c_str() : nullptr);
}

// The user typing `text` into the row's box.
void typeInto(SettingsPage& page, SettingsField field, const std::string& text)
{
    TextField* box = page.textField(field);
    box->setText(text);
    box->textEdited.emit(text);
}

// The user clicking the context length's slider at a step: a press and a
// release there, as the window delivers them. The slider has to have been
// laid out (Model and memory shown, the page's layout run).
void clickStep(SettingsPage& page, int index)
{
    Slider* slider = page.slider(SettingsField::Ctx);
    MouseEvent e;
    e.pos = Point(static_cast<int>(slider->stepPosition(index)), slider->height() / 2);
    e.button = MouseButton::Left;
    e.buttons = static_cast<int>(MouseButton::Left);
    slider->dispatchMousePress(e);
    e.buttons = 0;
    slider->dispatchMouseRelease(e);
}

// The user moving the requests at once' slider to `slots`.
void setSlots(SettingsPage& page, int slots)
{
    page.slider(SettingsField::Slots)->setValue(slots - 1);
}

// The page at its top and laid out, so its slider has its width.
void showModelSection(SettingsPage& page)
{
    page.scrollArea()->setScrollPosition(0);
    page.activateLayout();
}

// The network's fields are Home's (its Server card's Network part): this
// page has no row for them.
bool isNetworkField(SettingsField field)
{
    return field == SettingsField::Port || field == SettingsField::Lan || field == SettingsField::ApiKey
        || field == SettingsField::AllowedHosts || field == SettingsField::TrustedOrigins;
}

// Ultra mode's parts' switches, in their order: in the rows that Ultra
// mode's own opens and closes.
const std::vector<SettingsField>& ultraParts()
{
    static const std::vector<SettingsField> fields = { SettingsField::UltraAccept, SettingsField::UltraAcceptSampled,
                                                       SettingsField::Gdn16 };
    return fields;
}

bool isUltraPart(SettingsField field)
{
    return std::find(ultraParts().begin(), ultraParts().end(), field) != ultraParts().end();
}

// Ultra mode and its parts (2026-12-22), which only a server with them
// takes (FAKE_NIBBLER_HELP=ultra, corpus or agents).
bool isUltraOption(SettingsField field)
{
    return field == SettingsField::Ultra || isUltraPart(field);
}

// The copy corpus (FAKE_NIBBLER_HELP=corpus or agents) and the options of
// 2026-12-23 (agents).
bool isCorpusOrLater(SettingsField field)
{
    return field == SettingsField::CopyCorpusMib || field == SettingsField::AgentSliceMs
        || field == SettingsField::ImageFetchPrivate || field == SettingsField::UnknownCallsAsText;
}

// The conversations kept across a restart and the cache on demand
// (FAKE_NIBBLER_HELP=kvdisk).
bool isKvDiskOption(SettingsField field)
{
    return field == SettingsField::KvOnDemand || field == SettingsField::KvDisk || field == SettingsField::KvDiskGib;
}

// The n-gram table in fewer bits (FAKE_NIBBLER_HELP=ngrambits).
bool isNgramBits(SettingsField field)
{
    return field == SettingsField::NgramBits;
}

// Whether the newest released server's options (the fake unset, 0.4.8's)
// leave the row's setting out.
bool takenOnlyByNewer(SettingsField field)
{
    return isUltraOption(field) || isCorpusOrLater(field) || isKvDiskOption(field) || isNgramBits(field);
}

// The fields this page has a row for, in its order.
std::vector<SettingsField> pageFields()
{
    std::vector<SettingsField> fields;
    for (const SettingsField field : SettingsForm::allFields())
        if (!isNetworkField(field))
            fields.push_back(field);
    return fields;
}

// Whether a row is on show: its card, and its section's column.
// A row and everything it sits in -- its card, its section -- not hidden.
bool shown(const Widget* card)
{
    for (const Widget* w = card; w; w = w->parentWidget())
        if (w->isHidden())
            return false;
    return true;
}

// The page's window, as far as it can tell: shown, so the page is too.
class TestRoot : public Widget
{
public:
    TestRoot() { setIsWindow(true); }
};

// An installation with the fake as its server, a settings.json of
// `settings`, and a controller and a page over it.
struct Fixture {
    // `help`: the fake's FAKE_NIBBLER_HELP, an older server's --help.
    explicit Fixture(const std::string& settings = {}, const char* help = nullptr)
        : dir("nibbler-settings-page")
        , root(dir.path() + "/Nibbler")
        , manager(dir.path() + "/settings.db")
    {
        std::filesystem::create_directories(Paths::toFsPath(root + "/bin"));
        std::error_code error;
        std::filesystem::copy_file(Paths::toFsPath(FAKE_NIBBLER_EXE),
                                   Paths::toFsPath(root + "/bin/nibbler.exe"), error);
        writeFile(root + "/package.json", R"({"version": "0.2.1", "commit": "abc1234"})");
        if (!settings.empty())
            writeFile(root + "/settings.json", settings);
        manager.server()->setInstallFolder(root);
        if (help)
            setVariable("FAKE_NIBBLER_HELP", help);
        controller = std::make_unique<ServerController>(manager.server());
        page = std::make_unique<SettingsPage>(controller.get(), nullptr, &window);
        window.resize(1000, 800);
        page->resize(1000, 800);
    }

    ~Fixture()
    {
        page.reset();
        controller.reset();
        setVariable("FAKE_NIBBLER_HELP", nullptr);
    }

    // Until the server has said what it takes.
    bool optionsKnown()
    {
        const bool known = waitFor([this] { return controller->serverOptions().known; });
        setVariable("FAKE_NIBBLER_HELP", nullptr);
        return known;
    }

    ServerSettings saved() const { return ServerInstallation::readSettings(ServerLayout(root)); }
    std::string settingsFile() const { return root + "/settings.json"; }

    TempDir dir;
    std::string root;
    SettingsManager manager;
    TestRoot window;
    std::unique_ptr<ServerController> controller;
    std::unique_ptr<SettingsPage> page;
};

const char* const kSaved = R"({
  "port": 9000,
  "ctx": 65536,
  "slots": 4,
  "listen": "0.0.0.0",
  "apiKey": "secret",
  "mine": "kept",
  "thinkingLoop": 0,
  "images": false,
  "imageFetch": false,
  "promptK8": "on",
  "promptChunk": 16384,
  "kv8": true,
  "promptK8Min": 0,
  "copyWide": 128,
  "snapStride": 8192,
  "hostCacheGib": 8,
  "qsaKey16": true
})";

} // namespace

NIBBLER_INIT_TEST_CASE()
{
    // The Qwen server's page.
    NIBBLER_NEEDS_ALL_SERVERS();
    MainThread::adopt();
    application = std::make_unique<Application>("Nibbler test", Size(800, 600));
    NIBBLER_VERIFY(Paths::isFile(FAKE_NIBBLER_EXE));
}

NIBBLER_CLEANUP_TEST_CASE()
{
    application.reset();
}

NIBBLER_TEST_CASE(itShowsWhatSettingsJsonSays)
{
    Fixture f(kSaved);
    SettingsPage& page = *f.page;
    // The context length on its slider: 65536 is the 64K step.
    NIBBLER_VERIFY(page.textField(SettingsField::Ctx) == nullptr);
    NIBBLER_COMPARE(page.slider(SettingsField::Ctx)->value(), 4);
    NIBBLER_COMPARE(page.sliderReadout(SettingsField::Ctx), std::string("64K"));
    NIBBLER_COMPARE(page.form().ctx, std::string("65536"));
    // The requests at once on a slider of 1 to 32, the number beside it.
    NIBBLER_VERIFY(page.textField(SettingsField::Slots) == nullptr);
    NIBBLER_COMPARE(page.slider(SettingsField::Slots)->stepCount(), 32);
    NIBBLER_COMPARE(page.slider(SettingsField::Slots)->value(), 3);
    NIBBLER_COMPARE(page.sliderReadout(SettingsField::Slots), std::string("4"));
    // The network's settings are Home's: no row here, the form holding
    // them as the file has them.
    for (const SettingsField field : SettingsForm::allFields()) {
        NIBBLER_DATA_ROW(std::to_string(static_cast<int>(field)));
        NIBBLER_COMPARE(page.row(field) == nullptr, isNetworkField(field));
    }
    NIBBLER_COMPARE(page.form().port, std::string("9000"));
    NIBBLER_COMPARE(page.form().apiKey, std::string("secret"));
    NIBBLER_VERIFY(page.form().lan);
    NIBBLER_VERIFY(!page.toggleSwitch(SettingsField::Images)->isOn());
    NIBBLER_VERIFY(!page.toggleSwitch(SettingsField::ImageFetch)->isOn());
    // 0 is a value, not the default.
    NIBBLER_COMPARE(page.textField(SettingsField::ThinkingLoop)->text(), std::string("0"));
    NIBBLER_COMPARE(page.textField(SettingsField::AnswerRoom)->text(), std::string());
    NIBBLER_COMPARE(page.textField(SettingsField::KvGib)->text(), std::string());
    // "on" in the file: the switch on, and the file's word kept.
    NIBBLER_VERIFY(page.toggleSwitch(SettingsField::PromptK8)->isOn());
    NIBBLER_COMPARE(page.form().promptK8, std::string("on"));
    NIBBLER_VERIFY(page.toggleSwitch(SettingsField::PromptChunk)->isOn());
    NIBBLER_VERIFY(page.toggleSwitch(SettingsField::Kv8)->isOn());
    NIBBLER_VERIFY(page.toggleSwitch(SettingsField::PromptK8Min)->isOn());
    NIBBLER_VERIFY(page.toggleSwitch(SettingsField::CopyWide)->isOn());
    NIBBLER_VERIFY(page.toggleSwitch(SettingsField::SnapStride)->isOn());
    NIBBLER_COMPARE(page.textField(SettingsField::HostCacheGib)->text(), std::string("8"));
    NIBBLER_VERIFY(page.toggleSwitch(SettingsField::QsaKey16)->isOn());
    // Nothing typed: nothing to save or to throw away; away from the
    // defaults: something to reset.
    NIBBLER_VERIFY(!page.saveButton()->isEnabled());
    NIBBLER_VERIFY(!page.discardButton()->isEnabled());
    NIBBLER_VERIFY(page.resetAllButton()->isEnabled());

    NIBBLER_VERIFY(f.optionsKnown());
    MainThread::drain();
    NIBBLER_VERIFY(page.infoBar()->isHidden());
    NIBBLER_VERIFY(page.row(SettingsField::ThinkingLoop)->isEnabled());
    NIBBLER_COMPARE(page.rowMessage(SettingsField::ThinkingLoop), std::string());
    // What the file sets away from the defaults, and what it leaves.
    NIBBLER_VERIFY(!page.form().isDefault(SettingsField::Port));
    NIBBLER_VERIFY(!page.form().isDefault(SettingsField::ThinkingLoop));
    NIBBLER_VERIFY(page.form().isDefault(SettingsField::AnswerRoom));
    // Pictures off: what is set for them is switched off with them.
    NIBBLER_VERIFY(page.row(SettingsField::Images)->isEnabled());
    NIBBLER_VERIFY(!page.row(SettingsField::ImageFetch)->isEnabled());
    NIBBLER_VERIFY(!page.row(SettingsField::ImageMaxPixels)->isEnabled());
    NIBBLER_VERIFY(!page.row(SettingsField::ImageCacheMib)->isEnabled());
    page.toggleSwitch(SettingsField::Images)->setOn(true);
    NIBBLER_VERIFY(page.form().images);
    NIBBLER_VERIFY(page.row(SettingsField::ImageFetch)->isEnabled());
    NIBBLER_VERIFY(page.row(SettingsField::ImageMaxPixels)->isEnabled());
    // Off in the file: still away from its default, on.
    NIBBLER_VERIFY(!page.form().isDefault(SettingsField::ImageFetch));
}

NIBBLER_TEST_CASE(noRowHasAResetArrow_theFootersButtonIsTheOnlyReset)
{
    Fixture f(kSaved);
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    MainThread::drain();
    // Every button under a row, wherever it sits in it, but a text box's
    // own (the API key's eye).
    const std::function<void(const Widget*, std::vector<const PushButton*>&)> buttons =
        [&](const Widget* widget, std::vector<const PushButton*>& found) {
            for (const Widget* child : widget->children()) {
                if (const auto* button = dynamic_cast<const PushButton*>(child))
                    found.push_back(button);
                if (!dynamic_cast<const TextField*>(child))
                    buttons(child, found);
            }
        };
    // The rows away from their defaults too, where an arrow would have shown.
    for (const SettingsField field : pageFields()) {
        NIBBLER_DATA_ROW(std::to_string(static_cast<int>(field)));
        std::vector<const PushButton*> found;
        buttons(page.row(field), found);
        for (const PushButton* button : found)
            NIBBLER_VERIFY(button->icon().svg != ":/nibbler/icons/reset.svg");
        // The W4 file's Browse is the only button in a row.
        NIBBLER_COMPARE(found.size(), size_t(field == SettingsField::W4File ? 1 : 0));
        if (field == SettingsField::W4File && found.size() == 1)
            NIBBLER_COMPARE(found[0]->text(), std::string("Browse"));
    }
    // The footer's, with the reset icon, is there and on.
    NIBBLER_VERIFY(page.resetAllButton() != nullptr);
    NIBBLER_COMPARE(page.resetAllButton()->icon().svg, std::string(":/nibbler/icons/reset.svg"));
    NIBBLER_VERIFY(page.resetAllButton()->isEnabled());
}

NIBBLER_TEST_CASE(untilTheServerHasAnswered_itsOwnRowsWait)
{
    Fixture f;
    SettingsPage& page = *f.page;
    // Asked as the controller looks at the installation; until it says,
    // the rows of options not every server takes are off.
    if (!f.controller->serverOptions().known) {
        NIBBLER_VERIFY(!page.infoBar()->isHidden());
        NIBBLER_COMPARE(page.infoBar()->title(), std::string("Asking the server what it takes"));
        NIBBLER_VERIFY(!page.row(SettingsField::Alias)->isEnabled());
        NIBBLER_COMPARE(page.rowMessage(SettingsField::Alias),
                        std::string("Available once the server has said which settings it takes."));
    }
    // Those every server takes are on from the start.
    NIBBLER_VERIFY(page.row(SettingsField::Slots)->isEnabled());
    NIBBLER_VERIFY(page.row(SettingsField::KvGib)->isEnabled());
    NIBBLER_VERIFY(f.optionsKnown());
    MainThread::drain();
    for (const SettingsField field : pageFields()) {
        NIBBLER_DATA_ROW(std::to_string(static_cast<int>(field)));
        // All on, nothing said under any row -- but Ultra mode's and the
        // later ones', which this server (0.4.8's options) does not take.
        NIBBLER_COMPARE(page.row(field)->isEnabled(), !takenOnlyByNewer(field));
        NIBBLER_COMPARE(page.rowMessage(field),
                        takenOnlyByNewer(field)
                            ? std::string("The server installed does not take this setting; a newer one does.")
                            : std::string());
    }
    NIBBLER_VERIFY(page.infoBar()->isHidden());
}

NIBBLER_TEST_CASE(anOldServersMissingSettingsAreOff)
{
    Fixture f({}, "old");
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    MainThread::drain();
    NIBBLER_VERIFY(!f.controller->serverOptions().supports("--no-vision"));
    const std::string newer = "The server installed does not take this setting; a newer one does.";
    for (const SettingsField field : { SettingsField::Images, SettingsField::ImageFetch,
                                       SettingsField::ImageMaxPixels,
                                       SettingsField::ImageCacheMib, SettingsField::PromptChunk,
                                       SettingsField::Kv8, SettingsField::PromptK8Min,
                                       SettingsField::CopyWide, SettingsField::SnapStride,
                                       SettingsField::HostCacheGib, SettingsField::QsaKey16,
                                       SettingsField::PromptSliceMs,
                                       SettingsField::Snapshots, SettingsField::TablesGpu,
                                       SettingsField::NgramSsd, SettingsField::NgramBits,
                                       SettingsField::Ultra, SettingsField::UltraAccept,
                                       SettingsField::UltraAcceptSampled, SettingsField::Gdn16,
                                       SettingsField::CopyCorpusMib, SettingsField::AgentSliceMs,
                                       SettingsField::ImageFetchPrivate, SettingsField::UnknownCallsAsText,
                                       SettingsField::KvOnDemand, SettingsField::KvDisk, SettingsField::KvDiskGib }) {
        NIBBLER_DATA_ROW(std::to_string(static_cast<int>(field)));
        NIBBLER_VERIFY(!page.row(field)->isEnabled());
        NIBBLER_COMPARE(page.rowMessage(field), newer);
    }
    // Nor the settings for 64 GB machines, which need both of the last two.
    NIBBLER_VERIFY(!page.apply64GbButton()->isEnabled());
    NIBBLER_COMPARE(page.apply64GbMessage(),
                    std::string("The server installed does not take these settings; a newer one does."));
    for (const SettingsField field :
         { SettingsField::Slots, SettingsField::Alias, SettingsField::ThinkingLoop,
           SettingsField::AnswerRoom }) {
        NIBBLER_DATA_ROW(std::to_string(static_cast<int>(field)));
        NIBBLER_VERIFY(page.row(field)->isEnabled());
    }
}

NIBBLER_TEST_CASE(theInstalled021ServerFetchesNoPicturesFromLinksOff)
{
    // 0.2.1, the server installed now, takes every picture option but
    // --no-image-fetch, which came after it.
    Fixture f({}, "0.2.1");
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    MainThread::drain();
    NIBBLER_VERIFY(f.controller->serverOptions().supports("--no-vision"));
    NIBBLER_VERIFY(!f.controller->serverOptions().supports("--no-image-fetch"));
    NIBBLER_VERIFY(!page.row(SettingsField::ImageFetch)->isEnabled());
    NIBBLER_COMPARE(page.rowMessage(SettingsField::ImageFetch),
                    std::string("The server installed does not take this setting; a newer one does."));
    // As it is, on: the server's own way.
    NIBBLER_VERIFY(page.form().isDefault(SettingsField::ImageFetch));
    NIBBLER_VERIFY(page.toggleSwitch(SettingsField::ImageFetch)->isOn());
    for (const SettingsField field :
         { SettingsField::Images, SettingsField::ImageMaxPixels, SettingsField::ImageCacheMib }) {
        NIBBLER_DATA_ROW(std::to_string(static_cast<int>(field)));
        NIBBLER_VERIFY(page.row(field)->isEnabled());
        NIBBLER_COMPARE(page.rowMessage(field), std::string());
    }
}

NIBBLER_TEST_CASE(picturesFromLinksOffIsSaved_andOnAgainLeavesTheFile)
{
    Fixture f;
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    MainThread::drain();
    ToggleSwitch* fetch = page.toggleSwitch(SettingsField::ImageFetch);
    NIBBLER_VERIFY(fetch->isOn());
    NIBBLER_VERIFY(page.row(SettingsField::ImageFetch)->isEnabled());
    NIBBLER_VERIFY(page.form().isDefault(SettingsField::ImageFetch));

    fetch->setOn(false);
    NIBBLER_VERIFY(!page.form().imageFetch);
    NIBBLER_VERIFY(!page.form().isDefault(SettingsField::ImageFetch));
    NIBBLER_VERIFY(page.saveButton()->isEnabled());
    NIBBLER_VERIFY(page.save());
    NIBBLER_VERIFY(!f.saved().imageFetch);
    NIBBLER_VERIFY(readFile(f.settingsFile()).find("\"imageFetch\": false") != std::string::npos);

    // Pictures off turn it off with them, as they do the other rows.
    page.toggleSwitch(SettingsField::Images)->setOn(false);
    NIBBLER_VERIFY(!page.row(SettingsField::ImageFetch)->isEnabled());
    page.toggleSwitch(SettingsField::Images)->setOn(true);

    // Switched on again, the default, which takes the key out.
    fetch->setOn(true);
    NIBBLER_VERIFY(page.form().isDefault(SettingsField::ImageFetch));
    NIBBLER_VERIFY(page.save());
    NIBBLER_VERIFY(f.saved().imageFetch);
    NIBBLER_VERIFY(readFile(f.settingsFile()).find("imageFetch") == std::string::npos);
}

NIBBLER_TEST_CASE(theSectionAndItsCards)
{
    Fixture f;
    SettingsPage& page = *f.page;
    // One page, Model (the network's settings are on Home, the W4 side
    // file is a part of its Configuration card), with its icon in the
    // navigation, embedded.
    NIBBLER_COMPARE(std::string(SettingsPage::kTitle), std::string("Model"));
    NIBBLER_VERIFY(!Resources::data(SettingsPage::kIcon).empty());
    // No Tuning section, and no icon for one.
    NIBBLER_VERIFY(Resources::data(":/nibbler/icons/tuning.svg").empty());

    // Cards as the Home page draws them: a header part that opens and
    // closes the card, rounded only at the top while it is open, the rows
    // as parts under it, the last one rounded at the bottom; in this order
    // and nothing else. Performance starts closed: its header is the whole
    // card, rounded all round, its rows hidden.
    NIBBLER_VERIFY(page.card("Tuning") == nullptr);
    NIBBLER_VERIFY(page.card("Network") == nullptr);
    // The W4 side file's cards of before: parts of Configuration now.
    NIBBLER_VERIFY(page.card("Side file") == nullptr);
    NIBBLER_VERIFY(page.card("Prompt options that need it") == nullptr);
    NIBBLER_VERIFY(page.card("W4 side file") == nullptr);
    const auto headerOf = [&](const char* title) -> ExpanderHeader* {
        const Widget* column = page.card(title);
        if (!column || column->children().empty())
            return nullptr;
        return dynamic_cast<ExpanderHeader*>(column->children().front());
    };
    const auto checkCard = [&](const char* title, const std::vector<SettingsField>& fields) {
        const Widget* column = page.card(title);
        NIBBLER_VERIFY(column != nullptr);
        if (!column)
            return;
        const std::vector<Widget*>& parts = column->children();
        NIBBLER_COMPARE(parts.size(), fields.size() + 1);
        if (parts.size() != fields.size() + 1)
            return;
        NIBBLER_VERIFY(headerOf(title) != nullptr);
        NIBBLER_COMPARE(static_cast<const CardPart*>(parts[0])->corners(), static_cast<int>(RoundTop));
        for (size_t i = 0; i < fields.size(); ++i) {
            NIBBLER_DATA_ROW(std::string(title) + " " + std::to_string(i));
            NIBBLER_VERIFY(parts[i + 1] == page.row(fields[i]));
            const int corners = i + 1 == fields.size() ? static_cast<int>(RoundBottom) : 0;
            NIBBLER_COMPARE(page.row(fields[i])->corners(), corners);
        }
    };
    // The options that act without the side file; those that need it are
    // in its part.
    const std::vector<SettingsField> performance = {
        SettingsField::PromptChunk,   SettingsField::Kv8,          SettingsField::CopyWide,
        SettingsField::SnapStride,    SettingsField::HostCacheGib, SettingsField::KvDisk,
        SettingsField::KvDiskGib,     SettingsField::CopyCorpusMib,
        SettingsField::QsaKey16,      SettingsField::PromptSliceMs, SettingsField::AgentSliceMs,
        SettingsField::Ultra,         SettingsField::UltraAccept,  SettingsField::UltraAcceptSampled,
        SettingsField::Gdn16,
    };
    // The W4 side file's rows: its switch and its file, and the prompt
    // options that need it.
    const std::vector<SettingsField> w4Rows = { SettingsField::W4, SettingsField::W4File, SettingsField::PromptK8,
                                                SettingsField::PromptK8Min };
    // Configuration: its rows, then the settings for 64 GB machines, a
    // part with a button rather than a setting of its own, then the W4
    // side file's part, last (theW4SideFileIsAPartOfTheConfigurationCard).
    {
        const Widget* column = page.card("Configuration");
        NIBBLER_VERIFY(column != nullptr);
        const std::vector<SettingsField> fields = { SettingsField::Ctx,           SettingsField::Slots,
                                                    SettingsField::KvGib,         SettingsField::KvOnDemand,
                                                    SettingsField::Snapshots,
                                                    SettingsField::TablesGpu,     SettingsField::NgramSsd,
                                                    SettingsField::NgramCacheMib, SettingsField::NgramBits };
        if (column) {
            const std::vector<Widget*>& parts = column->children();
            // The header, the rows, the 64 GB part, the W4 header and its
            // five parts.
            NIBBLER_COMPARE(parts.size(), fields.size() + 8);
            for (size_t i = 0; i < fields.size() && i + 1 < parts.size(); ++i) {
                NIBBLER_DATA_ROW("Configuration " + std::to_string(i));
                NIBBLER_VERIFY(parts[i + 1] == page.row(fields[i]));
                NIBBLER_COMPARE(page.row(fields[i])->corners(), 0);
            }
            const auto* apply =
                parts.size() > fields.size() + 1 ? dynamic_cast<const CardPart*>(parts[fields.size() + 1]) : nullptr;
            NIBBLER_VERIFY(apply != nullptr);
            if (apply) {
                NIBBLER_COMPARE(apply->corners(), 0);
                bool holdsButton = false;
                for (const Widget* w = page.apply64GbButton(); w; w = w->parentWidget())
                    holdsButton = holdsButton || w == apply;
                NIBBLER_VERIFY(holdsButton);
            }
            if (parts.size() > fields.size() + 2)
                NIBBLER_VERIFY(parts[fields.size() + 2] == page.w4Header());
        }
    }
    checkCard("Thinking", { SettingsField::ThinkingLoop, SettingsField::AnswerRoom });
    checkCard("Pictures", { SettingsField::Images, SettingsField::ImageFetch, SettingsField::ImageFetchPrivate,
                            SettingsField::ImageMaxPixels, SettingsField::ImageCacheMib });
    checkCard("Compatibility", { SettingsField::Alias, SettingsField::UnknownCallsAsText });
    // The cards in that order, the Mistral server's page's too: Memory
    // first, Performance last.
    {
        std::vector<const Widget*> columns;
        for (const char* title : { "Memory", "Configuration", "Thinking", "Pictures", "Compatibility",
                                   "Performance" })
            columns.push_back(page.card(title));
        const Widget* section = columns.front() ? columns.front()->parentWidget() : nullptr;
        NIBBLER_VERIFY(section != nullptr);
        if (section) {
            const std::vector<Widget*>& children = section->children();
            ptrdiff_t last = -1;
            for (const Widget* column : columns) {
                const ptrdiff_t at = std::find(children.begin(), children.end(), column) - children.begin();
                NIBBLER_VERIFY(at < static_cast<ptrdiff_t>(children.size()));
                NIBBLER_VERIFY(at > last);
                last = at;
            }
        }
    }

    ExpanderHeader* speedHead = headerOf("Performance");
    NIBBLER_VERIFY(speedHead != nullptr);
    if (!speedHead)
        return;
    NIBBLER_VERIFY(!speedHead->isOpen());
    NIBBLER_COMPARE(speedHead->corners(), static_cast<int>(RoundAll));
    for (const SettingsField field : performance) {
        NIBBLER_DATA_ROW(std::to_string(static_cast<int>(field)));
        NIBBLER_VERIFY(!shown(page.row(field)));
    }
    // Its header holds the presets.
    NIBBLER_VERIFY(page.presetBox() != nullptr);
    NIBBLER_VERIFY(page.presetBox()->parentWidget() == speedHead);
    // Opened, the card as the others.
    // Opened: the notes on the side file first -- off, and a wrong W4
    // file; left out while neither is so -- then the rows.
    speedHead->setOpen(true);
    {
        // Ultra mode's parts last, after it, hidden while its row is
        // closed: that row the last one shown, rounded at the bottom; the
        // kept conversations' disk space hidden while they are off. No
        // other header in the card.
        const std::vector<Widget*>& parts = page.card("Performance")->children();
        NIBBLER_COMPARE(parts.size(), performance.size() + 3);
        for (size_t i = 0; i < performance.size() && i + 3 < parts.size(); ++i) {
            NIBBLER_DATA_ROW("Performance " + std::to_string(i));
            NIBBLER_VERIFY(parts[i + 3] == page.row(performance[i]));
            NIBBLER_COMPARE(page.row(performance[i])->isHidden(),
                            isUltraPart(performance[i]) || performance[i] == SettingsField::KvDiskGib);
        }
        for (size_t i = 1; i < parts.size(); ++i)
            NIBBLER_COMPARE(dynamic_cast<const ExpanderHeader*>(parts[i]) != nullptr,
                            parts[i] == page.row(SettingsField::Ultra));
        NIBBLER_COMPARE(page.row(SettingsField::Ultra)->corners(), static_cast<int>(RoundBottom));
        NIBBLER_VERIFY(!page.sideFileOffShown());
        NIBBLER_VERIFY(!page.w4FileWrongShown());
        NIBBLER_COMPARE(page.performanceStatus(), std::string());
    }
    NIBBLER_VERIFY(f.optionsKnown());
    MainThread::drain();
    for (const SettingsField field : performance) {
        NIBBLER_DATA_ROW(std::to_string(static_cast<int>(field)));
        // Ultra mode's rows and the later ones are off, as this server
        // (0.4.8's options) does not take them; Ultra mode's parts are
        // hidden while its row is closed, the kept conversations' size
        // while they are off.
        if (takenOnlyByNewer(field)) {
            NIBBLER_COMPARE(shown(page.row(field)), !isUltraPart(field) && field != SettingsField::KvDiskGib);
            NIBBLER_VERIFY(!page.row(field)->isEnabled());
            continue;
        }
        NIBBLER_VERIFY(shown(page.row(field)));
        NIBBLER_VERIFY(page.row(field)->isEnabled());
        NIBBLER_COMPARE(page.rowMessage(field), std::string());
    }
    // The W4 side file's rows: hidden in its closed part; opened, on and
    // saying nothing.
    for (const SettingsField field : w4Rows) {
        NIBBLER_DATA_ROW("W4 closed " + std::to_string(static_cast<int>(field)));
        NIBBLER_VERIFY(!shown(page.row(field)));
    }
    page.w4Header()->setOpen(true);
    for (const SettingsField field : w4Rows) {
        NIBBLER_DATA_ROW("W4 " + std::to_string(static_cast<int>(field)));
        NIBBLER_VERIFY(shown(page.row(field)));
        NIBBLER_VERIFY(page.row(field)->isEnabled());
        NIBBLER_COMPARE(page.rowMessage(field), std::string());
    }
    page.w4Header()->setOpen(false);
    // Closed again: hidden with the card.
    speedHead->setOpen(false);
    NIBBLER_VERIFY(!shown(page.row(SettingsField::PromptChunk)));
    NIBBLER_VERIFY(!shown(page.row(SettingsField::QsaKey16)));
}

// The Performance header's presets: the box shows the preset the switches
// match, a pick sets the switches, and any other mix is Custom.
NIBBLER_TEST_CASE(thePresetsSetThePerformanceSwitches)
{
    Fixture f;
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    MainThread::drain();
    ComboBox* box = page.presetBox();
    NIBBLER_VERIFY(box != nullptr);
    if (!box)
        return;
    NIBBLER_COMPARE(box->items(),
                    (std::vector<std::string> { "Default", "Faster reading", "Faster writing", "Faster editing",
                                                "Everything on", "Custom" }));
    // No file: the server's defaults.
    NIBBLER_COMPARE(box->currentText(), std::string("Default"));

    // Faster editing: wide copy rounds and the 16-bit attention index.
    box->activated.emit(3);
    NIBBLER_COMPARE(box->currentText(), std::string("Faster editing"));
    NIBBLER_VERIFY(page.toggleSwitch(SettingsField::CopyWide)->isOn());
    NIBBLER_VERIFY(page.toggleSwitch(SettingsField::QsaKey16)->isOn());
    NIBBLER_VERIFY(!page.toggleSwitch(SettingsField::Kv8)->isOn());
    NIBBLER_VERIFY(page.saveButton()->isEnabled());
    // One switch more: Custom.
    page.toggleSwitch(SettingsField::Kv8)->setOn(true);
    NIBBLER_COMPARE(box->currentText(), std::string("Custom"));
    // Saved as the switches say.
    NIBBLER_VERIFY(page.save());
    NIBBLER_VERIFY(f.saved().copyWide);
    NIBBLER_VERIFY(f.saved().qsaKey16);
    NIBBLER_VERIFY(f.saved().kv8);
    // Default again: every switch as the server has it.
    box->activated.emit(0);
    NIBBLER_COMPARE(box->currentText(), std::string("Default"));
    NIBBLER_VERIFY(!page.toggleSwitch(SettingsField::CopyWide)->isOn());
    NIBBLER_VERIFY(!page.toggleSwitch(SettingsField::Kv8)->isOn());
    NIBBLER_VERIFY(page.save());
    NIBBLER_VERIFY(readFile(f.settingsFile()).find("copyWide") == std::string::npos);
}

NIBBLER_TEST_CASE(largerPromptChunksAreSaved_andOffTakesTheKeyOut)
{
    Fixture f;
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    MainThread::drain();
    ToggleSwitch* chunks = page.toggleSwitch(SettingsField::PromptChunk);
    NIBBLER_VERIFY(chunks != nullptr);
    // Off, the server's own 8192.
    NIBBLER_VERIFY(!chunks->isOn());
    NIBBLER_VERIFY(page.form().isDefault(SettingsField::PromptChunk));

    chunks->setOn(true);
    NIBBLER_VERIFY(page.form().largePromptChunks);
    NIBBLER_VERIFY(!page.form().isDefault(SettingsField::PromptChunk));
    NIBBLER_VERIFY(page.saveButton()->isEnabled());
    NIBBLER_VERIFY(page.save());
    NIBBLER_COMPARE(f.saved().promptChunk, 16384);
    NIBBLER_VERIFY(readFile(f.settingsFile()).find("\"promptChunk\": 16384") != std::string::npos);
    NIBBLER_VERIFY(chunks->isOn());

    // Switched off again, which takes the key out.
    chunks->setOn(false);
    NIBBLER_VERIFY(page.form().isDefault(SettingsField::PromptChunk));
    NIBBLER_VERIFY(page.save());
    NIBBLER_COMPARE(f.saved().promptChunk, 0);
    NIBBLER_VERIFY(readFile(f.settingsFile()).find("promptChunk") == std::string::npos);
}

NIBBLER_TEST_CASE(shortPromptsOnTheEightBitPathAreSaved_andOffTakesTheKeyOut)
{
    Fixture f;
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    MainThread::drain();
    ToggleSwitch* shortK8 = page.toggleSwitch(SettingsField::PromptK8Min);
    NIBBLER_VERIFY(shortK8 != nullptr);
    // Off, the server's own 4096.
    NIBBLER_VERIFY(!shortK8->isOn());
    NIBBLER_VERIFY(page.row(SettingsField::PromptK8Min)->isEnabled());
    NIBBLER_VERIFY(page.form().isDefault(SettingsField::PromptK8Min));

    shortK8->setOn(true);
    NIBBLER_VERIFY(page.form().shortPromptsK8);
    NIBBLER_VERIFY(!page.form().isDefault(SettingsField::PromptK8Min));
    NIBBLER_VERIFY(page.saveButton()->isEnabled());
    NIBBLER_VERIFY(page.save());
    const ServerSettings on = f.saved();
    NIBBLER_COMPARE(on.promptK8Min.value_or(-1), 0);
    NIBBLER_VERIFY(readFile(f.settingsFile()).find("\"promptK8Min\": 0") != std::string::npos);
    NIBBLER_VERIFY(shortK8->isOn());

    // Switched off again, which takes the key out.
    shortK8->setOn(false);
    NIBBLER_VERIFY(page.form().isDefault(SettingsField::PromptK8Min));
    NIBBLER_VERIFY(page.save());
    NIBBLER_VERIFY(!f.saved().promptK8Min);
    NIBBLER_VERIFY(readFile(f.settingsFile()).find("promptK8Min") == std::string::npos);
}

NIBBLER_TEST_CASE(theEightBitCacheIsSaved_andOffTakesTheKeyOut)
{
    Fixture f;
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    MainThread::drain();
    ToggleSwitch* kv8 = page.toggleSwitch(SettingsField::Kv8);
    NIBBLER_VERIFY(kv8 != nullptr);
    // Off, the 16-bit cache.
    NIBBLER_VERIFY(!kv8->isOn());
    NIBBLER_VERIFY(page.form().isDefault(SettingsField::Kv8));

    kv8->setOn(true);
    NIBBLER_VERIFY(page.form().kv8);
    NIBBLER_VERIFY(!page.form().isDefault(SettingsField::Kv8));
    NIBBLER_VERIFY(page.saveButton()->isEnabled());
    NIBBLER_VERIFY(page.save());
    NIBBLER_VERIFY(f.saved().kv8);
    NIBBLER_VERIFY(readFile(f.settingsFile()).find("\"kv8\": true") != std::string::npos);
    NIBBLER_VERIFY(kv8->isOn());

    // Switched off again, which takes the key out.
    kv8->setOn(false);
    NIBBLER_VERIFY(page.form().isDefault(SettingsField::Kv8));
    NIBBLER_VERIFY(page.save());
    NIBBLER_VERIFY(!f.saved().kv8);
    NIBBLER_VERIFY(readFile(f.settingsFile()).find("kv8") == std::string::npos);
}

// The 8-bit prompt path: a switch, on unless the file says "off"; on is
// the server's own default, so on leaves the key out of the file.
NIBBLER_TEST_CASE(theEightBitPromptPathSwitch_offIsSaved_onTakesTheKeyOut)
{
    Fixture f;
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    MainThread::drain();
    ToggleSwitch* k8 = page.toggleSwitch(SettingsField::PromptK8);
    NIBBLER_VERIFY(k8 != nullptr);
    // Nothing in the file: on, the default.
    NIBBLER_VERIFY(k8->isOn());
    NIBBLER_COMPARE(page.form().promptK8, std::string());
    NIBBLER_VERIFY(page.form().isDefault(SettingsField::PromptK8));
    NIBBLER_VERIFY(page.row(SettingsField::PromptK8)->isEnabled());

    k8->setOn(false);
    NIBBLER_COMPARE(page.form().promptK8, std::string("off"));
    NIBBLER_VERIFY(!page.form().isDefault(SettingsField::PromptK8));
    NIBBLER_VERIFY(page.saveButton()->isEnabled());
    NIBBLER_VERIFY(page.save());
    NIBBLER_COMPARE(f.saved().promptK8, std::string("off"));
    NIBBLER_VERIFY(readFile(f.settingsFile()).find("\"promptK8\": \"off\"") != std::string::npos);
    NIBBLER_VERIFY(!k8->isOn());

    // On again: the default, not "on", which takes the key out.
    k8->setOn(true);
    NIBBLER_COMPARE(page.form().promptK8, std::string());
    NIBBLER_VERIFY(page.form().isDefault(SettingsField::PromptK8));
    NIBBLER_VERIFY(page.save());
    NIBBLER_COMPARE(f.saved().promptK8, std::string());
    NIBBLER_VERIFY(readFile(f.settingsFile()).find("promptK8") == std::string::npos);
}

NIBBLER_TEST_CASE(aFilesPromptK8OnShowsOn_andIsKeptUntilTheSwitchIsTouched)
{
    Fixture f(R"({"promptK8": "on"})");
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    MainThread::drain();
    ToggleSwitch* k8 = page.toggleSwitch(SettingsField::PromptK8);
    NIBBLER_VERIFY(k8->isOn());
    NIBBLER_COMPARE(page.form().promptK8, std::string("on"));
    // Away from the default, so Reset to defaults has something to do.
    NIBBLER_VERIFY(!page.form().isDefault(SettingsField::PromptK8));
    NIBBLER_VERIFY(page.resetAllButton()->isEnabled());

    // Another setting saved: the file's "on" stays.
    setSlots(page, 2);
    NIBBLER_VERIFY(page.save());
    NIBBLER_COMPARE(f.saved().promptK8, std::string("on"));
    NIBBLER_VERIFY(readFile(f.settingsFile()).find("\"promptK8\": \"on\"") != std::string::npos);
    NIBBLER_VERIFY(k8->isOn());

    // Touched: off, then on, which is the default and no longer "on".
    k8->setOn(false);
    NIBBLER_COMPARE(page.form().promptK8, std::string("off"));
    k8->setOn(true);
    NIBBLER_COMPARE(page.form().promptK8, std::string());
    NIBBLER_VERIFY(page.save());
    NIBBLER_VERIFY(readFile(f.settingsFile()).find("promptK8") == std::string::npos);
}

NIBBLER_TEST_CASE(aFilesPromptK8OffShowsOff)
{
    Fixture f(R"({"promptK8": "off"})");
    NIBBLER_VERIFY(!f.page->toggleSwitch(SettingsField::PromptK8)->isOn());
    NIBBLER_COMPARE(f.page->form().promptK8, std::string("off"));
    NIBBLER_VERIFY(f.optionsKnown());
}

// The 16-bit index copy, as the 8-bit cache.
NIBBLER_TEST_CASE(theIndexCopyIsSaved_andOffTakesTheKeyOut)
{
    struct Row {
        SettingsField field;
        const char* key;
        bool ServerSettings::* flag;
    };
    const Row rows[] = {
        { SettingsField::QsaKey16, "qsaKey16", &ServerSettings::qsaKey16 },
    };
    for (const Row& row : rows) {
        NIBBLER_DATA_ROW(row.key);
        Fixture f;
        SettingsPage& page = *f.page;
        NIBBLER_VERIFY(f.optionsKnown());
        MainThread::drain();
        ToggleSwitch* toggle = page.toggleSwitch(row.field);
        NIBBLER_VERIFY(toggle != nullptr);
        // Off by default.
        NIBBLER_VERIFY(!toggle->isOn());
        NIBBLER_VERIFY(page.row(row.field)->isEnabled());
        NIBBLER_VERIFY(page.form().isDefault(row.field));

        toggle->setOn(true);
        NIBBLER_VERIFY(!page.form().isDefault(row.field));
        NIBBLER_VERIFY(page.saveButton()->isEnabled());
        NIBBLER_VERIFY(page.save());
        NIBBLER_VERIFY(f.saved().*row.flag);
        NIBBLER_VERIFY(readFile(f.settingsFile()).find("\"" + std::string(row.key) + "\": true")
                       != std::string::npos);
        NIBBLER_VERIFY(toggle->isOn());

        // Switched off again, which takes the key out.
        toggle->setOn(false);
        NIBBLER_VERIFY(page.form().isDefault(row.field));
        NIBBLER_VERIFY(page.save());
        NIBBLER_VERIFY(!(f.saved().*row.flag));
        NIBBLER_VERIFY(readFile(f.settingsFile()).find(row.key) == std::string::npos);
    }
}

// Wide copy rounds: on saves 128 rows, off takes the key out; another
// number of rows in the file (64, which the server takes too) shows on.
NIBBLER_TEST_CASE(wideCopyRoundsAreSaved_andOffTakesTheKeyOut)
{
    {
        Fixture f;
        SettingsPage& page = *f.page;
        NIBBLER_VERIFY(f.optionsKnown());
        MainThread::drain();
        ToggleSwitch* toggle = page.toggleSwitch(SettingsField::CopyWide);
        NIBBLER_VERIFY(toggle != nullptr);
        // Off by default.
        NIBBLER_VERIFY(!toggle->isOn());
        NIBBLER_VERIFY(page.row(SettingsField::CopyWide)->isEnabled());
        NIBBLER_VERIFY(page.form().isDefault(SettingsField::CopyWide));

        toggle->setOn(true);
        NIBBLER_VERIFY(!page.form().isDefault(SettingsField::CopyWide));
        NIBBLER_VERIFY(page.saveButton()->isEnabled());
        NIBBLER_VERIFY(page.save());
        NIBBLER_VERIFY(f.saved().copyWide);
        NIBBLER_VERIFY(readFile(f.settingsFile()).find("\"copyWide\": 128") != std::string::npos);
        NIBBLER_VERIFY(toggle->isOn());

        // Switched off again, which takes the key out.
        toggle->setOn(false);
        NIBBLER_VERIFY(page.form().isDefault(SettingsField::CopyWide));
        NIBBLER_VERIFY(page.save());
        NIBBLER_VERIFY(!f.saved().copyWide);
        NIBBLER_VERIFY(readFile(f.settingsFile()).find("copyWide") == std::string::npos);
    }
    {
        Fixture f(R"({"copyWide": 64})");
        NIBBLER_VERIFY(f.page->toggleSwitch(SettingsField::CopyWide)->isOn());
        NIBBLER_VERIFY(!f.page->form().isDefault(SettingsField::CopyWide));
        NIBBLER_VERIFY(f.optionsKnown());
    }
}

// Snapshots along long reads: on saves 8192 tokens, off takes the key
// out; another number of tokens in the file shows on.
NIBBLER_TEST_CASE(snapshotsAlongLongReadsAreSaved_andOffTakesTheKeyOut)
{
    {
        Fixture f;
        SettingsPage& page = *f.page;
        NIBBLER_VERIFY(f.optionsKnown());
        MainThread::drain();
        ToggleSwitch* toggle = page.toggleSwitch(SettingsField::SnapStride);
        NIBBLER_VERIFY(toggle != nullptr);
        // Off by default.
        NIBBLER_VERIFY(!toggle->isOn());
        NIBBLER_VERIFY(page.row(SettingsField::SnapStride)->isEnabled());
        NIBBLER_VERIFY(page.form().isDefault(SettingsField::SnapStride));

        toggle->setOn(true);
        NIBBLER_VERIFY(!page.form().isDefault(SettingsField::SnapStride));
        NIBBLER_VERIFY(page.saveButton()->isEnabled());
        NIBBLER_VERIFY(page.save());
        NIBBLER_VERIFY(f.saved().snapStride);
        NIBBLER_VERIFY(readFile(f.settingsFile()).find("\"snapStride\": 8192") != std::string::npos);
        NIBBLER_VERIFY(toggle->isOn());

        // Switched off again, which takes the key out.
        toggle->setOn(false);
        NIBBLER_VERIFY(page.form().isDefault(SettingsField::SnapStride));
        NIBBLER_VERIFY(page.save());
        NIBBLER_VERIFY(!f.saved().snapStride);
        NIBBLER_VERIFY(readFile(f.settingsFile()).find("snapStride") == std::string::npos);
    }
    {
        Fixture f(R"({"snapStride": 16384})");
        NIBBLER_VERIFY(f.page->toggleSwitch(SettingsField::SnapStride)->isOn());
        NIBBLER_VERIFY(!f.page->form().isDefault(SettingsField::SnapStride));
        NIBBLER_VERIFY(f.optionsKnown());
    }
}

// Long prompts in slices: on saves 600 ms, off takes the key out; another
// number of ms in the file shows on, is said under the row and is kept
// while the switch stays on.
NIBBLER_TEST_CASE(thePromptSlicesAreSaved_andAHandSetNumberIsKept)
{
    {
        Fixture f;
        SettingsPage& page = *f.page;
        NIBBLER_VERIFY(f.optionsKnown());
        MainThread::drain();
        ToggleSwitch* toggle = page.toggleSwitch(SettingsField::PromptSliceMs);
        NIBBLER_VERIFY(toggle != nullptr);
        NIBBLER_VERIFY(!toggle->isOn());
        NIBBLER_VERIFY(page.row(SettingsField::PromptSliceMs)->isEnabled());
        NIBBLER_COMPARE(page.rowMessage(SettingsField::PromptSliceMs), std::string());
        NIBBLER_VERIFY(page.form().isDefault(SettingsField::PromptSliceMs));

        toggle->setOn(true);
        NIBBLER_VERIFY(page.form().promptSlices);
        NIBBLER_VERIFY(!page.form().isDefault(SettingsField::PromptSliceMs));
        NIBBLER_VERIFY(page.saveButton()->isEnabled());
        NIBBLER_VERIFY(page.save());
        NIBBLER_COMPARE(f.saved().promptSliceMs, 600);
        NIBBLER_VERIFY(readFile(f.settingsFile()).find("\"promptSliceMs\": 600") != std::string::npos);
        NIBBLER_VERIFY(toggle->isOn());

        toggle->setOn(false);
        NIBBLER_VERIFY(page.form().isDefault(SettingsField::PromptSliceMs));
        NIBBLER_VERIFY(page.save());
        NIBBLER_COMPARE(f.saved().promptSliceMs, 0);
        NIBBLER_VERIFY(readFile(f.settingsFile()).find("promptSliceMs") == std::string::npos);
    }
    {
        Fixture f(R"({"promptSliceMs": 300, "mine": "kept"})");
        SettingsPage& page = *f.page;
        NIBBLER_VERIFY(f.optionsKnown());
        MainThread::drain();
        NIBBLER_VERIFY(page.toggleSwitch(SettingsField::PromptSliceMs)->isOn());
        NIBBLER_COMPARE(page.rowMessage(SettingsField::PromptSliceMs),
                        std::string("settings.json sets 300 ms rather than 600; kept while this is on."));
        // Saved with something else changed: the 300 stays.
        page.toggleSwitch(SettingsField::SnapStride)->setOn(true);
        NIBBLER_VERIFY(page.save());
        NIBBLER_COMPARE(f.saved().promptSliceMs, 300);
        NIBBLER_VERIFY(readFile(f.settingsFile()).find("\"mine\": \"kept\"") != std::string::npos);
        // Off and on again before Save: the number back.
        page.toggleSwitch(SettingsField::PromptSliceMs)->setOn(false);
        NIBBLER_COMPARE(page.rowMessage(SettingsField::PromptSliceMs), std::string());
        page.toggleSwitch(SettingsField::PromptSliceMs)->setOn(true);
        NIBBLER_VERIFY(!page.saveButton()->isEnabled());
        // Off saved, the key out; on again after that: the App's 600.
        page.toggleSwitch(SettingsField::PromptSliceMs)->setOn(false);
        NIBBLER_VERIFY(page.save());
        NIBBLER_COMPARE(f.saved().promptSliceMs, 0);
        NIBBLER_VERIFY(readFile(f.settingsFile()).find("promptSliceMs") == std::string::npos);
        page.toggleSwitch(SettingsField::PromptSliceMs)->setOn(true);
        NIBBLER_VERIFY(page.save());
        NIBBLER_COMPARE(f.saved().promptSliceMs, 600);
        NIBBLER_COMPARE(page.rowMessage(SettingsField::PromptSliceMs), std::string());
    }
    {
        // A server before the slices: the row off and saying why, the
        // file's choice shown as it is.
        Fixture f(R"({"promptSliceMs": 600})", "0.4.6");
        SettingsPage& page = *f.page;
        NIBBLER_VERIFY(f.optionsKnown());
        MainThread::drain();
        NIBBLER_VERIFY(!f.controller->serverOptions().supports("--prompt-slice-ms"));
        NIBBLER_VERIFY(f.controller->serverOptions().supports("--snap-stride"));
        NIBBLER_VERIFY(!page.row(SettingsField::PromptSliceMs)->isEnabled());
        NIBBLER_COMPARE(page.rowMessage(SettingsField::PromptSliceMs),
                        std::string("The server installed does not take this setting; a newer one does."));
        NIBBLER_VERIFY(page.toggleSwitch(SettingsField::PromptSliceMs)->isOn());
        NIBBLER_VERIFY(page.row(SettingsField::SnapStride)->isEnabled());
    }
}

// The RAM cache: an amount typed, as the conversation cache's; empty or 0
// takes the key out, more than 32 is refused before it is saved.
NIBBLER_TEST_CASE(theRamCacheIsTyped_andEmptyOrNoughtTakesTheKeyOut)
{
    Fixture f;
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    MainThread::drain();
    TextField* box = page.textField(SettingsField::HostCacheGib);
    NIBBLER_VERIFY(box != nullptr);
    // Off by default: empty.
    NIBBLER_COMPARE(box->text(), std::string());
    NIBBLER_VERIFY(page.row(SettingsField::HostCacheGib)->isEnabled());
    NIBBLER_VERIFY(page.form().isDefault(SettingsField::HostCacheGib));

    typeInto(page, SettingsField::HostCacheGib, "8");
    NIBBLER_VERIFY(!page.form().isDefault(SettingsField::HostCacheGib));
    NIBBLER_VERIFY(page.saveButton()->isEnabled());
    NIBBLER_VERIFY(page.save());
    NIBBLER_COMPARE(f.saved().hostCacheGib, 8.0);
    NIBBLER_VERIFY(readFile(f.settingsFile()).find("\"hostCacheGib\": 8") != std::string::npos);
    NIBBLER_COMPARE(box->text(), std::string("8"));

    // Too much: said, not saved.
    typeInto(page, SettingsField::HostCacheGib, "40");
    NIBBLER_COMPARE(page.rowMessage(SettingsField::HostCacheGib),
                    std::string("Enter a number of GiB from 0 to 32, or leave it empty."));
    NIBBLER_VERIFY(box->isInvalid());
    NIBBLER_VERIFY(!page.saveButton()->isEnabled());
    NIBBLER_VERIFY(!page.save());
    NIBBLER_COMPARE(f.saved().hostCacheGib, 8.0);

    // 0 is off, and takes the key out.
    typeInto(page, SettingsField::HostCacheGib, "0");
    NIBBLER_VERIFY(page.form().isDefault(SettingsField::HostCacheGib));
    NIBBLER_VERIFY(page.save());
    NIBBLER_COMPARE(f.saved().hostCacheGib, 0.0);
    NIBBLER_VERIFY(readFile(f.settingsFile()).find("hostCacheGib") == std::string::npos);

    // A part of a GiB, with a comma, then emptied: off again.
    typeInto(page, SettingsField::HostCacheGib, "2,5");
    NIBBLER_VERIFY(page.save());
    NIBBLER_COMPARE(f.saved().hostCacheGib, 2.5);
    typeInto(page, SettingsField::HostCacheGib, "");
    NIBBLER_VERIFY(page.form().isDefault(SettingsField::HostCacheGib));
    NIBBLER_VERIFY(page.save());
    NIBBLER_VERIFY(readFile(f.settingsFile()).find("hostCacheGib") == std::string::npos);
}

// The resume points: a number typed, empty the server's own choice (the key
// out of the file); 0 is a value. More than the settings take is refused
// before it is saved.
NIBBLER_TEST_CASE(theResumePointsAreTyped_andEmptyTakesTheKeyOut)
{
    Fixture f;
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    MainThread::drain();
    TextField* box = page.textField(SettingsField::Snapshots);
    NIBBLER_VERIFY(box != nullptr);
    NIBBLER_COMPARE(box->text(), std::string());
    NIBBLER_COMPARE(box->placeholder(), std::string("Automatic"));
    NIBBLER_VERIFY(page.row(SettingsField::Snapshots)->isEnabled());
    NIBBLER_VERIFY(page.form().isDefault(SettingsField::Snapshots));

    typeInto(page, SettingsField::Snapshots, "16");
    NIBBLER_VERIFY(page.saveButton()->isEnabled());
    NIBBLER_VERIFY(page.save());
    NIBBLER_VERIFY(f.saved().snapshots == std::optional<int>(16));
    NIBBLER_VERIFY(readFile(f.settingsFile()).find("\"snapshots\": 16") != std::string::npos);

    typeInto(page, SettingsField::Snapshots, "300");
    NIBBLER_COMPARE(page.rowMessage(SettingsField::Snapshots),
                    std::string("Enter a whole number from 0 to 256, or leave it empty."));
    NIBBLER_VERIFY(box->isInvalid());
    NIBBLER_VERIFY(!page.save());
    NIBBLER_VERIFY(f.saved().snapshots == std::optional<int>(16));

    // Nought: no resume points at all, a value kept in the file.
    typeInto(page, SettingsField::Snapshots, "0");
    NIBBLER_VERIFY(page.save());
    NIBBLER_VERIFY(f.saved().snapshots == std::optional<int>(0));
    NIBBLER_VERIFY(readFile(f.settingsFile()).find("\"snapshots\": 0") != std::string::npos);

    // Emptied: the server's own choice again, the key out.
    typeInto(page, SettingsField::Snapshots, "");
    NIBBLER_VERIFY(page.form().isDefault(SettingsField::Snapshots));
    NIBBLER_VERIFY(page.save());
    NIBBLER_VERIFY(!f.saved().snapshots);
    NIBBLER_VERIFY(readFile(f.settingsFile()).find("snapshots") == std::string::npos);
}

// The lookup tables in the GPU share: a switch, off by default, saved as
// true and taken out of the file when off; shown from a file that has it.
NIBBLER_TEST_CASE(theTablesInTheGpuShareAreSaved_andOffTakesTheKeyOut)
{
    {
        Fixture f;
        SettingsPage& page = *f.page;
        NIBBLER_VERIFY(f.optionsKnown());
        MainThread::drain();
        ToggleSwitch* toggle = page.toggleSwitch(SettingsField::TablesGpu);
        NIBBLER_VERIFY(toggle != nullptr);
        NIBBLER_VERIFY(!toggle->isOn());
        NIBBLER_VERIFY(page.row(SettingsField::TablesGpu)->isEnabled());

        toggle->setOn(true);
        NIBBLER_VERIFY(!page.form().isDefault(SettingsField::TablesGpu));
        NIBBLER_VERIFY(page.save());
        NIBBLER_VERIFY(f.saved().tablesGpu);
        NIBBLER_VERIFY(readFile(f.settingsFile()).find("\"tablesGpu\": true") != std::string::npos);

        toggle->setOn(false);
        NIBBLER_VERIFY(page.save());
        NIBBLER_VERIFY(!f.saved().tablesGpu);
        NIBBLER_VERIFY(readFile(f.settingsFile()).find("tablesGpu") == std::string::npos);
    }
    {
        Fixture f(R"({"tablesGpu": true, "snapshots": 8})");
        NIBBLER_VERIFY(f.page->toggleSwitch(SettingsField::TablesGpu)->isOn());
        NIBBLER_COMPARE(f.page->textField(SettingsField::Snapshots)->text(), std::string("8"));
        NIBBLER_VERIFY(f.optionsKnown());
    }
}

// The n-gram table on the SSD: a switch, off by default, saved as true and
// taken out of the file when off; its page cache's row shows only while
// it is on, takes MiB from 64 to 65536 and is saved as a number (empty:
// the server's 1024, no key). A file's values are shown.
NIBBLER_TEST_CASE(theNgramTableOnTheSsdIsSaved_withItsPageCache)
{
    {
        Fixture f;
        SettingsPage& page = *f.page;
        NIBBLER_VERIFY(f.optionsKnown());
        MainThread::drain();
        ToggleSwitch* toggle = page.toggleSwitch(SettingsField::NgramSsd);
        NIBBLER_VERIFY(toggle != nullptr);
        if (!toggle)
            return;
        NIBBLER_VERIFY(!toggle->isOn());
        NIBBLER_VERIFY(page.row(SettingsField::NgramSsd)->isEnabled());
        NIBBLER_COMPARE(page.rowMessage(SettingsField::NgramSsd), std::string());
        // Off: no page cache to size.
        NIBBLER_VERIFY(page.row(SettingsField::NgramCacheMib)->isHidden());

        toggle->setOn(true);
        NIBBLER_VERIFY(!page.row(SettingsField::NgramCacheMib)->isHidden());
        NIBBLER_VERIFY(page.row(SettingsField::NgramCacheMib)->isEnabled());
        NIBBLER_COMPARE(page.textField(SettingsField::NgramCacheMib)->text(), std::string());
        NIBBLER_COMPARE(page.textField(SettingsField::NgramCacheMib)->placeholder(), std::string("1024"));
        NIBBLER_VERIFY(page.save());
        NIBBLER_VERIFY(f.saved().ngramSsd);
        NIBBLER_VERIFY(!f.saved().ngramCacheMib);
        std::string file = readFile(f.settingsFile());
        NIBBLER_VERIFY(file.find("\"ngramSsd\": true") != std::string::npos);
        NIBBLER_VERIFY(file.find("ngramCacheMib") == std::string::npos);

        // A size the server does not take: said, and not saved.
        typeInto(page, SettingsField::NgramCacheMib, "32");
        NIBBLER_COMPARE(page.rowMessage(SettingsField::NgramCacheMib),
                        std::string("Enter a whole number of MiB from 64 to 65536, or leave it empty."));
        NIBBLER_VERIFY(page.textField(SettingsField::NgramCacheMib)->isInvalid());
        NIBBLER_VERIFY(!page.save());
        typeInto(page, SettingsField::NgramCacheMib, "2048");
        NIBBLER_COMPARE(page.rowMessage(SettingsField::NgramCacheMib), std::string());
        NIBBLER_VERIFY(page.save());
        NIBBLER_VERIFY(f.saved().ngramCacheMib == std::optional<int>(2048));
        NIBBLER_VERIFY(readFile(f.settingsFile()).find("\"ngramCacheMib\": 2048") != std::string::npos);

        // Off: the row goes, the switch's key too; the size stays for the
        // next time.
        toggle->setOn(false);
        NIBBLER_VERIFY(page.row(SettingsField::NgramCacheMib)->isHidden());
        NIBBLER_VERIFY(page.save());
        NIBBLER_VERIFY(!f.saved().ngramSsd);
        file = readFile(f.settingsFile());
        NIBBLER_VERIFY(file.find("ngramSsd") == std::string::npos);
        NIBBLER_VERIFY(file.find("\"ngramCacheMib\": 2048") != std::string::npos);
    }
    {
        Fixture f(R"({"ngramSsd": true, "ngramCacheMib": 512})");
        NIBBLER_VERIFY(f.optionsKnown());
        MainThread::drain();
        NIBBLER_VERIFY(f.page->toggleSwitch(SettingsField::NgramSsd)->isOn());
        NIBBLER_COMPARE(f.page->textField(SettingsField::NgramCacheMib)->text(), std::string("512"));
        NIBBLER_VERIFY(!f.page->row(SettingsField::NgramCacheMib)->isHidden());
    }
}

// A server 0.4.8 has no n-gram table on the SSD: its row is off and says
// why, the page cache's row is not shown even where the file turns it on,
// and nothing of it is passed to the server.
NIBBLER_TEST_CASE(anOlderServersNgramTableStaysInMemory)
{
    Fixture f(R"({"ngramSsd": true, "ngramCacheMib": 2048})", "0.4.8");
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    MainThread::drain();
    const ServerOptions& options = f.controller->serverOptions();
    NIBBLER_VERIFY(options.supports("--prompt-slice-ms"));
    NIBBLER_VERIFY(!options.supports("--ngram-ssd"));
    NIBBLER_VERIFY(!page.row(SettingsField::NgramSsd)->isEnabled());
    NIBBLER_COMPARE(page.rowMessage(SettingsField::NgramSsd),
                    std::string("The server installed does not take this setting; a newer one does."));
    NIBBLER_VERIFY(page.row(SettingsField::NgramCacheMib)->isHidden());
    // The file's values are kept as they are.
    NIBBLER_VERIFY(page.toggleSwitch(SettingsField::NgramSsd)->isOn());
    const ServerSettings saved = f.saved();
    NIBBLER_VERIFY(saved.ngramSsd);
    const std::vector<std::string> args = ServerCommand::arguments(f.controller->layout(), saved, options);
    NIBBLER_VERIFY(std::find(args.begin(), args.end(), "--ngram-ssd") == args.end());
    NIBBLER_VERIFY(std::find(args.begin(), args.end(), "--ngram-cache-mib") == args.end());
    NIBBLER_COMPARE(ServerCommand::leftOut(saved, options),
                    (std::vector<std::string> { "--ngram-ssd", "--ngram-cache-mib" }));
}

// The n-gram table's bits: a drop-down of 8, 5 and 4, 8 by default, saved
// as a number and taken out of the file at 8. Greyed while the table is on
// the SSD, showing 8 and saying why, the bits picked there again once it
// is not -- and never both in the file. Ultra mode has no part in it.
NIBBLER_TEST_CASE(theNgramTablesBitsArePickedAndSaved_notWithTheSsd)
{
    const std::string onSsd = "Not with the n-gram table on the SSD, which stays as it is in the model's files.";
    {
        Fixture f({}, "ngrambits");
        SettingsPage& page = *f.page;
        NIBBLER_VERIFY(f.optionsKnown());
        MainThread::drain();
        ComboBox* box = page.comboBox(SettingsField::NgramBits);
        NIBBLER_VERIFY(box != nullptr);
        if (!box)
            return;
        NIBBLER_COMPARE(box->items(), (std::vector<std::string> { "8 bits", "5 bits", "4 bits" }));
        NIBBLER_COMPARE(box->currentText(), std::string("8 bits"));
        NIBBLER_VERIFY(page.row(SettingsField::NgramBits)->isEnabled());
        NIBBLER_COMPARE(page.rowMessage(SettingsField::NgramBits), std::string());
        NIBBLER_VERIFY(!page.toggleSwitch(SettingsField::Ultra)->isOn());

        box->activated.emit(1);
        NIBBLER_COMPARE(box->currentText(), std::string("5 bits"));
        NIBBLER_VERIFY(page.saveButton()->isEnabled());
        NIBBLER_VERIFY(page.save());
        NIBBLER_COMPARE(f.saved().ngramBits, 5);
        NIBBLER_VERIFY(readFile(f.settingsFile()).find("\"ngramBits\": 5") != std::string::npos);
        NIBBLER_VERIFY(!page.saveButton()->isEnabled());
        std::vector<std::string> args =
            ServerCommand::arguments(f.controller->layout(), f.saved(), f.controller->serverOptions());
        const auto at = std::find(args.begin(), args.end(), "--ngram-bits");
        NIBBLER_VERIFY(at != args.end() && at + 1 != args.end() && *(at + 1) == "5");

        // The table to the SSD, and back before Save.
        ToggleSwitch* ssd = page.toggleSwitch(SettingsField::NgramSsd);
        ssd->setOn(true);
        NIBBLER_VERIFY(!page.row(SettingsField::NgramBits)->isEnabled());
        NIBBLER_COMPARE(page.rowMessage(SettingsField::NgramBits), onSsd);
        NIBBLER_COMPARE(box->currentText(), std::string("8 bits"));
        ssd->setOn(false);
        NIBBLER_VERIFY(page.row(SettingsField::NgramBits)->isEnabled());
        NIBBLER_COMPARE(page.rowMessage(SettingsField::NgramBits), std::string());
        NIBBLER_COMPARE(box->currentText(), std::string("5 bits"));
        NIBBLER_VERIFY(!page.saveButton()->isEnabled());

        // Saved there: the switch alone.
        ssd->setOn(true);
        NIBBLER_VERIFY(page.save());
        NIBBLER_VERIFY(f.saved().ngramSsd);
        NIBBLER_COMPARE(f.saved().ngramBits, 8);
        NIBBLER_VERIFY(readFile(f.settingsFile()).find("ngramBits") == std::string::npos);
        args = ServerCommand::arguments(f.controller->layout(), f.saved(), f.controller->serverOptions());
        NIBBLER_VERIFY(std::find(args.begin(), args.end(), "--ngram-ssd") != args.end());
        NIBBLER_VERIFY(std::find(args.begin(), args.end(), "--ngram-bits") == args.end());

        // 4 bits, and the defaults again.
        ssd->setOn(false);
        box->activated.emit(2);
        NIBBLER_VERIFY(page.save());
        NIBBLER_COMPARE(f.saved().ngramBits, 4);
        page.resetToDefaults();
        NIBBLER_COMPARE(box->currentText(), std::string("8 bits"));
        NIBBLER_VERIFY(page.save());
        NIBBLER_VERIFY(readFile(f.settingsFile()).find("ngramBits") == std::string::npos);
    }
    {
        // A file's value is shown, and nothing is to be saved.
        Fixture f(R"({"ngramBits": 4})", "ngrambits");
        NIBBLER_VERIFY(f.optionsKnown());
        MainThread::drain();
        NIBBLER_COMPARE(f.page->comboBox(SettingsField::NgramBits)->currentText(), std::string("4 bits"));
        NIBBLER_VERIFY(!f.page->saveButton()->isEnabled());
    }
    {
        // A server before it: the row off, the file's value kept and shown,
        // nothing passed.
        Fixture f(R"({"ngramBits": 4})", "kvdisk");
        SettingsPage& page = *f.page;
        NIBBLER_VERIFY(f.optionsKnown());
        MainThread::drain();
        NIBBLER_VERIFY(!page.row(SettingsField::NgramBits)->isEnabled());
        NIBBLER_COMPARE(page.rowMessage(SettingsField::NgramBits),
                        std::string("The server installed does not take this setting; a newer one does."));
        NIBBLER_COMPARE(page.comboBox(SettingsField::NgramBits)->currentText(), std::string("4 bits"));
        const std::vector<std::string> args =
            ServerCommand::arguments(f.controller->layout(), f.saved(), f.controller->serverOptions());
        NIBBLER_VERIFY(std::find(args.begin(), args.end(), "--ngram-bits") == args.end());
    }
}

// The settings for 64 GB machines: Apply fills in the server's recipe,
// shown on every row it touches, and Save keeps it; the button is done
// once the form has it.
NIBBLER_TEST_CASE(the64GbSettingsAreFilledInAtAClick)
{
    Fixture f;
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    MainThread::drain();
    PushButton* apply = page.apply64GbButton();
    NIBBLER_VERIFY(apply != nullptr);
    if (!apply)
        return;
    NIBBLER_COMPARE(apply->text(), std::string("Apply"));
    NIBBLER_VERIFY(apply->isEnabled());
    NIBBLER_COMPARE(page.apply64GbMessage(), std::string());

    apply->clicked.emit();
    NIBBLER_VERIFY(page.form().has64GbSettings());
    // 81,920 tokens: off the steps, the number itself.
    NIBBLER_COMPARE(page.sliderReadout(SettingsField::Ctx), std::string("81,920"));
    NIBBLER_COMPARE(page.sliderReadout(SettingsField::Slots), std::string("1"));
    NIBBLER_COMPARE(page.textField(SettingsField::KvGib)->text(), std::string("1"));
    NIBBLER_COMPARE(page.textField(SettingsField::Snapshots)->text(), std::string("8"));
    NIBBLER_VERIFY(page.toggleSwitch(SettingsField::TablesGpu)->isOn());
    NIBBLER_VERIFY(page.toggleSwitch(SettingsField::Kv8)->isOn());
    NIBBLER_VERIFY(page.toggleSwitch(SettingsField::Images)->isOn());
    NIBBLER_COMPARE(page.textField(SettingsField::ImageCacheMib)->text(), std::string("32"));
    // Prompt chunks of 4,096 tokens: the larger chunks' switch off.
    NIBBLER_VERIFY(!page.toggleSwitch(SettingsField::PromptChunk)->isOn());
    NIBBLER_VERIFY(!apply->isEnabled());
    NIBBLER_COMPARE(page.apply64GbMessage(), std::string("Filled in: Save keeps them."));
    // Not saved until Save.
    NIBBLER_VERIFY(!f.saved().tablesGpu);
    NIBBLER_VERIFY(page.saveButton()->isEnabled());

    NIBBLER_VERIFY(page.save());
    const ServerSettings saved = f.saved();
    NIBBLER_VERIFY(saved.tablesGpu);
    NIBBLER_COMPARE(saved.ctx, 81920);
    NIBBLER_COMPARE(saved.slots, 1);
    NIBBLER_VERIFY(saved.kv8);
    NIBBLER_COMPARE(saved.kvGib, 1.0);
    NIBBLER_VERIFY(saved.images);
    NIBBLER_VERIFY(saved.imageCacheMib == std::optional<int>(32));
    NIBBLER_COMPARE(saved.promptChunk, 4096);
    NIBBLER_VERIFY(saved.snapshots == std::optional<int>(8));
    NIBBLER_VERIFY(readFile(f.settingsFile()).find("\"promptChunk\": 4096") != std::string::npos);
    NIBBLER_COMPARE(page.apply64GbMessage(), std::string("These settings are in use."));
    // The chunk kept is said under its row.
    NIBBLER_COMPARE(page.rowMessage(SettingsField::PromptChunk),
                    std::string("settings.json sets chunks of 4096 tokens rather than 8192; kept while this is off."));
    // Pictures off, the leaner choice: still in use.
    page.toggleSwitch(SettingsField::Images)->setOn(false);
    NIBBLER_VERIFY(!apply->isEnabled());
    page.toggleSwitch(SettingsField::Images)->setOn(true);

    // One of them changed: the button is on again.
    setSlots(page, 2);
    NIBBLER_VERIFY(apply->isEnabled());
    NIBBLER_COMPARE(page.apply64GbMessage(), std::string());
}

NIBBLER_TEST_CASE(theInstalled030ServerTakesNoneOfTheNewerRows)
{
    // 0.3.0 has every other option, but not --prompt-chunk, --kv8,
    // --prompt-k8-min, --copy-wide, --snap-stride, --host-cache-gib or
    // --qsa-key16, which came after it: their rows are off, and say why.
    Fixture f(R"({"promptChunk": 16384, "kv8": true, "promptK8Min": 0, "copyWide": 128, )"
              R"("snapStride": 8192, "hostCacheGib": 8, "qsaKey16": true})",
              "0.3.0");
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    MainThread::drain();
    NIBBLER_VERIFY(f.controller->serverOptions().supports("--no-image-fetch"));
    for (const SettingsField field : { SettingsField::PromptChunk, SettingsField::Kv8,
                                       SettingsField::PromptK8Min, SettingsField::CopyWide,
                                       SettingsField::SnapStride, SettingsField::QsaKey16 }) {
        NIBBLER_DATA_ROW(std::to_string(static_cast<int>(field)));
        NIBBLER_VERIFY(!f.controller->serverOptions().supports(SettingsForm::optionOf(field)));
        NIBBLER_VERIFY(!page.row(field)->isEnabled());
        NIBBLER_COMPARE(page.rowMessage(field),
                        std::string("The server installed does not take this setting; a newer one does."));
        // The file's choice is shown as it is, and kept.
        NIBBLER_VERIFY(page.toggleSwitch(field)->isOn());
        NIBBLER_VERIFY(!page.form().isDefault(field));
    }
    // The RAM cache's amount, as the switches: off, said, and the file's
    // number shown and kept.
    NIBBLER_VERIFY(!f.controller->serverOptions().supports("--host-cache-gib"));
    NIBBLER_VERIFY(!page.row(SettingsField::HostCacheGib)->isEnabled());
    NIBBLER_COMPARE(page.rowMessage(SettingsField::HostCacheGib),
                    std::string("The server installed does not take this setting; a newer one does."));
    NIBBLER_COMPARE(page.textField(SettingsField::HostCacheGib)->text(), std::string("8"));
    NIBBLER_VERIFY(!page.form().isDefault(SettingsField::HostCacheGib));
    NIBBLER_VERIFY(page.row(SettingsField::ImageFetch)->isEnabled());
}

NIBBLER_TEST_CASE(whatIsTypedIsCheckedAndSaved)
{
    Fixture f(kSaved);
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    MainThread::drain();
    const std::string before = readFile(f.settingsFile());

    typeInto(page, SettingsField::ThinkingLoop, "many");
    NIBBLER_VERIFY(!page.rowMessage(SettingsField::ThinkingLoop).empty());
    NIBBLER_VERIFY(page.textField(SettingsField::ThinkingLoop)->isInvalid());
    NIBBLER_VERIFY(!page.saveButton()->isEnabled());
    NIBBLER_VERIFY(page.discardButton()->isEnabled());
    // Not saved while anything is wrong.
    NIBBLER_VERIFY(!page.save());
    NIBBLER_COMPARE(readFile(f.settingsFile()), before);

    typeInto(page, SettingsField::ThinkingLoop, "0");
    NIBBLER_COMPARE(page.rowMessage(SettingsField::ThinkingLoop), std::string());
    NIBBLER_VERIFY(!page.textField(SettingsField::ThinkingLoop)->isInvalid());
    NIBBLER_VERIFY(!page.saveButton()->isEnabled());
    setSlots(page, 2);
    NIBBLER_VERIFY(page.saveButton()->isEnabled());
    typeInto(page, SettingsField::KvGib, "12,5");
    NIBBLER_VERIFY(!page.form().kvAuto);
    typeInto(page, SettingsField::AnswerRoom, "0");
    typeInto(page, SettingsField::Alias, "my-model");
    page.toggleSwitch(SettingsField::PromptK8)->setOn(false);
    NIBBLER_COMPARE(page.form().promptK8, std::string("off"));

    page.saveButton()->clicked.emit();
    NIBBLER_VERIFY(!page.saveButton()->isEnabled());
    NIBBLER_VERIFY(!page.discardButton()->isEnabled());
    NIBBLER_VERIFY(!page.infoBar()->isHidden());
    NIBBLER_COMPARE(page.infoBar()->title(), std::string("Saved"));
    const ServerSettings s = f.saved();
    NIBBLER_COMPARE(s.slots, 2);
    NIBBLER_COMPARE(s.kvGib, 12.5);
    NIBBLER_VERIFY(s.answerRoom.has_value() && *s.answerRoom == 0);
    NIBBLER_VERIFY(s.thinkingLoop.has_value() && *s.thinkingLoop == 0);
    NIBBLER_COMPARE(s.alias, std::string("my-model"));
    NIBBLER_COMPARE(s.promptK8, std::string("off"));
    // The network's settings, Home's, as the file had them.
    NIBBLER_COMPARE(s.port, 9000);
    NIBBLER_COMPARE(s.listen, std::string("0.0.0.0"));
    NIBBLER_COMPARE(s.apiKey, std::string("secret"));
    // The rest of the file as it was.
    NIBBLER_VERIFY(readFile(f.settingsFile()).find("\"mine\": \"kept\"") != std::string::npos);
    // Shown as the file has them now: the number as the server reads it.
    NIBBLER_COMPARE(page.textField(SettingsField::KvGib)->text(), std::string("12.5"));
    // The cache emptied is the server's to size again.
    typeInto(page, SettingsField::KvGib, " ");
    NIBBLER_VERIFY(page.form().kvAuto);
    NIBBLER_VERIFY(page.save());
    NIBBLER_COMPARE(f.saved().kvGib, 0.0);
}

NIBBLER_TEST_CASE(theContextLengthIsASliderOfSteps)
{
    Fixture f;
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    MainThread::drain();
    showModelSection(page);
    Slider* slider = page.slider(SettingsField::Ctx);
    NIBBLER_VERIFY(slider != nullptr);
    NIBBLER_VERIFY(page.textField(SettingsField::Ctx) == nullptr);
    // In its row, as wide as the rows' text boxes, enabled.
    NIBBLER_VERIFY(page.row(SettingsField::Ctx)->isEnabled());
    NIBBLER_COMPARE(slider->width(), settingsCardStyle().textBoxWidth);
    NIBBLER_COMPARE(slider->stepCount(), 10);
    // No file: the server's default, 192K.
    NIBBLER_COMPARE(slider->value(), 6);
    NIBBLER_COMPARE(page.sliderReadout(SettingsField::Ctx), std::string("192K"));
    NIBBLER_VERIFY(page.form().isDefault(SettingsField::Ctx));
    NIBBLER_VERIFY(!page.saveButton()->isEnabled());

    // A click on 128K: the form takes the step's tokens, and the page has
    // something to save.
    clickStep(page, 5);
    NIBBLER_COMPARE(slider->value(), 5);
    NIBBLER_COMPARE(page.form().ctx, std::string("131072"));
    NIBBLER_COMPARE(page.sliderReadout(SettingsField::Ctx), std::string("128K"));
    NIBBLER_VERIFY(!page.form().isDefault(SettingsField::Ctx));
    NIBBLER_VERIFY(page.saveButton()->isEnabled());
    NIBBLER_VERIFY(page.discardButton()->isEnabled());
    NIBBLER_VERIFY(page.resetAllButton()->isEnabled());
    NIBBLER_COMPARE(page.rowMessage(SettingsField::Ctx), std::string());

    // Every step: its name in the readout, its tokens in the form.
    const char* const names[] = { "4K",   "8K",   "16K",  "32K",  "64K",
                                  "128K", "192K", "256K", "512K", "1M" };
    const char* const tokens[] = { "4096",   "8192",   "16384",  "32768",  "65536",
                                   "131072", "196608", "262144", "524288", "1048576" };
    for (int i = 0; i < 10; ++i) {
        NIBBLER_DATA_ROW(names[i]);
        clickStep(page, i);
        NIBBLER_COMPARE(slider->value(), i);
        NIBBLER_COMPARE(page.sliderReadout(SettingsField::Ctx), std::string(names[i]));
        NIBBLER_COMPARE(page.form().ctx, std::string(tokens[i]));
        NIBBLER_COMPARE(page.rowMessage(SettingsField::Ctx), std::string());
    }

    // Saved as the number of tokens; back on the default, as the default.
    clickStep(page, 8);
    NIBBLER_VERIFY(page.save());
    NIBBLER_COMPARE(f.saved().ctx, 524288);
    NIBBLER_COMPARE(page.sliderReadout(SettingsField::Ctx), std::string("512K"));
    NIBBLER_VERIFY(!page.saveButton()->isEnabled());
    clickStep(page, 6);
    NIBBLER_VERIFY(page.form().isDefault(SettingsField::Ctx));
    NIBBLER_VERIFY(page.save());
    NIBBLER_COMPARE(f.saved().ctx, 196608);
}

NIBBLER_TEST_CASE(aContextLengthOffTheStepsStaysUntilTheSliderIsMoved)
{
    Fixture f(R"({ "ctx": 128000, "slots": 4 })");
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    MainThread::drain();
    showModelSection(page);
    Slider* slider = page.slider(SettingsField::Ctx);
    // The thumb on the nearest step, the number itself in the readout, the
    // form as the file says.
    NIBBLER_COMPARE(slider->value(), 5);
    NIBBLER_COMPARE(page.sliderReadout(SettingsField::Ctx), std::string("128,000"));
    NIBBLER_COMPARE(page.form().ctx, std::string("128000"));
    NIBBLER_VERIFY(!page.saveButton()->isEnabled());
    NIBBLER_VERIFY(!page.discardButton()->isEnabled());

    // Shown again and saved, untouched: still 128000 in the file.
    page.hide();
    page.show();
    NIBBLER_COMPARE(page.form().ctx, std::string("128000"));
    NIBBLER_VERIFY(page.save());
    NIBBLER_COMPARE(f.saved().ctx, 128000);
    NIBBLER_VERIFY(readFile(f.settingsFile()).find("\"ctx\": 128000") != std::string::npos);
    NIBBLER_COMPARE(page.sliderReadout(SettingsField::Ctx), std::string("128,000"));
    // Another row changed and saved: the context length still untouched.
    setSlots(page, 2);
    NIBBLER_VERIFY(page.save());
    NIBBLER_COMPARE(f.saved().ctx, 128000);
    NIBBLER_COMPARE(f.saved().slots, 2);

    // A click on the step the thumb is at is a choice of that step.
    clickStep(page, 5);
    NIBBLER_COMPARE(page.form().ctx, std::string("131072"));
    NIBBLER_COMPARE(page.sliderReadout(SettingsField::Ctx), std::string("128K"));
    NIBBLER_VERIFY(page.saveButton()->isEnabled());
    // Thrown away: the file's number again, the thumb where it was.
    page.discardButton()->clicked.emit();
    NIBBLER_COMPARE(page.form().ctx, std::string("128000"));
    NIBBLER_COMPARE(slider->value(), 5);
    NIBBLER_COMPARE(page.sliderReadout(SettingsField::Ctx), std::string("128,000"));
    // Moved to another step: that step.
    clickStep(page, 7);
    NIBBLER_COMPARE(page.form().ctx, std::string("262144"));
    NIBBLER_COMPARE(page.sliderReadout(SettingsField::Ctx), std::string("256K"));

    // Reset to defaults: the server's 192K.
    page.resetAllButton()->clicked.emit();
    NIBBLER_COMPARE(page.form().ctx, std::string("196608"));
    NIBBLER_COMPARE(slider->value(), 6);
    NIBBLER_COMPARE(page.sliderReadout(SettingsField::Ctx), std::string("192K"));
    NIBBLER_VERIFY(page.form().isDefault(SettingsField::Ctx));
    NIBBLER_VERIFY(page.save());
    NIBBLER_COMPARE(f.saved().ctx, 196608);
}

NIBBLER_TEST_CASE(theW4FileHasToBeThere)
{
    Fixture f;
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    MainThread::drain();
    const std::string missing = Paths::toNative(f.dir.path() + "/nowhere/w4.safetensors");
    typeInto(page, SettingsField::W4File, missing);
    NIBBLER_COMPARE(page.rowMessage(SettingsField::W4File),
                    std::string("There is no file at this path."));
    NIBBLER_VERIFY(!page.saveButton()->isEnabled());
    // Paths are longer than names.
    NIBBLER_COMPARE(page.textField(SettingsField::W4File)->maxLength(), 1024);

    const std::string there = f.dir.path() + "/models/w4.safetensors";
    writeFile(there, "weights");
    typeInto(page, SettingsField::W4File, "\"" + Paths::toNative(there) + "\"");
    NIBBLER_COMPARE(page.rowMessage(SettingsField::W4File), std::string());
    NIBBLER_VERIFY(page.save());
    NIBBLER_VERIFY(Paths::isFile(f.saved().w4File));
    NIBBLER_COMPARE(Paths::toNative(f.saved().w4File), Paths::toNative(there));
}

NIBBLER_TEST_CASE(resetToDefaultsPutsTheDefaultsBack_andDiscardWhatIsSaved)
{
    Fixture f(kSaved);
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    MainThread::drain();

    // One field put back by hand: its own control.
    typeInto(page, SettingsField::ThinkingLoop, "");
    NIBBLER_VERIFY(page.form().isDefault(SettingsField::ThinkingLoop));
    NIBBLER_VERIFY(page.discardButton()->isEnabled());
    page.toggleSwitch(SettingsField::Images)->setOn(true);
    NIBBLER_VERIFY(page.form().isDefault(SettingsField::Images));

    // Thrown away: back to the file's.
    page.discardButton()->clicked.emit();
    NIBBLER_COMPARE(page.textField(SettingsField::ThinkingLoop)->text(), std::string("0"));
    NIBBLER_VERIFY(!page.toggleSwitch(SettingsField::Images)->isOn());
    NIBBLER_VERIFY(!page.discardButton()->isEnabled());

    // All of this page's, then saved: a file with none of their keys, but
    // its own and the network's, which are Home's.
    page.resetAllButton()->clicked.emit();
    for (const SettingsField field : pageFields()) {
        NIBBLER_DATA_ROW(std::to_string(static_cast<int>(field)));
        NIBBLER_VERIFY(page.form().isDefault(field));
    }
    NIBBLER_VERIFY(!page.resetAllButton()->isEnabled());
    NIBBLER_VERIFY(!page.form().isDefault(SettingsField::Port));
    NIBBLER_VERIFY(page.form().lan);
    // The requests at once back to the server's 8.
    NIBBLER_COMPARE(page.sliderReadout(SettingsField::Slots), std::string("8"));
    // The context length from 64K back to the server's 192K.
    NIBBLER_COMPARE(page.form().ctx, std::string("196608"));
    NIBBLER_COMPARE(page.slider(SettingsField::Ctx)->value(), 6);
    NIBBLER_COMPARE(page.sliderReadout(SettingsField::Ctx), std::string("192K"));
    // The 8-bit prompt path back to the server's own, on.
    NIBBLER_COMPARE(page.form().promptK8, std::string());
    NIBBLER_VERIFY(page.toggleSwitch(SettingsField::PromptK8)->isOn());
    NIBBLER_COMPARE(page.textField(SettingsField::ThinkingLoop)->text(), std::string());
    NIBBLER_VERIFY(page.save());
    ServerSettings network;
    network.port = 9000;
    network.listen = "0.0.0.0";
    network.apiKey = "secret";
    NIBBLER_VERIFY(f.saved() == network);
    const std::string file = readFile(f.settingsFile());
    NIBBLER_VERIFY(file.find("\"mine\": \"kept\"") != std::string::npos);
    for (const char* key : { "thinkingLoop", "images", "imageFetch", "promptK8", "promptChunk",
                             "kv8", "promptK8Min", "copyWide", "snapStride", "hostCacheGib", "qsaKey16" }) {
        NIBBLER_DATA_ROW(key);
        NIBBLER_VERIFY(file.find(key) == std::string::npos);
    }
}

NIBBLER_TEST_CASE(settingsChangedElsewhereAreTakenUpUnlessTyped)
{
    Fixture f(kSaved);
    SettingsPage& page = *f.page;
    // Saved by someone else -- the controller -- with nothing typed: shown.
    ServerSettings s = f.saved();
    s.alias = "first";
    NIBBLER_VERIFY(f.controller->saveSettings(s));
    NIBBLER_COMPARE(page.textField(SettingsField::Alias)->text(), std::string("first"));
    // With something typed, what was typed stays.
    setSlots(page, 2);
    s.alias = "second";
    NIBBLER_VERIFY(f.controller->saveSettings(s));
    NIBBLER_COMPARE(page.sliderReadout(SettingsField::Slots), std::string("2"));
    NIBBLER_COMPARE(page.textField(SettingsField::Alias)->text(), std::string("first"));
    NIBBLER_VERIFY(page.saveButton()->isEnabled());
    // Back from another page, what was typed is still there: the
    // navigation is only a way round the form.
    page.hide();
    page.show();
    NIBBLER_COMPARE(page.sliderReadout(SettingsField::Slots), std::string("2"));
    NIBBLER_COMPARE(page.textField(SettingsField::Alias)->text(), std::string("first"));
    NIBBLER_VERIFY(page.saveButton()->isEnabled());
    // With nothing typed, shown afresh it has the file as it is now.
    page.discardButton()->clicked.emit();
    page.hide();
    page.show();
    NIBBLER_COMPARE(page.textField(SettingsField::Alias)->text(), std::string("second"));
    NIBBLER_COMPARE(page.sliderReadout(SettingsField::Slots), std::string("4"));
    NIBBLER_VERIFY(!page.saveButton()->isEnabled());

    // The network saved from Home while something is typed here: a save
    // here leaves Home's port as it is.
    setSlots(page, 3);
    s.port = 9200;
    NIBBLER_VERIFY(f.controller->saveSettings(s));
    NIBBLER_VERIFY(page.save());
    NIBBLER_COMPARE(f.saved().port, 9200);
    NIBBLER_COMPARE(f.saved().slots, 3);
    NIBBLER_VERIFY(f.optionsKnown());
}

NIBBLER_TEST_CASE(aServerThatIsNotRunningNeedsNoRestart)
{
    Fixture f(kSaved);
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    MainThread::drain();
    setSlots(page, 2);
    NIBBLER_VERIFY(page.save());
    NIBBLER_VERIFY(!f.controller->restartNeeded());
    NIBBLER_COMPARE(page.infoBar()->title(), std::string("Saved"));
    NIBBLER_COMPARE(page.infoBar()->message(), std::string("The server starts with these settings."));
    NIBBLER_COMPARE(page.infoBar()->action(), std::string());
    // An edit puts the note away.
    setSlots(page, 3);
    NIBBLER_VERIFY(page.infoBar()->isHidden());
}

namespace {

// The main thread's queue and its timers turned until `done`: the page's
// plans wait for a timer (the form still for a moment).
bool waitWithTimers(const std::function<bool()>& done, int timeoutMs = 20000)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        MainThread::drain();
        Timer::tick();
        if (done())
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    MainThread::drain();
    return done();
}

bool startsWith(const std::string& text, const std::string& prefix)
{
    return text.rfind(prefix, 0) == 0;
}

bool has(const std::string& text, const std::string& part)
{
    return text.find(part) != std::string::npos;
}

// The page's plans from the stand-in's dry run (its installation has no
// model, so the page would not ask by itself): 30.0 GiB on the GPU at
// the defaults, pictures 1.6 of it, 0.5 more with wide copy rounds.
void planFromTheFake(Fixture& f)
{
    const ServerLayout layout(f.root);
    const ServerOptions options = f.controller->serverOptions();
    f.page->setPlanRunner([layout, options](const ServerSettings& settings, const std::vector<std::string>& extra,
                                            std::string* error, const std::function<bool()>& cancelled) {
        return ServerMemory::runPlan(layout, settings, options, error, cancelled, extra);
    });
}

} // namespace

// The Memory card at the top of the Model section: the verdict and the
// bars, as the Mistral server's page has them (the resume points' number
// on their own row); a change shows the bars after Save with the
// difference from what is saved, and Save keeps working.
NIBBLER_TEST_CASE(theMemoryCardShowsWhatTheSettingsTake)
{
    Fixture f;
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    showModelSection(page);
    NIBBLER_VERIFY(page.memoryCard() != nullptr);
    NIBBLER_VERIFY(page.card("Memory") == page.memoryCard());
    planFromTheFake(f);

    NIBBLER_VERIFY(waitWithTimers([&] { return page.memoryVerdict() == "Fits this PC's memory"; }));
    NIBBLER_VERIFY(waitWithTimers([&] { return !page.memoryPreview().busy(); }));
    NIBBLER_COMPARE(page.memoryStatus(), std::string("Fits"));
    NIBBLER_VERIFY(startsWith(page.memoryDetail(), "Left free after loading"));
    MemoryBar* gpu = page.memoryBar(0);
    MemoryBar* ram = page.memoryBar(1);
    NIBBLER_VERIFY(gpu && ram);
    NIBBLER_COMPARE(gpu->model().title, std::string("GPU memory"));
    NIBBLER_VERIFY(gpu->figure().rfind("31.5 of 64.0 GB", 0) == 0);
    const std::vector<std::string> legend = gpu->legend();
    NIBBLER_VERIFY(std::find(legend.begin(), legend.end(), "Pictures 1.6 GB") != legend.end());
    NIBBLER_VERIFY(std::find(legend.begin(), legend.end(), "Conversation cache 8.0 GB") != legend.end());
    NIBBLER_COMPARE(ram->model().title, std::string("Windows memory, pinned"));
    NIBBLER_COMPARE(gpu->marker(), -1.0);
    NIBBLER_COMPARE(page.memoryCost(SettingsField::Snapshots),
                    std::string("Takes 2.3 GB of RAM for 32 resume points, chosen by the server"));
    // At the top, the card's bars in sight: none under the heading.
    NIBBLER_VERIFY(!page.memoryStripShown());

    // Pictures off: the preview, against what is saved.
    page.toggleSwitch(SettingsField::Images)->setOn(false);
    NIBBLER_VERIFY(waitWithTimers([&] { return page.memoryStatus() == "After Save: \xe2\x88\x92" "1.6 GB GPU"; }));
    NIBBLER_VERIFY(gpu->marker() > 0);
    NIBBLER_VERIFY(has(page.memoryNote(), "after Save"));
    NIBBLER_COMPARE(page.memoryStripLine(), std::string("Memory \xc2\xb7 After Save: \xe2\x88\x92" "1.6 GB GPU"));
    // And the context to 1M: 0.3 GB more of the GPU's memory.
    clickStep(page, 9);
    NIBBLER_COMPARE(page.form().ctx, std::string("1048576"));
    NIBBLER_VERIFY(waitWithTimers([&] { return page.memoryStatus() == "After Save: \xe2\x88\x92" "1.3 GB GPU"; }));
    // The host tier: pinned memory.
    typeInto(page, SettingsField::HostCacheGib, "8");
    NIBBLER_VERIFY(waitWithTimers([&] {
        return page.memoryStatus() == "After Save: \xe2\x88\x92" "1.3 GB GPU, +8.0 GB RAM";
    }));
    // Save: what is saved is what is shown, no difference left.
    NIBBLER_VERIFY(page.save());
    NIBBLER_VERIFY(waitWithTimers([&] { return page.memoryStatus() == "Fits"; }));
    NIBBLER_COMPARE(gpu->marker(), -1.0);
    NIBBLER_COMPARE(page.memoryNote(), std::string("The bars show the memory with the settings saved."));
    NIBBLER_COMPARE(page.memoryStripLine(), std::string("Memory \xc2\xb7 Fits"));
    NIBBLER_COMPARE(f.saved().hostCacheGib, 8.0);
    NIBBLER_VERIFY(!f.saved().images);
}

// Under each row whose part the plan names, what that part takes, from the
// form's plan as the bars show it: live as the form changes; a part that
// takes nothing, or that the plan does not name, has no line.
NIBBLER_TEST_CASE(theRowsSayWhatTheirPartOfThePlanTakes)
{
    Fixture f;
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    showModelSection(page);
    NIBBLER_COMPARE(page.memoryCost(SettingsField::Ctx), std::string());
    // The stand-in's plans with the finer parts a newer server names: the
    // cache's own figure, 0.25 GiB a request, the index copy's 0.4 GiB.
    const ServerLayout layout(f.root);
    const ServerOptions options = f.controller->serverOptions();
    page.setPlanRunner([layout, options](const ServerSettings& settings, const std::vector<std::string>& extra,
                                         std::string* error, const std::function<bool()>& cancelled) {
        std::optional<MemoryPlan> plan = ServerMemory::runPlan(layout, settings, options, error, cancelled, extra);
        if (plan) {
            plan->engineKvPoolBytes = plan->kvGib * MemoryView::kGiB;
            plan->engineSlotsBytes = 0.25 * settings.slots * MemoryView::kGiB;
            plan->engineKey16Bytes = settings.qsaKey16 ? 0.4 * MemoryView::kGiB : 0.0;
        }
        return plan;
    });
    NIBBLER_VERIFY(waitWithTimers([&] { return page.memoryStatus() == "Fits"; }));
    // The defaults: 8 requests of 1 GiB of cache each.
    NIBBLER_COMPARE(page.memoryCost(SettingsField::Ctx), std::string("Takes 10.0 GB of GPU memory"));
    NIBBLER_COMPARE(page.memoryCost(SettingsField::Slots), std::string("Takes 2.0 GB of GPU memory"));
    NIBBLER_COMPARE(page.memoryCost(SettingsField::KvGib), std::string("Takes 8.0 GB of GPU memory"));
    NIBBLER_COMPARE(page.memoryCost(SettingsField::Snapshots),
                    std::string("Takes 2.3 GB of RAM for 32 resume points, chosen by the server"));
    NIBBLER_COMPARE(page.memoryCost(SettingsField::TablesGpu), std::string("Takes 20.0 GB of RAM"));
    NIBBLER_COMPARE(page.memoryCost(SettingsField::Images), std::string("Takes 1.6 GB of GPU memory"));
    NIBBLER_COMPARE(page.memoryCost(SettingsField::NgramSsd), std::string());
    NIBBLER_COMPARE(page.memoryCost(SettingsField::QsaKey16), std::string());
    NIBBLER_COMPARE(page.memoryCost(SettingsField::HostCacheGib), std::string());
    // Rows the plan has no part for: none.
    NIBBLER_COMPARE(page.memoryCost(SettingsField::Kv8), std::string());
    NIBBLER_COMPARE(page.memoryCost(SettingsField::ThinkingLoop), std::string());

    // Changed: the lines follow the form's plan.
    setSlots(page, 2);
    NIBBLER_VERIFY(waitWithTimers([&] {
        return page.memoryCost(SettingsField::Slots) == "Takes 0.5 GB of GPU memory";
    }));
    NIBBLER_COMPARE(page.memoryCost(SettingsField::Ctx), std::string("Takes 2.5 GB of GPU memory"));
    page.toggleSwitch(SettingsField::QsaKey16)->setOn(true);
    NIBBLER_VERIFY(waitWithTimers([&] {
        return page.memoryCost(SettingsField::QsaKey16) == "Takes 0.4 GB of GPU memory";
    }));
    typeInto(page, SettingsField::HostCacheGib, "8");
    NIBBLER_VERIFY(waitWithTimers([&] {
        return page.memoryCost(SettingsField::HostCacheGib) == "Takes 8.0 GB of RAM";
    }));
    page.toggleSwitch(SettingsField::TablesGpu)->setOn(true);
    NIBBLER_VERIFY(waitWithTimers([&] {
        return page.memoryCost(SettingsField::TablesGpu) == "Takes 20.0 GB of GPU memory";
    }));
    page.toggleSwitch(SettingsField::Images)->setOn(false);
    NIBBLER_VERIFY(waitWithTimers([&] { return page.memoryCost(SettingsField::Images).empty(); }));
    page.discardChanges();
    NIBBLER_VERIFY(waitWithTimers([&] {
        return page.memoryCost(SettingsField::Slots) == "Takes 2.0 GB of GPU memory";
    }));
}

// The n-gram table on the SSD reaches the dry run: its 19.07 GiB leave the
// pinned bar, and its page cache, plain RAM, is said beside the bars and
// counted in the RAM the change makes.
NIBBLER_TEST_CASE(theMemoryCardFollowsTheNgramTableOnTheSsd)
{
    Fixture f;
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    showModelSection(page);
    planFromTheFake(f);
    NIBBLER_VERIFY(waitWithTimers([&] { return page.memoryStatus() == "Fits"; }));
    NIBBLER_VERIFY(!has(page.memoryDetail(), "page cache"));

    page.toggleSwitch(SettingsField::NgramSsd)->setOn(true);
    NIBBLER_VERIFY(waitWithTimers([&] { return page.memoryStatus() == "After Save: \xe2\x88\x92" "18.1 GB RAM"; }));
    NIBBLER_VERIFY(has(page.memoryDetail(), "The n-gram table's page cache takes 1.0 GB of "));
    MemoryBar* ram = page.memoryBar(1);
    NIBBLER_VERIFY(ram != nullptr);
    if (ram) {
        const std::vector<std::string> legend = ram->legend();
        NIBBLER_VERIFY(std::find(legend.begin(), legend.end(), "Model tables 0.9 GB") != legend.end());
    }

    // A larger page cache: more of the RAM.
    typeInto(page, SettingsField::NgramCacheMib, "4096");
    NIBBLER_VERIFY(waitWithTimers([&] { return page.memoryStatus() == "After Save: \xe2\x88\x92" "15.1 GB RAM"; }));
    NIBBLER_VERIFY(has(page.memoryDetail(), "page cache takes 4.0 GB of "));
}

// The n-gram table's bits reach the dry run: the tables shrink in the
// pinned bar, or in the GPU's with the tables there.
NIBBLER_TEST_CASE(theMemoryCardFollowsTheNgramTablesBits)
{
    Fixture f({}, "ngrambits");
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    showModelSection(page);
    planFromTheFake(f);
    // The dry runs too are the server's that takes it.
    setVariable("FAKE_NIBBLER_HELP", "ngrambits");
    NIBBLER_VERIFY(waitWithTimers([&] { return page.memoryStatus() == "Fits"; }));

    ComboBox* box = page.comboBox(SettingsField::NgramBits);
    NIBBLER_VERIFY(box != nullptr);
    if (!box)
        return;
    box->activated.emit(1);
    NIBBLER_VERIFY(waitWithTimers([&] { return page.memoryStatus() == "After Save: \xe2\x88\x92" "6.6 GB RAM"; }));
    NIBBLER_COMPARE(page.memoryCost(SettingsField::TablesGpu), std::string("Takes 13.4 GB of RAM"));
    box->activated.emit(2);
    NIBBLER_VERIFY(waitWithTimers([&] { return page.memoryStatus() == "After Save: \xe2\x88\x92" "8.3 GB RAM"; }));
    MemoryBar* ram = page.memoryBar(1);
    NIBBLER_VERIFY(ram != nullptr);
    if (ram) {
        const std::vector<std::string> legend = ram->legend();
        NIBBLER_VERIFY(std::find(legend.begin(), legend.end(), "Model tables 11.7 GB") != legend.end());
    }

    page.toggleSwitch(SettingsField::TablesGpu)->setOn(true);
    NIBBLER_VERIFY(waitWithTimers([&] {
        return page.memoryCost(SettingsField::TablesGpu) == "Takes 11.7 GB of GPU memory";
    }));
}

// The resume points and the tables in the GPU share reach the dry run: a
// number of resume points is the plan's, not the server's choice, and the
// tables move from the pinned bar to the GPU's.
NIBBLER_TEST_CASE(theMemoryCardFollowsTheResumePointsAndTheTables)
{
    Fixture f;
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    showModelSection(page);
    planFromTheFake(f);
    NIBBLER_VERIFY(waitWithTimers([&] { return page.memoryStatus() == "Fits"; }));
    NIBBLER_VERIFY(has(page.memoryCost(SettingsField::Snapshots), "for 32 resume points, chosen by the server"));

    // A number typed: the plan's, no word of the server's choice.
    typeInto(page, SettingsField::Snapshots, "8");
    NIBBLER_VERIFY(waitWithTimers([&] {
        return page.memoryCost(SettingsField::Snapshots) == std::string("Takes 0.6 GB of RAM");
    }));
    NIBBLER_VERIFY(waitWithTimers([&] { return has(page.memoryStatus(), "1.7 GB RAM"); }));

    page.toggleSwitch(SettingsField::TablesGpu)->setOn(true);
    NIBBLER_VERIFY(waitWithTimers([&] { return has(page.memoryStatus(), "+20.0 GB GPU"); }));
    NIBBLER_VERIFY(has(page.memoryStatus(), "21.7 GB RAM"));
    MemoryBar* gpu = page.memoryBar(0);
    NIBBLER_VERIFY(gpu != nullptr);
    if (gpu) {
        const std::vector<std::string> legend = gpu->legend();
        NIBBLER_VERIFY(std::find(legend.begin(), legend.end(), "Model tables 20.0 GB") != legend.end());
        // The model's own part as before: the tables are not counted twice.
        NIBBLER_VERIFY(std::find(legend.begin(), legend.end(), "Model 16.0 GB") != legend.end());
    }

    NIBBLER_VERIFY(page.save());
    NIBBLER_VERIFY(waitWithTimers([&] { return page.memoryStatus() == "Fits"; }));
    NIBBLER_VERIFY(f.saved().tablesGpu);
}

// Every plan is asked with the port of the server, so a server from 0.4.6
// counts the one running there as stopped; where it says it did, the card
// says so.
NIBBLER_TEST_CASE(thePlansAreAskedWithTheServersPort)
{
    Fixture f(R"({"port": 9123})");
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    showModelSection(page);
    const ServerLayout layout(f.root);
    const ServerOptions options = f.controller->serverOptions();
    auto ports = std::make_shared<std::vector<int>>();
    f.page->setPlanRunner([layout, options, ports](const ServerSettings& settings,
                                                   const std::vector<std::string>& extra, std::string* error,
                                                   const std::function<bool()>& cancelled) {
        ports->push_back(settings.port);
        return ServerMemory::runPlan(layout, settings, options, error, cancelled, extra);
    });
    setVariable("FAKE_NIBBLER_RUNNING", "9123");
    const bool counted = waitWithTimers([&] { return has(page.memoryNote(), "counted as free"); });
    setVariable("FAKE_NIBBLER_RUNNING", nullptr);
    NIBBLER_VERIFY(counted);
    NIBBLER_COMPARE(page.memoryNote(), std::string("The bars show the memory with the settings saved. The running "
                                                   "server's memory is counted as free."));
    NIBBLER_VERIFY(!ports->empty());
    for (int port : *ports)
        NIBBLER_COMPARE(port, 9123);
}

// With the model loaded -- the stand-in server running on the port, taken
// on as one started by hand -- the first plan carries the stand-ins for
// the server's own choices (the automatic cache's size and the resume
// points of the plan made with nothing loaded); a plan that says the
// running server was counted as stopped is asked again without them, and
// the card says so. Another process on the port that does not count
// itself (an older server, Linux's) gets them again, and a newer one that
// counts is learned anew. Each plan's arguments as the stand-in got them.
NIBBLER_TEST_CASE(withTheModelLoadedTheStandInsGoOnceTheServerCountsItself)
{
    const int port = nibbler::test::freePort();
    NIBBLER_VERIFY(port > 0);
    Fixture f(R"({"port": )" + std::to_string(port) + "}");
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    showModelSection(page);
    const std::string log = f.dir.path() + "/plans.log";
    setVariable("FAKE_NIBBLER_PLAN_LOG", log.c_str());
    // What each plan was asked with: the cache's size, the arguments after
    // the settings and the port.
    struct Call {
        double kvGib = 0;
        std::vector<std::string> extra;
        int port = 0;
    };
    auto calls = std::make_shared<std::vector<Call>>();
    auto lock = std::make_shared<std::mutex>();
    const ServerLayout layout(f.root);
    const ServerOptions options = f.controller->serverOptions();
    page.setPlanRunner([layout, options, calls, lock](const ServerSettings& settings,
                                                      const std::vector<std::string>& extra, std::string* error,
                                                      const std::function<bool()>& cancelled) {
        {
            std::lock_guard<std::mutex> guard(*lock);
            calls->push_back({ settings.kvGib, extra, settings.port });
        }
        return ServerMemory::runPlan(layout, settings, options, error, cancelled, extra);
    });
    const auto callCount = [&] {
        std::lock_guard<std::mutex> guard(*lock);
        return calls->size();
    };
    const auto callAt = [&](size_t i) {
        std::lock_guard<std::mutex> guard(*lock);
        return (*calls)[i];
    };
    const auto standIns = [](const Call& call) {
        return call.kvGib == 8.0 && call.extra == std::vector<std::string>{ "--snapshots", "32" };
    };
    const auto none = [](const Call& call) { return call.kvGib == 0.0 && call.extra.empty(); };
    const auto settled = [&] { return !page.memoryPreview().busy() && page.memoryPreview().formCurrent(); };

    // Nothing loaded: the plan the stand-ins come from (the stand-in's
    // automatic cache, 1 GiB a request, and its 32 resume points).
    NIBBLER_VERIFY(waitWithTimers([&] { return page.memoryStatus() == "Fits" && settled(); }));
    NIBBLER_VERIFY(callCount() > 0 && none(callAt(callCount() - 1)));

    // The model loaded, by a server that counts itself as stopped.
    Paths::makePath(f.root + "/models");
    setVariable("FAKE_NIBBLER_RUNNING", (std::to_string(port) + ":pid=111").c_str());
    const size_t beforeLoad = callCount();
    nibbler::test::RunningStandIn server(f.root + "/bin/nibbler.exe", port, f.root + "/models");
    NIBBLER_VERIFY(server.pid != 0);
    NIBBLER_VERIFY(waitWithTimers([&] {
        f.controller->refresh();
        return f.controller->status().state == ServerState::Running;
    }));
    NIBBLER_VERIFY(waitWithTimers([&] { return has(page.memoryNote(), "counted as free") && settled(); }));
    std::cout << "   loaded: " << callCount() - beforeLoad << " plans\n";
    NIBBLER_VERIFY(callCount() >= beforeLoad + 2);
    NIBBLER_VERIFY(standIns(callAt(beforeLoad)));
    NIBBLER_VERIFY(none(callAt(callCount() - 1)));
    NIBBLER_COMPARE(callAt(callCount() - 1).port, port);
    NIBBLER_COMPARE(page.memoryStatus(), std::string("Fits"));

    // Another process on the port that does not count itself: the
    // stand-ins again, and no line.
    setVariable("FAKE_NIBBLER_RUNNING", (std::to_string(port) + ":uncounted:pid=222").c_str());
    size_t before = callCount();
    page.toggleSwitch(SettingsField::Images)->setOn(false);
    NIBBLER_VERIFY(waitWithTimers([&] {
        return callCount() >= before + 2 && standIns(callAt(callCount() - 1)) && settled();
    }));
    NIBBLER_VERIFY(none(callAt(before)));
    NIBBLER_VERIFY(!has(page.memoryNote(), "counted as free"));

    // A newer one that counts itself, learned anew: the first plan with the
    // stand-ins, the next without.
    setVariable("FAKE_NIBBLER_RUNNING", (std::to_string(port) + ":pid=333").c_str());
    before = callCount();
    page.toggleSwitch(SettingsField::CopyWide)->setOn(true);
    NIBBLER_VERIFY(waitWithTimers([&] { return has(page.memoryNote(), "counted as free") && settled(); }));
    NIBBLER_VERIFY(callCount() >= before + 2);
    NIBBLER_VERIFY(standIns(callAt(before)));
    NIBBLER_VERIFY(none(callAt(callCount() - 1)));

    // The stand-in got what the page passed: the first plan with the model
    // loaded with --kv-gib and --snapshots, the last without.
    std::string lines;
    NIBBLER_VERIFY(Paths::readFile(log, &lines));
    std::vector<std::string> asked;
    std::istringstream in(lines);
    for (std::string line; std::getline(in, line);)
        if (!line.empty())
            asked.push_back(line);
    NIBBLER_COMPARE(asked.size(), callCount());
    if (asked.size() == callCount() && asked.size() > beforeLoad) {
        NIBBLER_VERIFY(has(asked[beforeLoad], "--snapshots [32]") && has(asked[beforeLoad], "--kv-gib"));
        NIBBLER_VERIFY(!has(asked.back(), "--snapshots") && !has(asked.back(), "--kv-gib"));
        NIBBLER_VERIFY(has(asked.back(), "--port [" + std::to_string(port) + "]"));
    }

    setVariable("FAKE_NIBBLER_RUNNING", nullptr);
    setVariable("FAKE_NIBBLER_PLAN_LOG", nullptr);
    f.controller->stop();
    waitWithTimers([&] { return f.controller->status().state == ServerState::Stopped; }, 10000);
}

// The bars stay in sight: scrolled down past the open card, smaller
// copies stand under the page's heading; dragging the context's slider
// moves them while it is held, before it is let go. A card closed by the
// user shows none, scrolled or not.
NIBBLER_TEST_CASE(theBarsFollowADragBelowTheCard)
{
    Fixture f;
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    showModelSection(page);
    planFromTheFake(f);
    NIBBLER_VERIFY(waitWithTimers([&] { return page.memoryBar(0) && !page.memoryPreview().busy(); }));
    page.activateLayout();
    NIBBLER_VERIFY(!page.memoryStripShown());
    NIBBLER_VERIFY(page.memoryStripBar(0) == nullptr);

    // Scrolled until the card's bars are above the rows' top.
    ScrollArea* scroll = page.scrollArea();
    scroll->setScrollPosition(scroll->maximumScroll());
    NIBBLER_VERIFY(scroll->scrollPosition() > 0);
    NIBBLER_VERIFY(page.memoryStripShown());
    MemoryBar* gpu = page.memoryStripBar(0);
    NIBBLER_VERIFY(gpu && page.memoryStripBar(1));
    NIBBLER_VERIFY(gpu->compact());
    NIBBLER_COMPARE(gpu->figure(), page.memoryBar(0)->figure());
    NIBBLER_COMPARE(page.memoryStripLine(), std::string("Memory \xc2\xb7 Fits"));
    page.activateLayout();

    // The context's slider pressed and dragged to 1M, still held.
    Slider* slider = page.slider(SettingsField::Ctx);
    const int sliderTop = slider->mapTo(&page, Point(0, 0)).y;
    MouseEvent e;
    e.pos = Point(static_cast<int>(slider->stepPosition(page.slider(SettingsField::Ctx)->value())),
                  slider->height() / 2);
    e.button = MouseButton::Left;
    e.buttons = static_cast<int>(MouseButton::Left);
    slider->dispatchMousePress(e);
    e.button = MouseButton::None;
    e.pos = Point(static_cast<int>(slider->stepPosition(9)), slider->height() / 2);
    slider->dispatchMouseMove(e);
    NIBBLER_COMPARE(page.form().ctx, std::string("1048576"));
    // The plan of 1M comes while the slider is held: 0.3 GB more.
    NIBBLER_VERIFY(waitWithTimers([&] { return page.memoryStatus() == "After Save: +0.3 GB GPU"; }));
    NIBBLER_COMPARE(page.memoryStripLine(), std::string("Memory \xc2\xb7 After Save: +0.3 GB GPU"));
    NIBBLER_VERIFY(gpu->marker() > 0);
    NIBBLER_COMPARE(gpu->figure(), page.memoryBar(0)->figure());
    NIBBLER_VERIFY(gpu->figure().rfind("31.8 of 64.0 GB", 0) == 0);
    // Still there while the card's parts changed under it: the rows did
    // not move under the slider.
    page.activateLayout();
    NIBBLER_VERIFY(page.memoryStripShown());
    NIBBLER_COMPARE(slider->mapTo(&page, Point(0, 0)).y, sliderTop);
    e.buttons = 0;
    e.button = MouseButton::Left;
    slider->dispatchMouseRelease(e);

    // Back at the top the card's own bars are in sight again.
    scroll->setScrollPosition(0);
    NIBBLER_VERIFY(!page.memoryStripShown());
    // The card closed by its header: no strip, at the top or scrolled.
    ExpanderHeader* header = page.memoryCardHeader();
    const auto clickHeader = [&] {
        MouseEvent click;
        click.pos = Point(header->width() / 2, header->height() / 2);
        click.button = MouseButton::Left;
        click.buttons = static_cast<int>(MouseButton::Left);
        header->dispatchMousePress(click);
        click.buttons = 0;
        header->dispatchMouseRelease(click);
    };
    clickHeader();
    NIBBLER_VERIFY(!header->isOpen());
    NIBBLER_VERIFY(!page.memoryStripShown());
    page.activateLayout();
    scroll->setScrollPosition(scroll->maximumScroll());
    NIBBLER_VERIFY(scroll->scrollPosition() > 0);
    NIBBLER_VERIFY(!page.memoryStripShown());
    scroll->setScrollPosition(0);
    clickHeader();
    NIBBLER_VERIFY(header->isOpen());
    NIBBLER_VERIFY(!page.memoryStripShown());
}

// A refusal: the server's own sentence.
NIBBLER_TEST_CASE(theMemoryCardSaysWhyItDoesNotFit)
{
    Fixture f;
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    showModelSection(page);
    setVariable("FAKE_NIBBLER_PLAN",
                R"({"format":1,"ok":false,"error":"not enough GPU memory: the model needs 45.0 GiB",)"
                R"("system":{"gpuShare":34359738368,"sharedGpuMemory":49905668096},)"
                R"("need":{"device":48318382080,"pinned":24159191040},"plan":{"kvGib":4.0}})");
    planFromTheFake(f);
    // Every plan of the round the same refusal: the variable stays until
    // the round is over.
    const bool refused = waitWithTimers([&] {
        return page.memoryVerdict() == "Does not fit this PC's memory" && !page.memoryPreview().busy();
    });
    setVariable("FAKE_NIBBLER_PLAN", nullptr);
    NIBBLER_VERIFY(refused);
    NIBBLER_COMPARE(page.memoryDetail(), std::string("Not enough GPU memory: the model needs 45.0 GiB."));
    NIBBLER_COMPARE(page.memoryStatus(), std::string("Does not fit"));
    NIBBLER_VERIFY(page.memoryBar(0) && page.memoryBar(0)->model().freeBytes() < 0);
    // A server without the parts: the note says a newer one names them.
    NIBBLER_VERIFY(has(page.memoryNote(), "newer server"));
}

// A server without the dry run (0.4.2 and before): the card says what is
// needed, and nothing else changes.
NIBBLER_TEST_CASE(theMemoryCardNeedsAServerWithTheDryRun)
{
    Fixture f({}, "0.4.2");
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    showModelSection(page);
    MainThread::drain();
    NIBBLER_COMPARE(page.memoryVerdict(), std::string("The memory figures need server 0.4.3 or newer"));
    NIBBLER_VERIFY(page.memoryBar(0) == nullptr);
    // No plan: no line under any row on what it takes.
    for (const SettingsField field : { SettingsField::Ctx, SettingsField::Slots, SettingsField::KvGib,
                                       SettingsField::Snapshots, SettingsField::TablesGpu, SettingsField::Images }) {
        NIBBLER_DATA_ROW(std::to_string(static_cast<int>(field)));
        NIBBLER_COMPARE(page.memoryCost(field), std::string());
    }
    NIBBLER_VERIFY(!page.memoryStripShown());
    // The form works as ever.
    setSlots(page, 2);
    NIBBLER_VERIFY(page.save());
    NIBBLER_COMPARE(f.saved().slots, 2);
}

// ---------------------------------------------------------------------
// The W4 side file's part
// ---------------------------------------------------------------------

namespace {

const std::string kSideFileBody(64, 'w');

// models.json with the side file among its files, as the server's lists
// it; the controller looks again.
void listSideFile(Fixture& f)
{
    const std::string& body = kSideFileBody;
    writeFile(f.root + "/models.json",
              R"({"format": 1, "files": [{"dir": "w4", "name": "dense-nvfp4.safetensors", "size": )"
                  + std::to_string(body.size()) + R"(, "sha256": ")" + Sha256::hex(body.data(), body.size())
                  + R"(", "source": {"repo": "example/w4", "commit": "0123456789abcdef", "path": "w4.safetensors"}}]})");
    f.controller->reinspect();
    MainThread::drain();
}

void putSideFile(Fixture& f, const std::string& body)
{
    writeFile(f.root + "/models/w4/dense-nvfp4.safetensors", body);
    f.controller->reinspect();
    MainThread::drain();
}

const std::vector<SettingsField>& needingSideFile()
{
    static const std::vector<SettingsField> fields = { SettingsField::PromptK8, SettingsField::PromptK8Min };
    return fields;
}

bool contains(const std::string& text, const std::string& part)
{
    return text.find(part) != std::string::npos;
}

// Whether a label under `root` says `text`.
bool says(const Widget* root, const std::string& text)
{
    for (const Widget* child : root->children()) {
        if (const auto* label = dynamic_cast<const Label*>(child); label && label->text() == text)
            return true;
        if (says(child, text))
            return true;
    }
    return false;
}

// A click on a card's header, as the window delivers it.
void click(ExpanderHeader* header)
{
    MouseEvent e;
    e.pos = Point(header->width() / 2, header->height() / 2);
    e.button = MouseButton::Left;
    e.buttons = static_cast<int>(MouseButton::Left);
    header->dispatchMousePress(e);
    e.buttons = 0;
    header->dispatchMouseRelease(e);
}

} // namespace

// The W4 side file is the Configuration card's last part, as the Network
// part is Home's Server card's: a header with its name and a line, closed
// at first and then the card's bottom; a click shows the side file's rows
// -- its switch, its state, the W4 file -- and the prompt options that
// need it, another hides them. showW4File(), where "Show the W4 file" and
// Home's "Open the W4 settings" lead, opens it and the card it is in and
// brings its header to the top of the rows.
NIBBLER_TEST_CASE(theW4SideFileIsAPartOfTheConfigurationCard)
{
    Fixture f;
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    MainThread::drain();
    // Listed, not there: the state says so, with the way to the setup.
    listSideFile(f);
    showModelSection(page);
    ExpanderHeader* head = page.w4Header();
    Widget* configuration = page.card("Configuration");
    NIBBLER_VERIFY(head != nullptr && configuration != nullptr);
    if (!head || !configuration)
        return;
    auto* cardHead = dynamic_cast<ExpanderHeader*>(configuration->children().front());
    NIBBLER_VERIFY(cardHead != nullptr);
    if (!cardHead)
        return;
    // A part of the card, in its header's body, after the 64 GB part.
    NIBBLER_VERIFY(head->parentWidget() == configuration);
    NIBBLER_VERIFY(head->owner() == cardHead);
    NIBBLER_VERIFY(configuration->children().back() == page.row(SettingsField::PromptK8Min));
    NIBBLER_VERIFY(says(head, "W4 side file"));
    NIBBLER_VERIFY(says(head, "The 4-bit side file and the prompt options that need it"));
    // Closed: the card's last part, rounded at the bottom, its rows hidden.
    const std::vector<SettingsField> rows = { SettingsField::W4, SettingsField::W4File, SettingsField::PromptK8,
                                              SettingsField::PromptK8Min };
    NIBBLER_VERIFY(!head->isOpen());
    NIBBLER_VERIFY(shown(head));
    NIBBLER_COMPARE(head->corners(), static_cast<int>(RoundBottom));
    for (const SettingsField field : rows) {
        NIBBLER_DATA_ROW("closed " + std::to_string(static_cast<int>(field)));
        NIBBLER_VERIFY(page.row(field)->owner() == head);
        NIBBLER_VERIFY(!shown(page.row(field)));
    }
    NIBBLER_VERIFY(!page.sideFileSetupShown());

    // A click opens it: every row shown, the last one now the card's bottom.
    click(head);
    NIBBLER_VERIFY(head->isOpen());
    NIBBLER_COMPARE(head->corners(), 0);
    for (const SettingsField field : rows) {
        NIBBLER_DATA_ROW("open " + std::to_string(static_cast<int>(field)));
        NIBBLER_VERIFY(shown(page.row(field)));
    }
    NIBBLER_COMPARE(page.row(SettingsField::PromptK8Min)->corners(), static_cast<int>(RoundBottom));
    NIBBLER_VERIFY(contains(page.sideFileState(), "Side file not downloaded"));
    NIBBLER_VERIFY(page.sideFileSetupShown());
    // Greyed while the file is not there, saying why.
    for (const SettingsField field : needingSideFile()) {
        NIBBLER_DATA_ROW("greyed " + std::to_string(static_cast<int>(field)));
        NIBBLER_VERIFY(!page.row(field)->isEnabled());
        NIBBLER_VERIFY(contains(page.rowMessage(field), "No effect until the 4-bit side file is downloaded"));
    }
    // Another click closes it again.
    click(head);
    NIBBLER_VERIFY(!head->isOpen());
    NIBBLER_COMPARE(head->corners(), static_cast<int>(RoundBottom));
    for (const SettingsField field : rows) {
        NIBBLER_DATA_ROW("closed again " + std::to_string(static_cast<int>(field)));
        NIBBLER_VERIFY(!shown(page.row(field)));
    }

    // The card closed and the page at its top: showW4File() opens both and
    // brings the part's header to the top of the rows, the W4 file's row
    // in sight under it.
    cardHead->setOpen(false);
    NIBBLER_VERIFY(!shown(head));
    page.activateLayout();
    ScrollArea* scroll = page.scrollArea();
    NIBBLER_COMPARE(scroll->scrollPosition(), 0);
    page.showW4File();
    NIBBLER_VERIFY(cardHead->isOpen());
    NIBBLER_VERIFY(head->isOpen());
    for (const SettingsField field : rows) {
        NIBBLER_DATA_ROW("shown " + std::to_string(static_cast<int>(field)));
        NIBBLER_VERIFY(shown(page.row(field)));
    }
    NIBBLER_VERIFY(scroll->scrollPosition() > 0);
    NIBBLER_COMPARE(head->mapTo(scroll, Point(0, 0)).y, 0);
    CardPart* file = page.row(SettingsField::W4File);
    NIBBLER_VERIFY(file->mapTo(scroll, Point(0, file->height())).y <= scroll->height());
}

// The options that act on the 8-bit prompt path, which needs the side
// file: off -- their switches as saved, greyed -- and saying why while the
// file is not there (or not the size it should be) and while the switch
// turns it off; on with the file there and the switch on. Their values
// stay through it all, saved as they were.
NIBBLER_TEST_CASE(theOptionsThatNeedTheSideFileAreOffWithoutIt)
{
    Fixture f(kSaved);
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    MainThread::drain();
    page.showW4File();
    // No side file in models.json: nothing to say, everything on.
    for (const SettingsField field : needingSideFile()) {
        NIBBLER_DATA_ROW("unlisted " + std::to_string(static_cast<int>(field)));
        NIBBLER_VERIFY(page.row(field)->isEnabled());
    }

    // Listed, not there.
    listSideFile(f);
    NIBBLER_VERIFY(f.controller->installation().hasSideFile());
    const auto checkOff = [&](const std::string& why, const char* label) {
        for (const SettingsField field : needingSideFile()) {
            NIBBLER_DATA_ROW(std::string(label) + " " + std::to_string(static_cast<int>(field)));
            NIBBLER_VERIFY(!page.row(field)->isEnabled());
            NIBBLER_VERIFY(contains(page.rowMessage(field), why));
            // Its value as saved, shown greyed.
            NIBBLER_VERIFY(page.toggleSwitch(field)->isOn());
        }
        // Those that act without it, untouched.
        NIBBLER_VERIFY(page.row(SettingsField::Kv8)->isEnabled());
        NIBBLER_VERIFY(page.row(SettingsField::QsaKey16)->isEnabled());
    };
    checkOff("No effect until the 4-bit side file is downloaded", "missing");
    NIBBLER_VERIFY(contains(page.sideFileState(), "Side file not downloaded"));
    NIBBLER_VERIFY(contains(page.sideFileState(), "13-20 %"));
    NIBBLER_VERIFY(page.sideFileSetupShown());
    // The switch itself stays on: it is what is wanted.
    NIBBLER_VERIFY(page.row(SettingsField::W4)->isEnabled());
    NIBBLER_VERIFY(page.toggleSwitch(SettingsField::W4)->isOn());

    // There, but not the size it should be: not there as far as the
    // server's check goes.
    putSideFile(f, std::string(10, 'x'));
    checkOff("No effect until the 4-bit side file is downloaded", "wrong size");

    // There: on.
    putSideFile(f, kSideFileBody);
    for (const SettingsField field : needingSideFile()) {
        NIBBLER_DATA_ROW("present " + std::to_string(static_cast<int>(field)));
        NIBBLER_VERIFY(page.row(field)->isEnabled());
        NIBBLER_COMPARE(page.rowMessage(field), std::string());
        NIBBLER_VERIFY(page.toggleSwitch(field)->isOn());
    }
    NIBBLER_VERIFY(contains(page.sideFileState(), "In place"));
    NIBBLER_VERIFY(!page.sideFileSetupShown());
    NIBBLER_VERIFY(!page.sideFileOffShown());

    // Turned off: off again, saying so, and the Performance card says it
    // too, in its header.
    page.toggleSwitch(SettingsField::W4)->setOn(false);
    checkOff("No effect while the 4-bit side file is off", "off");
    NIBBLER_VERIFY(contains(page.sideFileState(), "Side file off"));
    NIBBLER_VERIFY(contains(page.sideFileState(), "13-20 %"));
    NIBBLER_VERIFY(page.sideFileOffShown());
    NIBBLER_COMPARE(page.performanceStatus(), DisplayText::sideFileOffTitle());
    // Saved: w4 off, the options' values as they were.
    NIBBLER_VERIFY(page.save());
    NIBBLER_VERIFY(!f.saved().w4);
    NIBBLER_VERIFY(contains(readFile(f.settingsFile()), "\"w4\": false"));
    for (const char* key : { "\"promptK8Min\": 0", "\"promptK8\": \"on\"" }) {
        NIBBLER_DATA_ROW(key);
        NIBBLER_VERIFY(contains(readFile(f.settingsFile()), key));
    }
    checkOff("No effect while the 4-bit side file is off", "off, saved");

    // On again: every option back as it was.
    page.toggleSwitch(SettingsField::W4)->setOn(true);
    NIBBLER_VERIFY(page.save());
    NIBBLER_VERIFY(f.saved().w4);
    NIBBLER_VERIFY(!contains(readFile(f.settingsFile()), "\"w4\""));
    const ServerSettings saved = f.saved();
    NIBBLER_COMPARE(saved.promptK8, std::string("on"));
    NIBBLER_VERIFY(saved.promptK8Min == std::optional<int>(0));
    for (const SettingsField field : needingSideFile()) {
        NIBBLER_DATA_ROW("on again " + std::to_string(static_cast<int>(field)));
        NIBBLER_VERIFY(page.row(field)->isEnabled());
        NIBBLER_VERIFY(page.toggleSwitch(field)->isOn());
    }
    NIBBLER_VERIFY(!page.sideFileOffShown());
    NIBBLER_COMPARE(page.performanceStatus(), std::string());
}

// A W4 file of the user's own that is there counts as the side file: the
// options act with it, the models folder's missing.
NIBBLER_TEST_CASE(aW4FileOfOnesOwnIsTheSideFile)
{
    Fixture f;
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    MainThread::drain();
    listSideFile(f);
    NIBBLER_VERIFY(!page.row(SettingsField::PromptK8Min)->isEnabled());
    const std::string own = f.dir.path() + "/elsewhere/dense-nvfp4.safetensors";
    writeFile(own, kSideFileBody);
    typeInto(page, SettingsField::W4File, Paths::toNative(own));
    NIBBLER_VERIFY(page.row(SettingsField::PromptK8Min)->isEnabled());
    NIBBLER_COMPARE(page.rowMessage(SettingsField::PromptK8Min), std::string());
    NIBBLER_VERIFY(contains(page.sideFileState(), "In place"));
    // A path to nothing does not.
    typeInto(page, SettingsField::W4File, Paths::toNative(f.dir.path() + "/nothing.safetensors"));
    NIBBLER_VERIFY(!page.row(SettingsField::PromptK8Min)->isEnabled());
}

namespace {

// A path with forward slashes, as JSON takes it without escapes.
std::string forward(std::string path)
{
    for (char& c : path)
        if (c == '\\')
            c = '/';
    return path;
}

void collectButtons(Widget* widget, std::vector<PushButton*>& found)
{
    for (Widget* child : widget->children()) {
        if (auto* button = dynamic_cast<PushButton*>(child))
            found.push_back(button);
        collectButtons(child, found);
    }
}

std::vector<PushButton*> buttonsIn(Widget* root)
{
    std::vector<PushButton*> found;
    if (root)
        collectButtons(root, found);
    return found;
}

} // namespace

// Browse picks a folder: the side file in it -- by its name, else the one
// .safetensors of its size -- becomes the W4 file, its full path; a folder
// of a checkpoint's shards gives none, and the row says why, the field as
// it was. Browse opens in the W4 file's folder, else the models folder's
// w4, else the models folder.
NIBBLER_TEST_CASE(browsingPicksAFolderAndTakesTheSideFileInIt)
{
    Fixture f;
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    MainThread::drain();
    listSideFile(f);
    page.showW4File();
    NIBBLER_VERIFY(shown(page.row(SettingsField::W4File)));
    // Nothing chosen, no models\w4 yet: the models folder.
    NIBBLER_COMPARE(Paths::toNative(page.w4StartFolder()), Paths::toNative(f.root + "/models"));

    // Its own name.
    const std::string named = f.dir.path() + "/named";
    writeFile(named + "/dense-nvfp4.safetensors", kSideFileBody);
    writeFile(named + "/readme.txt", "x");
    page.useW4Folder(named);
    NIBBLER_COMPARE(Paths::toNative(page.form().w4File), Paths::toNative(named + "/dense-nvfp4.safetensors"));
    NIBBLER_COMPARE(page.textField(SettingsField::W4File)->text(), page.form().w4File);
    NIBBLER_COMPARE(page.rowMessage(SettingsField::W4File), std::string());
    NIBBLER_VERIFY(page.row(SettingsField::PromptK8Min)->isEnabled());
    NIBBLER_VERIFY(contains(page.sideFileState(), "In place at the W4 file's path"));
    // Browse opens where it is now.
    NIBBLER_COMPARE(Paths::toNative(page.w4StartFolder()), Paths::toNative(named));

    // Another name, the side file's size.
    const std::string sized = f.dir.path() + "/sized";
    writeFile(sized + "/w4-copy.safetensors", kSideFileBody);
    writeFile(sized + "/other.safetensors", std::string(65, 'o'));
    page.useW4Folder(sized);
    const std::string sizedFile = Paths::toNative(sized + "/w4-copy.safetensors");
    NIBBLER_COMPARE(Paths::toNative(page.form().w4File), sizedFile);
    NIBBLER_COMPARE(page.rowMessage(SettingsField::W4File), std::string());

    // The checkpoint's folder: no side file, the field as it was.
    const std::string checkpoint = f.dir.path() + "/nvidia-Qwen4-35B-NVFP4";
    for (int i = 1; i <= 4; ++i)
        writeFile(checkpoint + "/model-0000" + std::to_string(i) + "-of-00004.safetensors", std::string(100 + i, 's'));
    page.useW4Folder(checkpoint);
    NIBBLER_COMPARE(Paths::toNative(page.form().w4File), sizedFile);
    NIBBLER_COMPARE(page.rowMessage(SettingsField::W4File),
                    "No W4 side file in this folder: it is dense-nvfp4.safetensors (" + DisplayText::bytes(64)
                        + "). The checkpoint's model-*.safetensors files are not a side file.");
    // The options still act: the W4 file is what it was.
    NIBBLER_VERIFY(page.row(SettingsField::PromptK8Min)->isEnabled());
    // Gone with the next edit.
    typeInto(page, SettingsField::W4File, sizedFile);
    NIBBLER_COMPARE(page.rowMessage(SettingsField::W4File), std::string());

    // Two of the size: the one named as the side file is.
    const std::string two = f.dir.path() + "/two";
    writeFile(two + "/a.safetensors", kSideFileBody);
    writeFile(two + "/dense-nvfp4.safetensors", kSideFileBody);
    page.useW4Folder(two);
    NIBBLER_COMPARE(Paths::toNative(page.form().w4File), Paths::toNative(two + "/dense-nvfp4.safetensors"));
    // Neither named so: which one is not guessed.
    const std::string neither = f.dir.path() + "/neither";
    writeFile(neither + "/a.safetensors", kSideFileBody);
    writeFile(neither + "/b.safetensors", kSideFileBody);
    page.useW4Folder(neither);
    NIBBLER_COMPARE(Paths::toNative(page.form().w4File), Paths::toNative(two + "/dense-nvfp4.safetensors"));
    NIBBLER_COMPARE(page.rowMessage(SettingsField::W4File),
                    std::string("More than one file in this folder has the W4 side file's size (a.safetensors, "
                                "b.safetensors): enter the full path of the one to use."));

    // Saved as the file's path.
    NIBBLER_VERIFY(page.saveButton()->isEnabled());
    NIBBLER_VERIFY(page.save());
    NIBBLER_COMPARE(Paths::toNative(f.saved().w4File), Paths::toNative(two + "/dense-nvfp4.safetensors"));
    NIBBLER_COMPARE(page.rowMessage(SettingsField::W4File), std::string());

    // A folder typed: taken, and saved as the side file in it.
    typeInto(page, SettingsField::W4File, Paths::toNative(named));
    NIBBLER_COMPARE(page.rowMessage(SettingsField::W4File), std::string());
    NIBBLER_VERIFY(page.row(SettingsField::PromptK8Min)->isEnabled());
    NIBBLER_VERIFY(page.save());
    NIBBLER_COMPARE(Paths::toNative(f.saved().w4File), Paths::toNative(named + "/dense-nvfp4.safetensors"));
    NIBBLER_COMPARE(Paths::toNative(page.textField(SettingsField::W4File)->text()),
                    Paths::toNative(named + "/dense-nvfp4.safetensors"));

    // Empty again, the models folder's w4 there: Browse opens in it.
    typeInto(page, SettingsField::W4File, "");
    putSideFile(f, kSideFileBody);
    NIBBLER_COMPARE(Paths::toNative(page.w4StartFolder()), Paths::toNative(f.root + "/models/w4"));
}

// settings.json naming a checkpoint's shard as the W4 file, as a file
// dialog let it be picked: the row says it is not the side file, the
// options that need it are off and name it, the Performance card warns as
// it does with the side file off, Save waits -- and Home's controller
// knows. A folder with the side file puts it right.
NIBBLER_TEST_CASE(aCheckpointShardAsTheW4FileIsAWrongW4File)
{
    Fixture f(kSaved);
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    MainThread::drain();
    const std::string shard = forward(f.dir.path()) + "/nvidia-Qwen4-35B-NVFP4/model-00001-of-00004.safetensors";
    writeFile(shard, std::string(100, 's'));
    std::string settings = kSaved;
    settings.replace(settings.find('{'), 1, "{\n  \"w4File\": \"" + shard + "\",");
    writeFile(f.settingsFile(), settings);
    listSideFile(f);
    page.showW4File();
    NIBBLER_COMPARE(Paths::toNative(page.form().w4File), Paths::toNative(shard));

    const std::string problem = "This is not the W4 side file: it has 100 bytes; dense-nvfp4.safetensors has "
                                + std::to_string(kSideFileBody.size()) + ". Checkpoint files don't work here.";
    NIBBLER_COMPARE(page.rowMessage(SettingsField::W4File), problem);
    NIBBLER_VERIFY(page.textField(SettingsField::W4File)->isInvalid());
    for (const SettingsField field : needingSideFile()) {
        NIBBLER_DATA_ROW("wrong " + std::to_string(static_cast<int>(field)));
        NIBBLER_VERIFY(!page.row(field)->isEnabled());
        NIBBLER_COMPARE(page.rowMessage(field), std::string("No effect while the W4 file is not the 4-bit side file "
                                                            "(model-00001-of-00004.safetensors): the 8-bit prompt "
                                                            "path needs the side file."));
        NIBBLER_VERIFY(page.toggleSwitch(field)->isOn());
    }
    NIBBLER_VERIFY(contains(page.sideFileState(),
                            "Wrong W4 file: model-00001-of-00004.safetensors is not the side file"));
    NIBBLER_VERIFY(contains(page.sideFileState(), "13-20 %"));
    NIBBLER_VERIFY(!page.sideFileSetupShown());
    NIBBLER_VERIFY(page.w4FileWrongShown());
    NIBBLER_VERIFY(!page.sideFileOffShown());
    NIBBLER_COMPARE(page.performanceStatus(), DisplayText::w4FileWrongTitle());
    NIBBLER_VERIFY(DisplayText::w4FileWrongDetail().find("13-20 %") != std::string::npos);
    // "Show the W4 file" asks for the section.
    int asked = 0;
    ScopedConnection connection = page.w4FileRequested.connect([&asked] { ++asked; });
    for (PushButton* button : buttonsIn(page.card("Performance")))
        if (button->text() == "Show the W4 file")
            button->clicked.emit();
    NIBBLER_COMPARE(asked, 1);
    // The controller knows too: Home's note.
    NIBBLER_VERIFY(f.controller->installation().w4FileWrong());
    NIBBLER_COMPARE(f.controller->installation().w4FileProblem, problem);

    // The models folder's side file there changes nothing: the server is
    // told to read the W4 file.
    putSideFile(f, kSideFileBody);
    NIBBLER_VERIFY(!page.row(SettingsField::PromptK8Min)->isEnabled());
    NIBBLER_VERIFY(page.w4FileWrongShown());

    // Save waits, as for any field with a problem.
    page.toggleSwitch(SettingsField::Kv8)->setOn(false);
    NIBBLER_VERIFY(!page.saveButton()->isEnabled());
    NIBBLER_VERIFY(!page.save());
    NIBBLER_VERIFY(f.saved().kv8);

    // Turned off, the side file's off note instead.
    page.toggleSwitch(SettingsField::W4)->setOn(false);
    NIBBLER_VERIFY(!page.w4FileWrongShown());
    NIBBLER_VERIFY(page.sideFileOffShown());
    page.toggleSwitch(SettingsField::W4)->setOn(true);

    // The models folder's w4 picked: put right.
    page.useW4Folder(f.root + "/models/w4");
    NIBBLER_COMPARE(Paths::toNative(page.form().w4File), Paths::toNative(f.root + "/models/w4/dense-nvfp4.safetensors"));
    NIBBLER_COMPARE(page.rowMessage(SettingsField::W4File), std::string());
    NIBBLER_VERIFY(page.row(SettingsField::PromptK8Min)->isEnabled());
    NIBBLER_VERIFY(!page.w4FileWrongShown());
    NIBBLER_COMPARE(page.performanceStatus(), std::string());
    NIBBLER_VERIFY(page.saveButton()->isEnabled());
    NIBBLER_VERIFY(page.save());
    NIBBLER_VERIFY(!f.saved().kv8);
    NIBBLER_VERIFY(!f.controller->installation().w4FileWrong());
}

// A server with the newer defaults: the four switches on where
// settings.json leaves them out, off saved as false and on as the key's
// leaving; the tables in the share take the wide rounds and the index copy
// off with them.
NIBBLER_TEST_CASE(aServerWithTheNewerDefaultsShowsThemOn)
{
    Fixture f({}, "newdefaults");
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    NIBBLER_VERIFY(waitFor([&] { return page.form().newDefaults; }));
    NIBBLER_VERIFY(f.controller->serverHasNewDefaults());
    for (const SettingsField field : { SettingsField::Kv8, SettingsField::CopyWide, SettingsField::SnapStride,
                                       SettingsField::QsaKey16 }) {
        NIBBLER_DATA_ROW(std::to_string(static_cast<int>(field)));
        NIBBLER_VERIFY(page.toggleSwitch(field)->isOn());
        NIBBLER_VERIFY(page.form().isDefault(field));
        NIBBLER_VERIFY(page.row(field)->isEnabled());
    }
    NIBBLER_COMPARE(page.presetBox()->currentText(), std::string("Default"));
    NIBBLER_VERIFY(!page.resetAllButton()->isEnabled());

    // Off: saved as false.
    page.toggleSwitch(SettingsField::Kv8)->setOn(false);
    NIBBLER_VERIFY(!page.form().isDefault(SettingsField::Kv8));
    NIBBLER_VERIFY(page.save());
    NIBBLER_VERIFY(contains(readFile(f.settingsFile()), "\"kv8\": false"));
    NIBBLER_VERIFY(!f.controller->installation().settings.kv8);
    // On: the key leaves.
    page.toggleSwitch(SettingsField::Kv8)->setOn(true);
    NIBBLER_VERIFY(page.save());
    NIBBLER_VERIFY(!contains(readFile(f.settingsFile()), "kv8"));
    NIBBLER_VERIFY(f.controller->installation().settings.kv8);

    // The tables in the share: the wide rounds and the index copy go off
    // with them, their default there; nothing written for them.
    page.toggleSwitch(SettingsField::TablesGpu)->setOn(true);
    NIBBLER_VERIFY(!page.toggleSwitch(SettingsField::CopyWide)->isOn());
    NIBBLER_VERIFY(!page.toggleSwitch(SettingsField::QsaKey16)->isOn());
    NIBBLER_VERIFY(page.form().isDefault(SettingsField::CopyWide));
    NIBBLER_VERIFY(page.save());
    NIBBLER_VERIFY(contains(readFile(f.settingsFile()), "\"tablesGpu\": true"));
    NIBBLER_VERIFY(!contains(readFile(f.settingsFile()), "copyWide"));
    NIBBLER_VERIFY(!contains(readFile(f.settingsFile()), "qsaKey16"));
    NIBBLER_VERIFY(!f.controller->installation().settings.copyWide);
    // Turned on there: written.
    page.toggleSwitch(SettingsField::CopyWide)->setOn(true);
    NIBBLER_VERIFY(page.save());
    NIBBLER_VERIFY(contains(readFile(f.settingsFile()), "\"copyWide\": 128"));
    // Out of the share: on is the default again, and the key goes.
    page.toggleSwitch(SettingsField::TablesGpu)->setOn(false);
    NIBBLER_VERIFY(page.toggleSwitch(SettingsField::CopyWide)->isOn());
    NIBBLER_VERIFY(page.toggleSwitch(SettingsField::QsaKey16)->isOn());
    NIBBLER_VERIFY(page.save());
    NIBBLER_VERIFY(!contains(readFile(f.settingsFile()), "copyWide"));
    NIBBLER_VERIFY(!contains(readFile(f.settingsFile()), "tablesGpu"));
}

// ---------------------------------------------------------------------
// The kernel forms of 2026-12-21, retired 2026-12-23
// ---------------------------------------------------------------------

namespace {

// How many times `flag` is in `args`.
std::ptrdiff_t countOf(const std::vector<std::string>& args, const char* flag)
{
    return std::count(args.begin(), args.end(), std::string(flag));
}

// The Performance card opened, as the user opens it.
void openPerformance(SettingsPage& page)
{
    auto* head = dynamic_cast<ExpanderHeader*>(page.card("Performance")->children().front());
    NIBBLER_VERIFY(head != nullptr);
    if (head)
        head->setOpen(true);
}

// Ultra mode's row, which opens and closes its parts'.
ExpanderHeader* ultraHeader(SettingsPage& page)
{
    return dynamic_cast<ExpanderHeader*>(page.row(SettingsField::Ultra));
}

// A click with the left button on `widget`, at `pos` in it.
void clickAt(Widget* widget, const Point& pos)
{
    MouseEvent click;
    click.pos = pos;
    click.button = MouseButton::Left;
    click.buttons = static_cast<int>(MouseButton::Left);
    widget->dispatchMousePress(click);
    click.pos = pos;
    click.buttons = 0;
    widget->dispatchMouseRelease(click);
}

// What the server would be started with now.
std::vector<std::string> startArguments(const Fixture& f)
{
    return ServerCommand::arguments(f.controller->layout(), f.controller->installation().settings,
                                    f.controller->serverOptions());
}

} // namespace

// The new kernels need no way back: their switches are gone. An older
// App's keys for them (and the scale codes') show nowhere, change nothing,
// are dropped by the next save without a word, and are never passed, even
// to a server that takes them.
NIBBLER_TEST_CASE(theRetiredKernelKeysAreDroppedAndNeverPassed)
{
    Fixture f(R"({"k8Tma": false, "qfuse": false, "pickParts": false, "sc5": false, "mine": "kept"})", "corpus");
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    NIBBLER_VERIFY(waitFor([&] { return page.form().newDefaults; }));
    MainThread::drain();
    showModelSection(page);
    openPerformance(page);
    const char* const flags[] = { "--no-k8-tma", "--no-qfuse", "--no-pick-parts", "--no-sc5" };
    for (const char* flag : flags) {
        NIBBLER_DATA_ROW(std::string("taken ") + flag);
        NIBBLER_VERIFY(f.controller->serverOptions().supports(flag));
        NIBBLER_COMPARE(countOf(startArguments(f), flag), std::ptrdiff_t(0));
    }
    // Nothing on the page differs from its defaults.
    NIBBLER_COMPARE(page.presetBox()->currentText(), std::string("Default"));
    NIBBLER_VERIFY(!page.resetAllButton()->isEnabled());
    NIBBLER_VERIFY(!page.saveButton()->isEnabled());

    // A save of another setting drops them.
    page.toggleSwitch(SettingsField::Kv8)->setOn(false);
    NIBBLER_VERIFY(page.save());
    const std::string file = readFile(f.settingsFile());
    for (const char* key : { "k8Tma", "qfuse", "pickParts", "sc5" }) {
        NIBBLER_DATA_ROW(std::string("dropped ") + key);
        NIBBLER_VERIFY(!contains(file, key));
    }
    for (const char* key : { "\"kv8\": false", "\"mine\": \"kept\"" }) {
        NIBBLER_DATA_ROW(key);
        NIBBLER_VERIFY(contains(file, key));
    }
    const std::vector<std::string> args = startArguments(f);
    for (const char* flag : flags) {
        NIBBLER_DATA_ROW(std::string("not passed ") + flag);
        NIBBLER_COMPARE(countOf(args, flag), std::ptrdiff_t(0));
    }
    NIBBLER_COMPARE(countOf(args, "--no-kv8"), std::ptrdiff_t(1));
}

// ---------------------------------------------------------------------
// Ultra mode and its parts
// ---------------------------------------------------------------------

namespace {

// A part of Ultra mode's: its row, its key in settings.json, what is
// written there when it is off, and its way off on the command line.
struct UltraPartRow {
    SettingsField field;
    const char* key;
    const char* written;
    const char* flag;
    const char* value;
};

const UltraPartRow kUltraPartRows[] = {
    { SettingsField::UltraAccept, "\"ultraAccept\"", "\"ultraAccept\": \"0\"", "--ultra-accept", "0" },
    { SettingsField::UltraAcceptSampled, "\"ultraAcceptSampled\"", "\"ultraAcceptSampled\": \"0\"",
      "--ultra-accept-sampled", "0" },
    { SettingsField::Gdn16, "\"gdn16\"", "\"gdn16\": false", "--no-gdn16", nullptr },
};

// Whether `flag` is in `args`, followed by `value` when there is one.
bool passed(const std::vector<std::string>& args, const char* flag, const char* value)
{
    const auto at = std::find(args.begin(), args.end(), std::string(flag));
    if (at == args.end())
        return false;
    return !value || (at + 1 != args.end() && *(at + 1) == value);
}

} // namespace

// Ultra mode is a switch in the Performance card, off by default; its row
// opens and closes its parts' (ultraModesRowOpensAndClosesItsParts), each
// on there and greyed while it is off. A part off is saved
// as the start scripts read it and passed as its way off after --ultra; on
// takes its key out again. Ultra off passes none of them. Reset to
// defaults turns Ultra off and its parts on and takes the keys out. No
// preset touches them.
NIBBLER_TEST_CASE(ultraModeIsASwitchOffByDefault)
{
    Fixture f(R"({"mine": "kept"})", "ultra");
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    NIBBLER_VERIFY(waitFor([&] { return page.form().newDefaults; }));
    MainThread::drain();
    showModelSection(page);
    openPerformance(page);
    NIBBLER_VERIFY(shown(page.row(SettingsField::Ultra)));
    NIBBLER_VERIFY(page.row(SettingsField::Ultra)->isEnabled());
    NIBBLER_COMPARE(page.rowMessage(SettingsField::Ultra), std::string());
    NIBBLER_VERIFY(!page.toggleSwitch(SettingsField::Ultra)->isOn());
    NIBBLER_VERIFY(page.form().isDefault(SettingsField::Ultra));
    for (const UltraPartRow& part : kUltraPartRows) {
        NIBBLER_DATA_ROW(std::string("off ") + part.key);
        NIBBLER_VERIFY(page.toggleSwitch(part.field) != nullptr);
        NIBBLER_VERIFY(page.textField(part.field) == nullptr);
        NIBBLER_VERIFY(!shown(page.row(part.field)));
        NIBBLER_VERIFY(page.toggleSwitch(part.field)->isOn());
        NIBBLER_VERIFY(page.form().isDefault(part.field));
    }
    NIBBLER_COMPARE(page.presetBox()->currentText(), std::string("Default"));
    NIBBLER_VERIFY(!page.resetAllButton()->isEnabled());

    // Ultra on: its parts act, each on, at its default; only --ultra passed.
    NIBBLER_VERIFY(ultraHeader(page) != nullptr);
    ultraHeader(page)->setOpen(true);
    page.toggleSwitch(SettingsField::Ultra)->setOn(true);
    NIBBLER_VERIFY(page.form().ultra);
    NIBBLER_VERIFY(!page.form().isDefault(SettingsField::Ultra));
    for (const UltraPartRow& part : kUltraPartRows) {
        NIBBLER_DATA_ROW(std::string("on ") + part.key);
        NIBBLER_VERIFY(shown(page.row(part.field)));
        NIBBLER_VERIFY(page.row(part.field)->isEnabled());
        NIBBLER_COMPARE(page.rowMessage(part.field), std::string());
        NIBBLER_VERIFY(page.toggleSwitch(part.field)->isOn());
        NIBBLER_VERIFY(page.form().isDefault(part.field));
    }
    // Not a preset's switch: the box still says Default.
    NIBBLER_COMPARE(page.presetBox()->currentText(), std::string("Default"));
    NIBBLER_VERIFY(page.resetAllButton()->isEnabled());
    NIBBLER_VERIFY(page.saveButton()->isEnabled());
    NIBBLER_VERIFY(page.save());
    {
        const std::string file = readFile(f.settingsFile());
        NIBBLER_VERIFY(contains(file, "\"ultra\": true"));
        NIBBLER_VERIFY(contains(file, "\"mine\": \"kept\""));
        const std::vector<std::string> args = startArguments(f);
        NIBBLER_COMPARE(countOf(args, "--ultra"), std::ptrdiff_t(1));
        for (const UltraPartRow& part : kUltraPartRows) {
            NIBBLER_DATA_ROW(std::string("all on ") + part.key);
            NIBBLER_VERIFY(!contains(file, part.key));
            NIBBLER_COMPARE(countOf(args, part.flag), std::ptrdiff_t(0));
        }
    }

    // Each part off on its own: its key written, its way off passed, the
    // others' not; on again, its key out.
    for (const UltraPartRow& part : kUltraPartRows) {
        NIBBLER_DATA_ROW(std::string("one off ") + part.key);
        page.toggleSwitch(part.field)->setOn(false);
        NIBBLER_VERIFY(!page.form().isDefault(part.field));
        NIBBLER_VERIFY(page.save());
        const std::string file = readFile(f.settingsFile());
        NIBBLER_VERIFY(contains(file, part.written));
        const std::vector<std::string> args = startArguments(f);
        NIBBLER_VERIFY(passed(args, part.flag, part.value));
        for (const UltraPartRow& other : kUltraPartRows) {
            const bool same = &other == &part;
            NIBBLER_COMPARE(countOf(args, other.flag), std::ptrdiff_t(same ? 1 : 0));
            NIBBLER_COMPARE(contains(file, other.key), same);
        }
        page.toggleSwitch(part.field)->setOn(true);
        NIBBLER_VERIFY(page.form().isDefault(part.field));
        NIBBLER_VERIFY(page.save());
        NIBBLER_VERIFY(!contains(readFile(f.settingsFile()), part.key));
        NIBBLER_COMPARE(countOf(startArguments(f), part.flag), std::ptrdiff_t(0));
    }

    // All off: each way off once, after --ultra.
    for (const UltraPartRow& part : kUltraPartRows)
        page.toggleSwitch(part.field)->setOn(false);
    NIBBLER_VERIFY(page.save());
    {
        const ServerSettings& saved = f.controller->installation().settings;
        NIBBLER_VERIFY(saved.ultra);
        for (size_t i = 0; i < kUltraPartCount; ++i) {
            NIBBLER_DATA_ROW("saved part " + std::to_string(i));
            NIBBLER_VERIFY(!saved.ultraPart(static_cast<UltraPart>(i)));
        }
        const std::vector<std::string> args = startArguments(f);
        const auto ultraAt = std::find(args.begin(), args.end(), std::string("--ultra"));
        NIBBLER_VERIFY(ultraAt != args.end());
        for (const UltraPartRow& part : kUltraPartRows) {
            NIBBLER_DATA_ROW(std::string("all off ") + part.flag);
            NIBBLER_COMPARE(countOf(args, part.flag), std::ptrdiff_t(1));
            NIBBLER_VERIFY(passed(args, part.flag, part.value));
            NIBBLER_VERIFY(std::find(args.begin(), args.end(), std::string(part.flag)) > ultraAt);
        }
    }
    // A preset picked leaves them as they are.
    page.presetBox()->activated.emit(4);
    NIBBLER_VERIFY(page.toggleSwitch(SettingsField::Ultra)->isOn());
    for (const UltraPartRow& part : kUltraPartRows) {
        NIBBLER_DATA_ROW(std::string("preset ") + part.key);
        NIBBLER_VERIFY(!page.toggleSwitch(part.field)->isOn());
    }
    page.discardChanges();

    // Ultra off: its parts are greyed, their keys stay in the file, and
    // nothing of Ultra mode's is passed.
    page.toggleSwitch(SettingsField::Ultra)->setOn(false);
    for (const UltraPartRow& part : kUltraPartRows) {
        NIBBLER_DATA_ROW(std::string("ultra off ") + part.key);
        NIBBLER_VERIFY(shown(page.row(part.field)));
        NIBBLER_VERIFY(!page.row(part.field)->isEnabled());
        NIBBLER_COMPARE(page.rowMessage(part.field), std::string());
    }
    NIBBLER_VERIFY(page.save());
    {
        const std::string file = readFile(f.settingsFile());
        NIBBLER_VERIFY(!contains(file, "\"ultra\": true"));
        const std::vector<std::string> args = startArguments(f);
        NIBBLER_COMPARE(countOf(args, "--ultra"), std::ptrdiff_t(0));
        for (const UltraPartRow& part : kUltraPartRows) {
            NIBBLER_DATA_ROW(std::string("kept ") + part.key);
            NIBBLER_VERIFY(contains(file, part.written));
            NIBBLER_COMPARE(countOf(args, part.flag), std::ptrdiff_t(0));
        }
    }
    // On again: the parts as they were.
    page.toggleSwitch(SettingsField::Ultra)->setOn(true);
    for (const UltraPartRow& part : kUltraPartRows) {
        NIBBLER_DATA_ROW(std::string("back ") + part.key);
        NIBBLER_VERIFY(page.row(part.field)->isEnabled());
        NIBBLER_VERIFY(!page.toggleSwitch(part.field)->isOn());
    }

    // Reset to defaults: Ultra off, its parts on, the keys out.
    page.resetToDefaults();
    NIBBLER_VERIFY(!page.toggleSwitch(SettingsField::Ultra)->isOn());
    NIBBLER_VERIFY(page.form().isDefault(SettingsField::Ultra));
    for (const UltraPartRow& part : kUltraPartRows) {
        NIBBLER_DATA_ROW(std::string("reset ") + part.key);
        NIBBLER_VERIFY(!page.row(part.field)->isEnabled());
        NIBBLER_VERIFY(page.toggleSwitch(part.field)->isOn());
        NIBBLER_VERIFY(page.form().isDefault(part.field));
    }
    NIBBLER_VERIFY(page.save());
    {
        const std::string file = readFile(f.settingsFile());
        for (const char* key : { "ultra", "gdn16" }) {
            NIBBLER_DATA_ROW(std::string("reset ") + key);
            NIBBLER_VERIFY(!contains(file, key));
        }
        NIBBLER_VERIFY(contains(file, "\"mine\": \"kept\""));
        const std::vector<std::string> args = startArguments(f);
        NIBBLER_COMPARE(countOf(args, "--ultra"), std::ptrdiff_t(0));
        for (const UltraPartRow& part : kUltraPartRows) {
            NIBBLER_DATA_ROW(std::string("reset not passed ") + part.flag);
            NIBBLER_COMPARE(countOf(args, part.flag), std::ptrdiff_t(0));
        }
    }
}

// A click on Ultra mode's row opens and closes its parts', closed at
// first; a click on its switch turns it on and off either way and leaves
// them open or closed.
NIBBLER_TEST_CASE(ultraModesRowOpensAndClosesItsParts)
{
    Fixture f({}, "ultra");
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    MainThread::drain();
    showModelSection(page);
    openPerformance(page);
    page.activateLayout();
    ExpanderHeader* head = ultraHeader(page);
    ToggleSwitch* toggle = page.toggleSwitch(SettingsField::Ultra);
    NIBBLER_VERIFY(head && !head->isOpen() && head->width() > 400);
    // The switch ends where the chevron's room begins.
    const Point corner = toggle->mapTo(head, Point(toggle->width(), 0));
    NIBBLER_VERIFY(corner.x <= head->width() - ExpanderHeader::kChevronRoom && corner.x > head->width() / 2);
    const auto partsShown = [&] {
        size_t count = 0;
        for (const SettingsField field : ultraParts())
            count += shown(page.row(field)) ? 1 : 0;
        return count;
    };
    const auto clickRow = [&] { clickAt(head, Point(24, head->height() / 2)); };
    const auto clickSwitch = [&] { clickAt(toggle, Point(toggle->width() / 2, toggle->height() / 2)); };
    for (const bool open : { false, true }) {
        NIBBLER_DATA_ROW(open ? "open" : "closed");
        for (const bool on : { true, false }) {
            clickSwitch();
            NIBBLER_COMPARE(toggle->isOn(), on);
            NIBBLER_COMPARE(page.form().ultra, on);
            NIBBLER_COMPARE(head->isOpen(), open);
            NIBBLER_COMPARE(partsShown(), open ? ultraParts().size() : size_t(0));
            for (const SettingsField field : ultraParts())
                NIBBLER_COMPARE(page.row(field)->isEnabled(), on);
        }
        NIBBLER_COMPARE(head->corners(), open ? 0 : static_cast<int>(RoundBottom));
        clickRow();
        NIBBLER_COMPARE(head->isOpen(), !open);
        NIBBLER_VERIFY(!page.form().ultra);
    }
    NIBBLER_COMPARE(partsShown(), size_t(0));
    // On and off again leaves nothing to save.
    NIBBLER_VERIFY(!page.saveButton()->isEnabled());
}

// A settings.json written by hand with the keys shows them on the
// switches and keeps them through a save of another setting; the server
// is started with them. An older App's blockVerify is kept as it is, and
// not passed.
NIBBLER_TEST_CASE(aSaveKeepsUltraModeAndTheServerGetsIt)
{
    Fixture f(R"({"ultra": true, "blockVerify": true, "gdn16": false, "ultraAcceptSampled": "0", "mine": "kept"})",
              "ultra");
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    NIBBLER_VERIFY(waitFor([&] { return page.form().newDefaults; }));
    MainThread::drain();
    showModelSection(page);
    openPerformance(page);
    {
        const ServerSettings& read = f.controller->installation().settings;
        NIBBLER_VERIFY(read.ultra);
        NIBBLER_VERIFY(read.ultraPart(UltraPart::GreedyAcceptance));
        NIBBLER_VERIFY(!read.ultraPart(UltraPart::SampledAcceptance));
        NIBBLER_VERIFY(!read.ultraPart(UltraPart::State16));
    }
    NIBBLER_VERIFY(page.toggleSwitch(SettingsField::Ultra)->isOn());
    for (const UltraPartRow& part : kUltraPartRows) {
        NIBBLER_DATA_ROW(std::string("acts ") + part.key);
        NIBBLER_VERIFY(page.row(part.field)->isEnabled());
    }
    NIBBLER_VERIFY(page.toggleSwitch(SettingsField::UltraAccept)->isOn());
    NIBBLER_VERIFY(page.form().isDefault(SettingsField::UltraAccept));
    for (const SettingsField field :
         { SettingsField::Ultra, SettingsField::UltraAcceptSampled, SettingsField::Gdn16 }) {
        NIBBLER_DATA_ROW("changed " + std::to_string(static_cast<int>(field)));
        NIBBLER_VERIFY(!page.form().isDefault(field));
    }
    NIBBLER_VERIFY(!page.toggleSwitch(SettingsField::UltraAcceptSampled)->isOn());
    NIBBLER_VERIFY(!page.toggleSwitch(SettingsField::Gdn16)->isOn());
    // A change of another setting, saved.
    page.toggleSwitch(SettingsField::Kv8)->setOn(false);
    NIBBLER_VERIFY(page.save());
    const std::string file = readFile(f.settingsFile());
    for (const char* key : { "\"ultra\": true", "\"blockVerify\": true", "\"gdn16\": false",
                             "\"ultraAcceptSampled\": \"0\"", "\"kv8\": false", "\"mine\": \"kept\"" }) {
        NIBBLER_DATA_ROW(key);
        NIBBLER_VERIFY(contains(file, key));
    }
    NIBBLER_VERIFY(!contains(file, "\"ultraAccept\""));
    const ServerSettings& saved = f.controller->installation().settings;
    NIBBLER_VERIFY(saved.ultra);
    NIBBLER_VERIFY(!saved.kv8);
    const std::vector<std::string> args = startArguments(f);
    for (const char* flag : { "--ultra", "--no-gdn16", "--ultra-accept-sampled", "--no-kv8" }) {
        NIBBLER_DATA_ROW(std::string("passed ") + flag);
        NIBBLER_COMPARE(countOf(args, flag), std::ptrdiff_t(1));
    }
    NIBBLER_COMPARE(countOf(args, "--ultra-accept"), std::ptrdiff_t(0));
    NIBBLER_COMPARE(countOf(args, "--gdn16"), std::ptrdiff_t(0));
    // The server takes it, but the App no longer passes it.
    NIBBLER_VERIFY(f.controller->serverOptions().supports("--block-verify"));
    NIBBLER_COMPARE(countOf(args, "--block-verify"), std::ptrdiff_t(0));
    // A part off written by hand without Ultra mode: shown off, kept, and
    // not passed while Ultra is off.
    writeFile(f.settingsFile(), R"({"gdn16": false, "mine": "kept"})");
    f.controller->reinspect();
    MainThread::drain();
    NIBBLER_VERIFY(!page.toggleSwitch(SettingsField::Ultra)->isOn());
    NIBBLER_VERIFY(!page.row(SettingsField::Gdn16)->isEnabled());
    NIBBLER_VERIFY(!page.form().isDefault(SettingsField::Gdn16));
    NIBBLER_VERIFY(!page.toggleSwitch(SettingsField::Gdn16)->isOn());
    page.toggleSwitch(SettingsField::Kv8)->setOn(false);
    NIBBLER_VERIFY(page.save());
    for (const char* key : { "\"gdn16\": false", "\"mine\": \"kept\"" }) {
        NIBBLER_DATA_ROW(std::string("by hand ") + key);
        NIBBLER_VERIFY(contains(readFile(f.settingsFile()), key));
    }
    NIBBLER_COMPARE(countOf(startArguments(f), "--no-gdn16"), std::ptrdiff_t(0));
}

// A server without Ultra mode (the kernel forms' of 2026-12-21): the rows
// are off with the note every such row has, Ultra mode's closed, the keys
// kept on a save but not passed.
NIBBLER_TEST_CASE(aServerWithoutUltraModeTurnsItsRowsOff)
{
    Fixture f(R"({"ultra": true, "gdn16": false, "ultraAccept": "0"})", "kernelforms");
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    NIBBLER_VERIFY(waitFor([&] { return page.form().newDefaults; }));
    MainThread::drain();
    showModelSection(page);
    openPerformance(page);
    NIBBLER_VERIFY(!f.controller->serverOptions().supports("--ultra"));
    for (const SettingsField field : { SettingsField::Ultra, SettingsField::UltraAccept,
                                       SettingsField::UltraAcceptSampled, SettingsField::Gdn16 }) {
        NIBBLER_DATA_ROW(std::to_string(static_cast<int>(field)));
        NIBBLER_VERIFY(!page.row(field)->isEnabled());
        NIBBLER_COMPARE(page.rowMessage(field),
                        std::string("The server installed does not take this setting; a newer one does."));
        NIBBLER_COMPARE(shown(page.row(field)), field == SettingsField::Ultra);
    }
    page.toggleSwitch(SettingsField::Kv8)->setOn(false);
    NIBBLER_VERIFY(page.save());
    const std::string file = readFile(f.settingsFile());
    for (const char* key : { "\"ultra\": true", "\"gdn16\": false", "\"ultraAccept\": \"0\"" }) {
        NIBBLER_DATA_ROW(key);
        NIBBLER_VERIFY(contains(file, key));
    }
    const std::vector<std::string> args = startArguments(f);
    for (const char* flag : { "--ultra", "--gdn16", "--no-gdn16", "--ultra-accept", "--ultra-accept-sampled" }) {
        NIBBLER_DATA_ROW(std::string("not passed ") + flag);
        NIBBLER_COMPARE(countOf(args, flag), std::ptrdiff_t(0));
    }
    NIBBLER_COMPARE(countOf(args, "--no-kv8"), std::ptrdiff_t(1));
}

// The memory bars' plans are asked with Ultra mode and its state as the
// switches have them: the 16-bit state takes less memory a request.
NIBBLER_TEST_CASE(theMemoryPlansFollowUltraModesState)
{
    Fixture f({}, "ultra");
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    NIBBLER_VERIFY(waitFor([&] { return page.form().newDefaults; }));
    MainThread::drain();
    showModelSection(page);
    struct Asked {
        bool ultra = false;
        bool state16 = true;
    };
    auto asked = std::make_shared<std::vector<Asked>>();
    auto lock = std::make_shared<std::mutex>();
    const ServerLayout layout(f.root);
    const ServerOptions options = f.controller->serverOptions();
    page.setPlanRunner([layout, options, asked, lock](const ServerSettings& settings,
                                                      const std::vector<std::string>& extra, std::string* error,
                                                      const std::function<bool()>& cancelled) {
        {
            std::lock_guard<std::mutex> guard(*lock);
            asked->push_back({ settings.ultra, settings.ultraPart(UltraPart::State16) });
        }
        return ServerMemory::runPlan(layout, settings, options, error, cancelled, extra);
    });
    const auto askedFor = [&](bool ultra, bool state16) {
        std::lock_guard<std::mutex> guard(*lock);
        return std::any_of(asked->begin(), asked->end(),
                           [&](const Asked& a) { return a.ultra == ultra && a.state16 == state16; });
    };
    NIBBLER_VERIFY(waitWithTimers([&] { return askedFor(false, true); }));
    openPerformance(page);
    page.toggleSwitch(SettingsField::Ultra)->setOn(true);
    NIBBLER_VERIFY(waitWithTimers([&] { return askedFor(true, true); }));
    page.toggleSwitch(SettingsField::Gdn16)->setOn(false);
    NIBBLER_VERIFY(waitWithTimers([&] { return askedFor(true, false); }));
    NIBBLER_VERIFY(waitWithTimers([&] { return !page.memoryPreview().busy(); }));
}

// The copy corpus is a row of the page's, a number of MiB: typed, checked,
// saved and passed; Reset to defaults empties it and takes the key out.
NIBBLER_TEST_CASE(theCopyCorpusIsTyped)
{
    {
        Fixture f(R"({"copyCorpusMib": 64, "mine": "kept"})", "corpus");
        SettingsPage& page = *f.page;
        NIBBLER_VERIFY(f.optionsKnown());
        NIBBLER_VERIFY(waitFor([&] { return page.form().newDefaults; }));
        MainThread::drain();
        showModelSection(page);
        openPerformance(page);
        {
            const ServerSettings& read = f.controller->installation().settings;
            NIBBLER_COMPARE(read.copyCorpusMib, 64);
        }
        TextField* box = page.textField(SettingsField::CopyCorpusMib);
        NIBBLER_VERIFY(box != nullptr);
        if (!box)
            return;
        NIBBLER_VERIFY(shown(page.row(SettingsField::CopyCorpusMib)));
        NIBBLER_VERIFY(page.row(SettingsField::CopyCorpusMib)->isEnabled());
        NIBBLER_COMPARE(page.rowMessage(SettingsField::CopyCorpusMib), std::string());
        NIBBLER_COMPARE(box->text(), std::string("64"));
        NIBBLER_VERIFY(!page.form().isDefault(SettingsField::CopyCorpusMib));
        // Not a preset's: the box still names the one the switches match.
        NIBBLER_COMPARE(page.presetBox()->currentText(), std::string("Default"));

        // Too much: said, not saved.
        typeInto(page, SettingsField::CopyCorpusMib, "5000");
        NIBBLER_COMPARE(page.rowMessage(SettingsField::CopyCorpusMib),
                        std::string("Enter a whole number of MiB from 0 to 4096, or leave it empty."));
        NIBBLER_VERIFY(box->isInvalid());
        NIBBLER_VERIFY(!page.saveButton()->isEnabled());
        NIBBLER_VERIFY(!page.save());

        // Another number, with another setting: both saved, both passed.
        typeInto(page, SettingsField::CopyCorpusMib, "128");
        NIBBLER_COMPARE(page.rowMessage(SettingsField::CopyCorpusMib), std::string());
        page.toggleSwitch(SettingsField::Kv8)->setOn(false);
        NIBBLER_VERIFY(page.save());
        const std::string file = readFile(f.settingsFile());
        for (const char* key : { "\"copyCorpusMib\": 128", "\"kv8\": false", "\"mine\": \"kept\"" }) {
            NIBBLER_DATA_ROW(key);
            NIBBLER_VERIFY(contains(file, key));
        }
        const ServerSettings& saved = f.controller->installation().settings;
        NIBBLER_VERIFY(saved.copyCorpusMib == 128 && !saved.kv8);
        const std::vector<std::string> args =
            ServerCommand::arguments(f.controller->layout(), saved, f.controller->serverOptions());
        for (const char* flag : { "--copy-corpus", "--no-kv8" }) {
            NIBBLER_DATA_ROW(std::string("passed ") + flag);
            NIBBLER_COMPARE(countOf(args, flag), std::ptrdiff_t(1));
        }
        NIBBLER_VERIFY(passed(args, "--copy-corpus", "128"));

        // 0 is off, as empty: the key out.
        typeInto(page, SettingsField::CopyCorpusMib, "0");
        NIBBLER_VERIFY(page.form().isDefault(SettingsField::CopyCorpusMib));
        NIBBLER_VERIFY(page.save());
        NIBBLER_VERIFY(!contains(readFile(f.settingsFile()), "copyCorpusMib"));
        NIBBLER_COMPARE(countOf(ServerCommand::arguments(f.controller->layout(), f.controller->installation().settings,
                                                         f.controller->serverOptions()),
                                "--copy-corpus"),
                        std::ptrdiff_t(0));

        // Reset to defaults: the corpus empty, the key out, the other setting
        // too.
        typeInto(page, SettingsField::CopyCorpusMib, "64");
        NIBBLER_VERIFY(page.save());
        page.resetToDefaults();
        NIBBLER_COMPARE(box->text(), std::string());
        NIBBLER_VERIFY(page.save());
        NIBBLER_VERIFY(!contains(readFile(f.settingsFile()), "copyCorpusMib"));
        NIBBLER_VERIFY(!contains(readFile(f.settingsFile()), "kv8"));
    }
    {
        // To Ultra mode's server, from before the corpus: off, and said; the
        // file's number shown and kept.
        Fixture older(R"({"copyCorpusMib": 64})", "ultra");
        NIBBLER_VERIFY(older.optionsKnown());
        MainThread::drain();
        NIBBLER_VERIFY(!older.page->row(SettingsField::CopyCorpusMib)->isEnabled());
        NIBBLER_COMPARE(older.page->rowMessage(SettingsField::CopyCorpusMib),
                        std::string("The server installed does not take this setting; a newer one does."));
        NIBBLER_COMPARE(older.page->textField(SettingsField::CopyCorpusMib)->text(), std::string("64"));
    }
}

// The cache on demand: a switch in the Configuration card. The
// conversations kept across a restart: a switch in the Performance card,
// its note naming the folder (the default one in the profile, or the one
// the file names), and the most the folder holds, shown only with it on.
// Saved and passed where the server takes them (kvdisk), with the host
// tier the server reads them back through said under the switch; off, and
// said, with a server before them, the file's words kept.
NIBBLER_TEST_CASE(theConversationsKeptAcrossRestartsAndTheCacheOnDemandAreSwitches)
{
    const std::string folder = Paths::toNative(ServerLayout::defaultKvDiskDir());
    {
        Fixture f(R"({"mine": "kept"})", "kvdisk");
        SettingsPage& page = *f.page;
        NIBBLER_VERIFY(f.optionsKnown());
        NIBBLER_VERIFY(waitFor([&] { return page.form().newDefaults; }));
        MainThread::drain();
        // The stand-in's dry run, though no model is installed here, of the
        // stage that takes the options (optionsKnown() let go of it; the
        // fixture lets go of it again).
        setVariable("FAKE_NIBBLER_HELP", "kvdisk");
        const ServerLayout layout(f.root);
        const ServerOptions options = f.controller->serverOptions();
        page.setPlanRunner([layout, options](const ServerSettings& settings, const std::vector<std::string>& extra,
                                             std::string* error, const std::function<bool()>& cancelled) {
            return ServerMemory::runPlan(layout, settings, options, error, cancelled, extra);
        });
        showModelSection(page);
        openPerformance(page);
        for (const SettingsField field : { SettingsField::KvOnDemand, SettingsField::KvDisk }) {
            NIBBLER_DATA_ROW(std::to_string(static_cast<int>(field)));
            NIBBLER_VERIFY(shown(page.row(field)));
            NIBBLER_VERIFY(page.row(field)->isEnabled());
            NIBBLER_COMPARE(page.rowMessage(field), std::string());
            NIBBLER_VERIFY(!page.toggleSwitch(field)->isOn());
            NIBBLER_VERIFY(page.form().isDefault(field));
        }
        // The size only with the switch on; the note names the folder.
        NIBBLER_VERIFY(!shown(page.row(SettingsField::KvDiskGib)));
        NIBBLER_VERIFY(contains(page.kvDiskNote(), folder));
        NIBBLER_VERIFY(contains(page.kvDiskNote(), "same answers"));
        NIBBLER_COMPARE(page.memoryCost(SettingsField::KvDisk), std::string());

        page.toggleSwitch(SettingsField::KvOnDemand)->setOn(true);
        page.toggleSwitch(SettingsField::KvDisk)->setOn(true);
        NIBBLER_VERIFY(shown(page.row(SettingsField::KvDiskGib)));
        NIBBLER_VERIFY(page.row(SettingsField::KvDiskGib)->isEnabled());
        NIBBLER_COMPARE(page.textField(SettingsField::KvDiskGib)->text(), std::string());
        // Not the presets': the box still names the one the switches match.
        NIBBLER_COMPARE(page.presetBox()->currentText(), std::string("Default"));
        // The tier the kept conversations come back through, under the
        // switch while no RAM for evicted ones is set.
        NIBBLER_VERIFY(waitWithTimers([&] { return page.memoryCost(SettingsField::KvDisk) == "Takes 2.0 GB of RAM"; }));
        NIBBLER_COMPARE(page.memoryCost(SettingsField::HostCacheGib), std::string());

        // A size the server would refuse: said, not saved.
        typeInto(page, SettingsField::KvDiskGib, "0");
        NIBBLER_COMPARE(page.rowMessage(SettingsField::KvDiskGib),
                        std::string("Enter a number of GiB above 0 and up to 1024, or leave it empty."));
        NIBBLER_VERIFY(!page.saveButton()->isEnabled());
        typeInto(page, SettingsField::KvDiskGib, "16");
        NIBBLER_COMPARE(page.rowMessage(SettingsField::KvDiskGib), std::string());
        NIBBLER_VERIFY(page.save());
        const ServerSettings& saved = f.controller->installation().settings;
        NIBBLER_VERIFY(saved.kvOnDemand);
        NIBBLER_COMPARE(saved.kvDiskDir, folder);
        NIBBLER_COMPARE(saved.kvDiskGib, 16.0);
        const std::string file = readFile(f.settingsFile());
        for (const char* key : { "\"kvOnDemand\": true", "\"kvDiskGib\": 16", "\"mine\": \"kept\"" }) {
            NIBBLER_DATA_ROW(key);
            NIBBLER_VERIFY(contains(file, key));
        }
        NIBBLER_VERIFY(contains(file, "\"kvDiskDir\""));
        const std::vector<std::string> args = startArguments(f);
        NIBBLER_COMPARE(countOf(args, "--kv-on-demand"), std::ptrdiff_t(1));
        NIBBLER_VERIFY(passed(args, "--kv-disk-dir", folder.c_str()));
        NIBBLER_VERIFY(passed(args, "--kv-disk-gib", "16"));
        // RAM for evicted conversations set: said under its own row.
        typeInto(page, SettingsField::HostCacheGib, "4");
        NIBBLER_VERIFY(waitWithTimers([&] {
            return page.memoryCost(SettingsField::HostCacheGib) == "Takes 4.0 GB of RAM";
        }));
        NIBBLER_COMPARE(page.memoryCost(SettingsField::KvDisk), std::string());
        page.discardChanges();

        // Off: the size hidden and kept, the folder out of the file and of
        // the start; Reset to defaults takes it all out.
        page.toggleSwitch(SettingsField::KvDisk)->setOn(false);
        NIBBLER_VERIFY(!shown(page.row(SettingsField::KvDiskGib)));
        NIBBLER_VERIFY(page.save());
        NIBBLER_VERIFY(!contains(readFile(f.settingsFile()), "kvDiskDir"));
        NIBBLER_VERIFY(contains(readFile(f.settingsFile()), "\"kvDiskGib\": 16"));
        NIBBLER_COMPARE(countOf(startArguments(f), "--kv-disk-dir"), std::ptrdiff_t(0));
        NIBBLER_COMPARE(countOf(startArguments(f), "--kv-disk-gib"), std::ptrdiff_t(0));
        page.resetToDefaults();
        NIBBLER_VERIFY(page.save());
        for (const char* key : { "kvOnDemand", "kvDiskDir", "kvDiskGib" }) {
            NIBBLER_DATA_ROW(std::string("reset ") + key);
            NIBBLER_VERIFY(!contains(readFile(f.settingsFile()), key));
        }
    }
    {
        // A folder of the file's own: named in the note, kept on a save.
#ifdef _WIN32
        const std::string own = "E:\\Conversations";
        const char* json = R"({"kvDiskDir": "E:\\Conversations"})";
#else
        const std::string own = "/data/conversations";
        const char* json = R"({"kvDiskDir": "/data/conversations"})";
#endif
        Fixture f(json, "kvdisk");
        SettingsPage& page = *f.page;
        NIBBLER_VERIFY(f.optionsKnown());
        MainThread::drain();
        NIBBLER_VERIFY(page.toggleSwitch(SettingsField::KvDisk)->isOn());
        NIBBLER_VERIFY(contains(page.kvDiskNote(), own));
        page.toggleSwitch(SettingsField::KvOnDemand)->setOn(true);
        NIBBLER_VERIFY(page.save());
        NIBBLER_COMPARE(f.controller->installation().settings.kvDiskDir, own);
    }
    {
        // To the server before them: off, and said; the file's words kept.
        Fixture older(R"({"kvOnDemand": true, "kvDiskDir": "/kv", "kvDiskGib": 4})", "agents");
        NIBBLER_VERIFY(older.optionsKnown());
        MainThread::drain();
        for (const SettingsField field : { SettingsField::KvOnDemand, SettingsField::KvDisk }) {
            NIBBLER_DATA_ROW(std::string("older ") + std::to_string(static_cast<int>(field)));
            NIBBLER_VERIFY(!older.page->row(field)->isEnabled());
            NIBBLER_COMPARE(older.page->rowMessage(field),
                            std::string("The server installed does not take this setting; a newer one does."));
            NIBBLER_VERIFY(older.page->toggleSwitch(field)->isOn());
        }
        // The size's row only for a server that keeps conversations.
        NIBBLER_VERIFY(!shown(older.page->row(SettingsField::KvDiskGib)));
        for (const char* flag : { "--kv-on-demand", "--kv-disk-dir", "--kv-disk-gib" }) {
            NIBBLER_DATA_ROW(std::string("not passed ") + flag);
            NIBBLER_COMPARE(countOf(startArguments(older), flag), std::ptrdiff_t(0));
        }
    }
}

// Pictures from the local network: a switch in the pictures' card, off by
// default, on only while the pictures and their fetching are (where links
// may lead matters only then); saved as true, passed then, and the key out
// again when off.
NIBBLER_TEST_CASE(picturesFromTheLocalNetworkAreASwitchUnderPicturesFromLinks)
{
    const SettingsField field = SettingsField::ImageFetchPrivate;
    {
        Fixture f(R"({"mine": "kept"})", "agents");
        SettingsPage& page = *f.page;
        NIBBLER_VERIFY(f.optionsKnown());
        NIBBLER_VERIFY(waitFor([&] { return page.form().newDefaults; }));
        MainThread::drain();
        showModelSection(page);
        ToggleSwitch* toggle = page.toggleSwitch(field);
        NIBBLER_VERIFY(toggle != nullptr);
        if (!toggle)
            return;
        NIBBLER_VERIFY(shown(page.row(field)));
        NIBBLER_VERIFY(page.row(field)->isEnabled());
        NIBBLER_COMPARE(page.rowMessage(field), std::string());
        NIBBLER_VERIFY(!toggle->isOn());
        NIBBLER_VERIFY(page.form().isDefault(field));

        toggle->setOn(true);
        NIBBLER_VERIFY(page.form().imageFetchPrivate);
        NIBBLER_VERIFY(!page.form().isDefault(field));
        NIBBLER_VERIFY(page.save());
        NIBBLER_VERIFY(contains(readFile(f.settingsFile()), "\"imageFetchPrivate\": true"));
        NIBBLER_VERIFY(contains(readFile(f.settingsFile()), "\"mine\": \"kept\""));
        {
            const ServerSettings& saved = f.controller->installation().settings;
            NIBBLER_VERIFY(saved.imageFetchPrivate);
            const std::vector<std::string> args =
                ServerCommand::arguments(f.controller->layout(), saved, f.controller->serverOptions());
            NIBBLER_COMPARE(countOf(args, "--image-fetch-private"), std::ptrdiff_t(1));
        }

        // Pictures from links off: the row off with them, the choice kept,
        // nothing passed.
        page.toggleSwitch(SettingsField::ImageFetch)->setOn(false);
        NIBBLER_VERIFY(!page.row(field)->isEnabled());
        NIBBLER_VERIFY(toggle->isOn());
        NIBBLER_VERIFY(page.save());
        {
            const std::string file = readFile(f.settingsFile());
            NIBBLER_VERIFY(contains(file, "\"imageFetch\": false"));
            NIBBLER_VERIFY(contains(file, "\"imageFetchPrivate\": true"));
            const std::vector<std::string> args = ServerCommand::arguments(
                f.controller->layout(), f.controller->installation().settings, f.controller->serverOptions());
            NIBBLER_COMPARE(countOf(args, "--image-fetch-private"), std::ptrdiff_t(0));
            NIBBLER_COMPARE(countOf(args, "--no-image-fetch"), std::ptrdiff_t(1));
        }
        page.toggleSwitch(SettingsField::ImageFetch)->setOn(true);
        NIBBLER_VERIFY(page.row(field)->isEnabled());
        // Pictures off: off with them too.
        page.toggleSwitch(SettingsField::Images)->setOn(false);
        NIBBLER_VERIFY(!page.row(field)->isEnabled());
        page.toggleSwitch(SettingsField::Images)->setOn(true);
        NIBBLER_VERIFY(page.row(field)->isEnabled());

        // Off: the key out.
        toggle->setOn(false);
        NIBBLER_VERIFY(page.save());
        NIBBLER_VERIFY(!contains(readFile(f.settingsFile()), "imageFetchPrivate"));
    }
    {
        // A server from before it: off, and said.
        Fixture older(R"({"imageFetchPrivate": true})", "corpus");
        NIBBLER_VERIFY(older.optionsKnown());
        MainThread::drain();
        NIBBLER_VERIFY(!older.page->row(field)->isEnabled());
        NIBBLER_COMPARE(older.page->rowMessage(field),
                        std::string("The server installed does not take this setting; a newer one does."));
        NIBBLER_VERIFY(older.page->toggleSwitch(field)->isOn());
    }
}

// Unknown tool calls as text: a switch in the Compatibility card, off by
// default; saved as true, passed, the key out again when off.
NIBBLER_TEST_CASE(unknownToolCallsAsTextIsASwitchOffByDefault)
{
    Fixture f({}, "agents");
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    NIBBLER_VERIFY(waitFor([&] { return page.form().newDefaults; }));
    MainThread::drain();
    showModelSection(page);
    const SettingsField field = SettingsField::UnknownCallsAsText;
    ToggleSwitch* toggle = page.toggleSwitch(field);
    NIBBLER_VERIFY(toggle != nullptr);
    if (!toggle)
        return;
    NIBBLER_VERIFY(shown(page.row(field)));
    NIBBLER_VERIFY(page.row(field)->isEnabled());
    NIBBLER_COMPARE(page.rowMessage(field), std::string());
    NIBBLER_VERIFY(!toggle->isOn());
    NIBBLER_VERIFY(!page.resetAllButton()->isEnabled());

    toggle->setOn(true);
    NIBBLER_VERIFY(page.form().unknownCallsAsText);
    NIBBLER_VERIFY(page.resetAllButton()->isEnabled());
    NIBBLER_VERIFY(page.save());
    NIBBLER_VERIFY(contains(readFile(f.settingsFile()), "\"unknownCallsAsText\": true"));
    const std::vector<std::string> args = ServerCommand::arguments(
        f.controller->layout(), f.controller->installation().settings, f.controller->serverOptions());
    NIBBLER_COMPARE(countOf(args, "--unknown-calls-as-text"), std::ptrdiff_t(1));

    page.resetToDefaults();
    NIBBLER_VERIFY(!toggle->isOn());
    NIBBLER_VERIFY(page.save());
    NIBBLER_VERIFY(!contains(readFile(f.settingsFile()), "unknownCallsAsText"));
}

// The agents' slices: a switch under the prompt slices, 600 ms; a number
// settings.json has kept and said; where the prompt slices are as long,
// said to do nothing. Saved, passed, the key out when off.
NIBBLER_TEST_CASE(theAgentsSlicesAreSaved_andSayWhenTheyDoNothing)
{
    const SettingsField field = SettingsField::AgentSliceMs;
    {
        Fixture f({}, "agents");
        SettingsPage& page = *f.page;
        NIBBLER_VERIFY(f.optionsKnown());
        NIBBLER_VERIFY(waitFor([&] { return page.form().newDefaults; }));
        MainThread::drain();
        showModelSection(page);
        openPerformance(page);
        ToggleSwitch* toggle = page.toggleSwitch(field);
        NIBBLER_VERIFY(toggle != nullptr);
        if (!toggle)
            return;
        NIBBLER_VERIFY(shown(page.row(field)));
        NIBBLER_VERIFY(page.row(field)->isEnabled());
        NIBBLER_COMPARE(page.rowMessage(field), std::string());
        NIBBLER_VERIFY(!toggle->isOn());

        toggle->setOn(true);
        NIBBLER_VERIFY(page.form().agentSlices);
        NIBBLER_COMPARE(page.rowMessage(field), std::string());
        // Not a preset's.
        NIBBLER_COMPARE(page.presetBox()->currentText(), std::string("Default"));
        NIBBLER_VERIFY(page.save());
        NIBBLER_COMPARE(f.saved().agentSliceMs, 600);
        NIBBLER_COMPARE(f.saved().promptSliceMs, 0);
        NIBBLER_VERIFY(contains(readFile(f.settingsFile()), "\"agentSliceMs\": 600"));
        {
            const std::vector<std::string> args = ServerCommand::arguments(
                f.controller->layout(), f.controller->installation().settings, f.controller->serverOptions());
            NIBBLER_COMPARE(countOf(args, "--agent-slice-ms"), std::ptrdiff_t(1));
            NIBBLER_COMPARE(countOf(args, "--prompt-slice-ms"), std::ptrdiff_t(0));
        }

        // The prompt slices on as well: every writer's slices as long, so this
        // does nothing, which is said (a caution: it can still be saved).
        page.toggleSwitch(SettingsField::PromptSliceMs)->setOn(true);
        NIBBLER_COMPARE(page.rowMessage(field),
                        std::string("No effect while \"Agents: read long prompts in slices\" is on."));
        NIBBLER_VERIFY(page.saveButton()->isEnabled());
        page.toggleSwitch(SettingsField::PromptSliceMs)->setOn(false);
        NIBBLER_COMPARE(page.rowMessage(field), std::string());

        // Off: the key out.
        toggle->setOn(false);
        NIBBLER_VERIFY(page.save());
        NIBBLER_VERIFY(!contains(readFile(f.settingsFile()), "agentSliceMs"));
    }
    {
        // A number set by hand: kept, and said.
        Fixture hand(R"({"agentSliceMs": 900, "mine": "kept"})", "agents");
        NIBBLER_VERIFY(hand.optionsKnown());
        NIBBLER_VERIFY(waitFor([&] { return hand.page->form().newDefaults; }));
        MainThread::drain();
        NIBBLER_VERIFY(hand.page->toggleSwitch(field)->isOn());
        NIBBLER_COMPARE(hand.page->rowMessage(field),
                        std::string("settings.json sets 900 ms rather than 600; kept while this is on."));
        hand.page->toggleSwitch(SettingsField::SnapStride)->setOn(false);
        NIBBLER_VERIFY(hand.page->save());
        NIBBLER_COMPARE(hand.saved().agentSliceMs, 900);
    }
    {
        // A server from before it: off, and said.
        Fixture older(R"({"agentSliceMs": 600})", "corpus");
        NIBBLER_VERIFY(older.optionsKnown());
        MainThread::drain();
        NIBBLER_VERIFY(!older.page->row(field)->isEnabled());
        NIBBLER_COMPARE(older.page->rowMessage(field),
                        std::string("The server installed does not take this setting; a newer one does."));
    }
}

// An older App's typed acceptances become their switches: a top K of 0 is
// the part off, any other text on. The next save writes them as the
// switches have them: off as "0", on with the key out.
NIBBLER_TEST_CASE(anOlderAppsTypedAcceptancesBecomeSwitches)
{
    const SettingsField greedy = SettingsField::UltraAccept;
    const SettingsField sampled = SettingsField::UltraAcceptSampled;
    {
        Fixture f(R"({"ultra": true, "ultraAccept": "4,0.2", "ultraAcceptSampled": "0,0.5", "mine": "kept"})",
                  "ultra");
        SettingsPage& page = *f.page;
        NIBBLER_VERIFY(f.optionsKnown());
        NIBBLER_VERIFY(waitFor([&] { return page.form().newDefaults; }));
        MainThread::drain();
        showModelSection(page);
        openPerformance(page);
        for (const SettingsField field : { greedy, sampled }) {
            NIBBLER_DATA_ROW(std::to_string(static_cast<int>(field)));
            NIBBLER_VERIFY(page.row(field)->isEnabled());
            NIBBLER_COMPARE(page.rowMessage(field), std::string());
        }
        NIBBLER_VERIFY(page.toggleSwitch(greedy)->isOn());
        NIBBLER_VERIFY(page.form().isDefault(greedy));
        NIBBLER_VERIFY(!page.toggleSwitch(sampled)->isOn());
        NIBBLER_VERIFY(!page.form().isDefault(sampled));
        {
            const std::vector<std::string> args = startArguments(f);
            NIBBLER_COMPARE(countOf(args, "--ultra-accept"), std::ptrdiff_t(0));
            NIBBLER_VERIFY(passed(args, "--ultra-accept-sampled", "0"));
        }
        // A save of another setting: written as the switches have them.
        page.toggleSwitch(SettingsField::Kv8)->setOn(false);
        NIBBLER_VERIFY(page.save());
        const std::string file = readFile(f.settingsFile());
        for (const char* key : { "\"ultra\": true", "\"ultraAcceptSampled\": \"0\"", "\"mine\": \"kept\"" }) {
            NIBBLER_DATA_ROW(key);
            NIBBLER_VERIFY(contains(file, key));
        }
        for (const char* text : { "\"ultraAccept\"", "4,0.2", "0,0.5" }) {
            NIBBLER_DATA_ROW(std::string("gone ") + text);
            NIBBLER_VERIFY(!contains(file, text));
        }
    }
    {
        // A server without Ultra mode: hidden and off, the file's part as it
        // is.
        Fixture older(R"({"ultra": true, "ultraAcceptSampled": "0"})", "kernelforms");
        NIBBLER_VERIFY(older.optionsKnown());
        MainThread::drain();
        showModelSection(*older.page);
        openPerformance(*older.page);
        for (const SettingsField field : { greedy, sampled }) {
            NIBBLER_DATA_ROW("older " + std::to_string(static_cast<int>(field)));
            NIBBLER_VERIFY(!shown(older.page->row(field)));
            NIBBLER_VERIFY(!older.page->row(field)->isEnabled());
        }
        NIBBLER_VERIFY(older.page->toggleSwitch(greedy)->isOn());
        NIBBLER_VERIFY(!older.page->toggleSwitch(sampled)->isOn());
    }
}

// With the server running on the settings saved the info bar says nothing
// (no "Saved ... runs with these settings"); a save it does not run with
// offers "Restart now", the bar's only button; saved back to what it runs
// with, the bar goes again, and stays away once the server has stopped
// (the save was the running server's news, not the next start's).
NIBBLER_TEST_CASE(aServerRunningOnTheSavedSettingsNeedsNoBar)
{
    const int port = nibbler::test::freePort();
    NIBBLER_VERIFY(port > 0);
    Fixture f(R"({"port": )" + std::to_string(port) + R"(, "slots": 4})");
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    showModelSection(page);
    Paths::makePath(f.root + "/models");
    nibbler::test::RunningStandIn server(f.root + "/bin/nibbler.exe", port, f.root + "/models");
    NIBBLER_VERIFY(server.pid != 0);
    NIBBLER_VERIFY(waitWithTimers([&] {
        f.controller->refresh();
        return f.controller->status().state == ServerState::Running;
    }));
    MainThread::drain();
    NIBBLER_VERIFY(!f.controller->restartNeeded());
    NIBBLER_VERIFY(page.infoBar()->isHidden());

    setSlots(page, 2);
    NIBBLER_VERIFY(page.save());
    NIBBLER_VERIFY(f.controller->restartNeeded());
    NIBBLER_VERIFY(!page.infoBar()->isHidden());
    NIBBLER_COMPARE(page.infoBar()->title(), std::string("Restart the server to use these settings"));
    NIBBLER_COMPARE(page.infoBar()->action(), std::string("Restart now"));

    setSlots(page, 4);
    NIBBLER_VERIFY(page.save());
    NIBBLER_VERIFY(!f.controller->restartNeeded());
    NIBBLER_VERIFY(page.infoBar()->isHidden());

    f.controller->stop();
    NIBBLER_VERIFY(waitWithTimers([&] { return f.controller->status().state == ServerState::Stopped; }, 10000));
    NIBBLER_VERIFY(page.infoBar()->isHidden());
}
