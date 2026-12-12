#define NIBBLER_TEST_SUITE "TestSettingsPage"
#include "NibblerTest.h"
#include "TempDir.h"

#include "app/ServerController.h"
#include "app/SettingsPage.h"
#include "core/MainThread.h"
#include "core/settings/SettingsManager.h"
#include "core/utils/Paths.h"
#include "core/utils/WideString.h"
#include "server/ServerInstallation.h"
#include "ui/Application.h"
#include "widgets/Card.h"
#include "widgets/InfoBar.h"
#include "widgets/PushButton.h"
#include "widgets/TextField.h"
#include "widgets/ToggleSwitch.h"

#include <windows.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <sstream>
#include <string>
#include <thread>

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
  "promptK8": "on"
})";

} // namespace

NIBBLER_INIT_TEST_CASE()
{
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
    NIBBLER_COMPARE(page.textField(SettingsField::Port)->text(), std::string("9000"));
    NIBBLER_COMPARE(page.textField(SettingsField::Ctx)->text(), std::string("65536"));
    NIBBLER_COMPARE(page.textField(SettingsField::Slots)->text(), std::string("4"));
    NIBBLER_COMPARE(page.textField(SettingsField::ApiKey)->text(), std::string("secret"));
    // The key as a password, with its eye.
    NIBBLER_VERIFY(page.textField(SettingsField::ApiKey)->isPassword());
    NIBBLER_VERIFY(page.toggleSwitch(SettingsField::Lan)->isOn());
    NIBBLER_VERIFY(!page.toggleSwitch(SettingsField::Images)->isOn());
    NIBBLER_VERIFY(!page.toggleSwitch(SettingsField::ImageFetch)->isOn());
    NIBBLER_VERIFY(!page.toggleSwitch(SettingsField::LateSystemAsUser)->isOn());
    // 0 is a value, not the default.
    NIBBLER_COMPARE(page.textField(SettingsField::ThinkingLoop)->text(), std::string("0"));
    NIBBLER_COMPARE(page.textField(SettingsField::AnswerRoom)->text(), std::string());
    NIBBLER_COMPARE(page.textField(SettingsField::KvGib)->text(), std::string());
    NIBBLER_COMPARE(page.promptK8Choice().selectedIndex(), 1);
    // Nothing typed: nothing to save or to throw away; away from the
    // defaults: something to reset.
    NIBBLER_VERIFY(!page.saveButton()->isEnabled());
    NIBBLER_VERIFY(!page.discardButton()->isEnabled());
    NIBBLER_VERIFY(page.resetAllButton()->isEnabled());
    // Every row there.
    for (const SettingsField field : SettingsForm::allFields()) {
        NIBBLER_DATA_ROW(std::to_string(static_cast<int>(field)));
        NIBBLER_VERIFY(page.row(field) != nullptr);
        NIBBLER_VERIFY(page.resetButton(field) != nullptr);
    }

    NIBBLER_VERIFY(f.optionsKnown());
    MainThread::drain();
    NIBBLER_VERIFY(page.infoBar()->isHidden());
    NIBBLER_VERIFY(page.row(SettingsField::ThinkingLoop)->isEnabled());
    NIBBLER_COMPARE(page.rowMessage(SettingsField::ThinkingLoop), std::string());
    // The reset arrow beside what is not at its default.
    NIBBLER_VERIFY(!page.resetButton(SettingsField::Port)->isHidden());
    NIBBLER_VERIFY(!page.resetButton(SettingsField::ThinkingLoop)->isHidden());
    NIBBLER_VERIFY(page.resetButton(SettingsField::AnswerRoom)->isHidden());
    // Pictures off: what is set for them is switched off with them.
    NIBBLER_VERIFY(page.row(SettingsField::Images)->isEnabled());
    NIBBLER_VERIFY(!page.row(SettingsField::ImageFetch)->isEnabled());
    NIBBLER_VERIFY(!page.row(SettingsField::ImageMaxPixels)->isEnabled());
    NIBBLER_VERIFY(!page.row(SettingsField::ImageCacheMib)->isEnabled());
    NIBBLER_VERIFY(page.resetButton(SettingsField::ImageFetch)->isHidden());
    page.toggleSwitch(SettingsField::Images)->setOn(true);
    NIBBLER_VERIFY(page.form().images);
    NIBBLER_VERIFY(page.row(SettingsField::ImageFetch)->isEnabled());
    NIBBLER_VERIFY(page.row(SettingsField::ImageMaxPixels)->isEnabled());
    // Off in the file: its arrow back to on.
    NIBBLER_VERIFY(!page.resetButton(SettingsField::ImageFetch)->isHidden());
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
    NIBBLER_VERIFY(page.row(SettingsField::Port)->isEnabled());
    NIBBLER_VERIFY(page.row(SettingsField::KvGib)->isEnabled());
    NIBBLER_VERIFY(f.optionsKnown());
    MainThread::drain();
    for (const SettingsField field : SettingsForm::allFields()) {
        NIBBLER_DATA_ROW(std::to_string(static_cast<int>(field)));
        NIBBLER_VERIFY(page.row(field)->isEnabled());
        NIBBLER_COMPARE(page.rowMessage(field), std::string());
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
                                       SettingsField::ImageCacheMib }) {
        NIBBLER_DATA_ROW(std::to_string(static_cast<int>(field)));
        NIBBLER_VERIFY(!page.row(field)->isEnabled());
        NIBBLER_COMPARE(page.rowMessage(field), newer);
    }
    for (const SettingsField field :
         { SettingsField::Port, SettingsField::Alias, SettingsField::ThinkingLoop,
           SettingsField::AnswerRoom, SettingsField::AllowedHosts, SettingsField::BuildInfo }) {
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
    NIBBLER_VERIFY(page.resetButton(SettingsField::ImageFetch)->isHidden());
    // As it is, on: the server's own way.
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
    NIBBLER_VERIFY(page.resetButton(SettingsField::ImageFetch)->isHidden());

    fetch->setOn(false);
    NIBBLER_VERIFY(!page.form().imageFetch);
    NIBBLER_VERIFY(!page.resetButton(SettingsField::ImageFetch)->isHidden());
    NIBBLER_VERIFY(page.saveButton()->isEnabled());
    NIBBLER_VERIFY(page.save());
    NIBBLER_VERIFY(!f.saved().imageFetch);
    NIBBLER_VERIFY(readFile(f.settingsFile()).find("\"imageFetch\": false") != std::string::npos);

    // Pictures off turn it off with them, as they do the other rows.
    page.toggleSwitch(SettingsField::Images)->setOn(false);
    NIBBLER_VERIFY(!page.row(SettingsField::ImageFetch)->isEnabled());
    page.toggleSwitch(SettingsField::Images)->setOn(true);

    // Its arrow puts it back on, the default, which takes the key out.
    page.resetButton(SettingsField::ImageFetch)->clicked.emit();
    NIBBLER_VERIFY(fetch->isOn());
    NIBBLER_VERIFY(page.save());
    NIBBLER_VERIFY(f.saved().imageFetch);
    NIBBLER_VERIFY(readFile(f.settingsFile()).find("imageFetch") == std::string::npos);
}

