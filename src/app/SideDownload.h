#pragma once

// A download that goes beside a server's model -- the Mistral server's
// 4-bit side file, the Cascade server's draft model -- as the settings
// pages and the setup offer it: a button in a row, or a tick on the
// model's card. The download itself is ServerController's.

#include "core/Object.h"
#include "server/ModelInstaller.h"

#include <functional>
#include <string>

namespace nibbler {

class Card;
class CheckBox;
class Label;
class ProgressBar;
class PushButton;
class ServerController;
class Widget;

struct SideDownload {
    // In the lines about it: "side file", "draft model".
    const char* noun;
    // Its licence's page, for a link where the download is offered; "" for
    // no link.
    const char* licenseUrl;
    std::function<ModelInstaller::Status()> inspect;
    std::function<bool()> running;
    std::function<bool()> install;
    Signal<ModelInstallProgress>* progress;
    Signal<ModelInstallResult>* finished;

    static SideDownload mistralTrunk4(ServerController* controller);
    static SideDownload cascadeDraft(ServerController* controller);
};

// The button in a settings page's row, with a bar and a line under the
// row's own line while it downloads:
//
//   Download, Resume, Check   fetches it (Resume where a part is there,
//                             Check where files are there that are not yet
//                             vouched for)
//   Cancel                    while the download runs, whoever started it
//   the page's own word       it is on this PC already: `take`
//   Downloaded                the row has it already: nothing to click
//   Checking                  the page is finding out whether it has
//
// A download started here ends with `take` too: the page puts it into its
// form, saved as every field is.
class SideDownloadButton : public Object
{
public:
    // `useText`: the button where it is there already.
    SideDownloadButton(ServerController* controller, SideDownload download, const char* useText);

    // The button (after the licence's link, where there is one) as part of
    // `cell`, a row's control; the bar and the line into `texts`, under the
    // row's own line.
    void buildButton(Widget* cell);
    void buildTexts(Widget* texts);

    struct Row {
        // The row takes a value now.
        bool on = false;
        // What its field names: something else or nothing, this download,
        // a file still being looked at, or the user's own of its kind,
        // beside which no download is offered.
        enum class Has { Other, This, Checking, Own } has = Has::Other;
        // It is on this PC already, wherever: used rather than downloaded.
        bool there = false;
        // The line while nothing runs and nothing went wrong.
        std::string note;
    };
    void refresh(const Row& row);

    // The button's click.
    void click();
    std::string text() const;
    bool enabled() const;
    bool shown() const;
    // The line under the row, "" while there is none, and the bar.
    std::string status() const;
    bool progressShown() const;

    // Into the page's form with it.
    Signal<> take;
    // Something on show changed: the page refreshes, and this with it.
    Signal<> changed;

private:
    enum class Action { None, Cancel, Use, Fetch };

    ServerController* m_controller;
    SideDownload m_download;
    const char* m_useText;
    PushButton* m_license = nullptr;
    PushButton* m_button = nullptr;
    ProgressBar* m_progress = nullptr;
    Label* m_status = nullptr;
    Action m_action = Action::None;
    // The download under way was started here, not by the setup.
    bool m_mine = false;
    Row m_row;
    std::string m_line;
    std::string m_error;
};

// The tick on a model's card in the setup, off to begin with: ticked, the
// download starts, or waits for the job that runs and starts after it
// (startQueued()); unticked, one under way stops, its part kept for the
// next. One that fails unticks it and says why beside it.
class SideDownloadTick : public Object
{
public:
    // `title` is the tick's, `line` what it brings, beside it. `there`
    // says, in a sentence after that line, that nothing is to be
    // downloaded; "" where it is.
    SideDownloadTick(ServerController* controller, SideDownload download, const char* title, const char* line,
                     std::function<std::string()> there);

    // As part of `card`, in a row of its own; while the card's choice is
    // open it is in `choiceRow` instead, beside the folder's choice: the
    // step at its fullest has no room for a row more.
    void build(Card* card, Widget* choiceRow);

    // Starts over, ticked or not.
    void reset(bool on);
    // As a click on it.
    void use(bool on);
    bool on() const { return m_on; }
    bool there() const { return !m_there().empty(); }
    bool queued() const { return m_queued; }
    // Nothing of it keeps the setup's step: not ticked, or there with no
    // download running or waiting.
    bool ready() const;
    // The one that waited, where nothing runs now.
    void startQueued();
    // The line beside the tick.
    std::string text() const;

    void refresh(bool choiceOpen, bool shown = true);

    // Something on show changed: the card refreshes, and this with it.
    Signal<> changed;

private:
    void start();
    void place(bool inChoice);

    ServerController* m_controller;
    SideDownload m_download;
    const char* m_title;
    const char* m_what;
    std::function<std::string()> m_there;
    Widget* m_choiceRow = nullptr;
    Widget* m_foot = nullptr;
    Widget* m_group = nullptr;
    CheckBox* m_box = nullptr;
    Label* m_detail = nullptr;
    PushButton* m_license = nullptr;
    ProgressBar* m_progress = nullptr;
    bool m_on = false;
    bool m_queued = false;
    bool m_syncing = false;
    // The download's state in words while it runs, and why the last one
    // failed.
    std::string m_line;
    std::string m_error;
};

} // namespace nibbler