NIBBLER_TEST_CASE(whatIsTypedIsCheckedAndSaved)
{
    Fixture f(kSaved);
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    MainThread::drain();
    const std::string before = readFile(f.settingsFile());

    typeInto(page, SettingsField::Port, "70000");
    NIBBLER_COMPARE(page.rowMessage(SettingsField::Port),
                    std::string("Enter a whole number from 1 to 65535."));
    NIBBLER_VERIFY(page.textField(SettingsField::Port)->isInvalid());
    NIBBLER_VERIFY(!page.saveButton()->isEnabled());
    NIBBLER_VERIFY(page.discardButton()->isEnabled());
    // Not saved while anything is wrong.
    NIBBLER_VERIFY(!page.save());
    NIBBLER_COMPARE(readFile(f.settingsFile()), before);

    typeInto(page, SettingsField::Port, "8086");
    NIBBLER_COMPARE(page.rowMessage(SettingsField::Port), std::string());
    NIBBLER_VERIFY(!page.textField(SettingsField::Port)->isInvalid());
    NIBBLER_VERIFY(page.saveButton()->isEnabled());
    typeInto(page, SettingsField::KvGib, "12,5");
    NIBBLER_VERIFY(!page.form().kvAuto);
    typeInto(page, SettingsField::AnswerRoom, "0");
    typeInto(page, SettingsField::Alias, "my-model");
    typeInto(page, SettingsField::AllowedHosts, "nibbler.local, my-pc");
    page.toggleSwitch(SettingsField::LateSystemAsUser)->setOn(true);
    page.promptK8Choice().setSelectedIndex(2);

    page.saveButton()->clicked.emit();
    NIBBLER_VERIFY(!page.saveButton()->isEnabled());
    NIBBLER_VERIFY(!page.discardButton()->isEnabled());
    NIBBLER_VERIFY(!page.infoBar()->isHidden());
    NIBBLER_COMPARE(page.infoBar()->title(), std::string("Saved"));
    const ServerSettings s = f.saved();
    NIBBLER_COMPARE(s.port, 8086);
    NIBBLER_COMPARE(s.kvGib, 12.5);
    NIBBLER_VERIFY(s.answerRoom.has_value() && *s.answerRoom == 0);
    NIBBLER_VERIFY(s.thinkingLoop.has_value() && *s.thinkingLoop == 0);
    NIBBLER_COMPARE(s.alias, std::string("my-model"));
    NIBBLER_COMPARE(s.allowedHosts, (std::vector<std::string> { "nibbler.local", "my-pc" }));
    NIBBLER_VERIFY(s.lateSystemAsUser);
    NIBBLER_COMPARE(s.promptK8, std::string("off"));
    NIBBLER_COMPARE(s.listen, std::string("0.0.0.0"));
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

NIBBLER_TEST_CASE(theNetworkWithoutAKeyIsSaidToBeOpen)
{
    Fixture f;
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(!page.toggleSwitch(SettingsField::Lan)->isOn());
    page.toggleSwitch(SettingsField::Lan)->setOn(true);
    NIBBLER_VERIFY(page.form().lan);
    NIBBLER_COMPARE(page.rowMessage(SettingsField::ApiKey),
                    std::string("Without a key, anyone on your network can use the server."));
    // Said, but it can be saved so.
    NIBBLER_VERIFY(page.saveButton()->isEnabled());
    typeInto(page, SettingsField::ApiKey, "secret");
    NIBBLER_COMPARE(page.rowMessage(SettingsField::ApiKey), std::string());
    NIBBLER_VERIFY(page.save());
    NIBBLER_COMPARE(f.saved().listen, std::string("0.0.0.0"));
    NIBBLER_COMPARE(f.saved().apiKey, std::string("secret"));
}

NIBBLER_TEST_CASE(resetsPutTheDefaultsBack_andDiscardWhatIsSaved)
{
    Fixture f(kSaved);
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    MainThread::drain();

    // One field: its arrow.
    page.resetButton(SettingsField::Port)->clicked.emit();
    NIBBLER_COMPARE(page.textField(SettingsField::Port)->text(), std::string("8085"));
    NIBBLER_VERIFY(page.form().isDefault(SettingsField::Port));
    NIBBLER_VERIFY(page.resetButton(SettingsField::Port)->isHidden());
    NIBBLER_VERIFY(page.discardButton()->isEnabled());
    page.resetButton(SettingsField::Lan)->clicked.emit();
    NIBBLER_VERIFY(!page.toggleSwitch(SettingsField::Lan)->isOn());

    // Thrown away: back to the file's.
    page.discardButton()->clicked.emit();
    NIBBLER_COMPARE(page.textField(SettingsField::Port)->text(), std::string("9000"));
    NIBBLER_VERIFY(page.toggleSwitch(SettingsField::Lan)->isOn());
    NIBBLER_VERIFY(!page.discardButton()->isEnabled());

    // All of them, then saved: a file with none of the keys, but its own.
    page.resetAllButton()->clicked.emit();
    for (const SettingsField field : SettingsForm::allFields()) {
        NIBBLER_DATA_ROW(std::to_string(static_cast<int>(field)));
        NIBBLER_VERIFY(page.form().isDefault(field));
        NIBBLER_VERIFY(page.resetButton(field)->isHidden());
    }
    NIBBLER_VERIFY(!page.resetAllButton()->isEnabled());
    NIBBLER_COMPARE(page.promptK8Choice().selectedIndex(), 0);
    NIBBLER_COMPARE(page.textField(SettingsField::ThinkingLoop)->text(), std::string());
    NIBBLER_VERIFY(page.save());
    NIBBLER_VERIFY(f.saved() == ServerSettings());
    const std::string file = readFile(f.settingsFile());
    NIBBLER_VERIFY(file.find("\"mine\": \"kept\"") != std::string::npos);
    for (const char* key : { "thinkingLoop", "images", "imageFetch", "promptK8" }) {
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
    s.port = 9100;
    NIBBLER_VERIFY(f.controller->saveSettings(s));
    NIBBLER_COMPARE(page.textField(SettingsField::Port)->text(), std::string("9100"));
    // With something typed, what was typed stays.
    typeInto(page, SettingsField::Slots, "2");
    s.port = 9200;
    NIBBLER_VERIFY(f.controller->saveSettings(s));
    NIBBLER_COMPARE(page.textField(SettingsField::Slots)->text(), std::string("2"));
    NIBBLER_COMPARE(page.textField(SettingsField::Port)->text(), std::string("9100"));
    NIBBLER_VERIFY(page.saveButton()->isEnabled());
    // Back from another page, what was typed is still there: the
    // navigation is only a way round the form.
    page.hide();
    page.show();
    NIBBLER_COMPARE(page.textField(SettingsField::Slots)->text(), std::string("2"));
    NIBBLER_COMPARE(page.textField(SettingsField::Port)->text(), std::string("9100"));
    NIBBLER_VERIFY(page.saveButton()->isEnabled());
    // With nothing typed, shown afresh it has the file as it is now.
    page.discardButton()->clicked.emit();
    page.hide();
    page.show();
    NIBBLER_COMPARE(page.textField(SettingsField::Port)->text(), std::string("9200"));
    NIBBLER_COMPARE(page.textField(SettingsField::Slots)->text(), std::string("4"));
    NIBBLER_VERIFY(!page.saveButton()->isEnabled());
    NIBBLER_VERIFY(f.optionsKnown());
}

NIBBLER_TEST_CASE(aServerThatIsNotRunningNeedsNoRestart)
{
    Fixture f(kSaved);
    SettingsPage& page = *f.page;
    NIBBLER_VERIFY(f.optionsKnown());
    MainThread::drain();
    typeInto(page, SettingsField::Slots, "2");
    NIBBLER_VERIFY(page.save());
    NIBBLER_VERIFY(!f.controller->restartNeeded());
    NIBBLER_COMPARE(page.infoBar()->title(), std::string("Saved"));
    NIBBLER_COMPARE(page.infoBar()->message(), std::string("The server starts with these settings."));
    NIBBLER_COMPARE(page.infoBar()->action(), std::string());
    // An edit puts the note away.
    typeInto(page, SettingsField::Slots, "3");
    NIBBLER_VERIFY(page.infoBar()->isHidden());
}
