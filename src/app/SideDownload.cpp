// The download beside a server's model, offered as a button in a settings
// page's row and as a tick on the model's card in the setup.

#include "SideDownload.h"

#include "DisplayText.h"
#include "PageKit.h"
#include "ServerController.h"
#include "platform/ShellOpen.h"
#include "theme/PlatformStyle.h"
#include "ui/Layout.h"
#include "widgets/Card.h"
#include "widgets/CheckBox.h"
#include "widgets/Label.h"
#include "widgets/ProgressBar.h"
#include "widgets/PushButton.h"

#include <algorithm>
#include <utility>

namespace nibbler {

namespace {

// The download's state for the line by its bar: "Downloading the draft
// model · 123 MB of 785 MB · ...".
std::string progressLine(const ModelInstallProgress& progress, const char* noun)
{
    std::string line = DisplayText::sidePhase(progress, noun);
    const std::string detail = DisplayText::modelDetail(progress);
    return detail.empty() ? line : line + " \xc2\xb7 " + detail;
}

void showProgress(ProgressBar* bar, const ModelInstallProgress& progress)
{
    const double fraction = DisplayText::modelFraction(progress);
    bar->setIndeterminate(fraction < 0);
    if (fraction >= 0)
        bar->setValue(fraction);
}

PushButton* licenseLink(const SideDownload& download, Widget* parent)
{
    if (!*download.licenseUrl)
        return nullptr;
    auto* link = new PushButton("Licence", PushButton::Kind::Hyperlink, parent);
    parent->layout()->addWidget(link, 0, AlignVCenter);
    link->clicked.connect(link, [url = download.licenseUrl] { ShellOpen::openUrl(url); });
    return link;
}

} // namespace

SideDownload SideDownload::mistralTrunk4(ServerController* c)
{
    return { "side file", "",
             [c] { return c->inspectMistralTrunk4(); },
             [c] { return c->mistralTrunk4InstallRunning(); },
             [c] { return c->installMistralTrunk4(); },
             &c->mistralTrunk4Progress, &c->mistralTrunk4Finished };
}

SideDownload SideDownload::cascadeDraft(ServerController* c)
{
    return { "draft model", CascadeModel::kDraftLicenseUrl,
             [c] { return c->inspectCascadeDraft(); },
             [c] { return c->cascadeDraftInstallRunning(); },
             [c] { return c->installCascadeDraft(); },
             &c->cascadeDraftProgress, &c->cascadeDraftFinished };
}

// ---------------------------------------------------------------------
// SideDownloadButton
// ---------------------------------------------------------------------

SideDownloadButton::SideDownloadButton(ServerController* controller, SideDownload download, const char* useText)
    : m_controller(controller)
    , m_download(std::move(download))
    , m_useText(useText)
{
    // Whoever started it; its end fills the field only where this did.
    m_download.progress->connect(this, [this](const ModelInstallProgress& progress) {
        m_line = progressLine(progress, m_download.noun);
        showProgress(m_progress, progress);
        refresh(m_row);
    });
    m_download.finished->connect(this, [this](const ModelInstallResult& result) {
        const bool mine = std::exchange(m_mine, false);
        m_line.clear();
        if (!result.ok && !result.cancelled)
            m_error = result.error.empty() ? std::string("The download failed.") : result.error;
        if (result.ok && mine)
            take.emit();
        changed.emit();
    });
}

void SideDownloadButton::buildButton(Widget* cell)
{
    m_license = licenseLink(m_download, cell);
    m_button = new PushButton("Download", PushButton::Kind::Standard, cell);
    // As wide as its widest word, so that what is beside it stays put as
    // the word changes.
    int widest = 0;
    for (const char* word : { m_useText, "Resume", "Check", "Cancel", "Checking", "Downloaded", "Download" }) {
        m_button->setText(word);
        widest = std::max(widest, m_button->sizeHint().width);
    }
    m_button->setMinimumSize(widest, 0);
    cell->layout()->addWidget(m_button, 0, AlignVCenter);
    m_button->clicked.connect(this, [this] { click(); });
}

void SideDownloadButton::buildTexts(Widget* texts)
{
    m_progress = new ProgressBar(texts);
    m_progress->hide();
    texts->layout()->addWidget(m_progress);
    m_status = PageKit::label(texts, "", TextStyle::Caption, TextRole::Secondary, true);
    m_status->hide();
    texts->layout()->addWidget(m_status);
}

void SideDownloadButton::refresh(const Row& row)
{
    m_row = row;
    const bool running = m_download.running();
    std::string text = "Download";
    bool can = row.on && !m_controller->installing();
    m_action = Action::Fetch;
    if (running) {
        // One under way can be stopped wherever the row stands.
        text = "Cancel";
        can = true;
        m_action = Action::Cancel;
    } else if (row.has == Row::Has::This || row.has == Row::Has::Checking) {
        text = row.has == Row::Has::This ? "Downloaded" : "Checking";
        can = false;
        m_action = Action::None;
    } else if (row.there) {
        text = m_useText;
        m_action = Action::Use;
    } else {
        const ModelInstaller::Status status = m_download.inspect();
        if (status.files > 0 && status.present == status.files)
            // There, not yet vouched for: the job hashes it.
            text = "Check";
        else if (status.bytesPartial > 0 || status.present > 0)
            text = "Resume";
    }
    m_button->setText(text);
    m_button->setEnabled(can);
    m_button->setVisible(running || row.has != Row::Has::Own);
    if (m_license)
        m_license->setVisible(row.on && m_action == Action::Fetch && row.has != Row::Has::Own);

    m_progress->setVisible(running);
    std::string line = row.note;
    if (running)
        line = m_line.empty() ? std::string("Looking at the ") + m_download.noun : m_line;
    else if (!m_error.empty())
        line = m_error;
    m_status->setTextRole(running || m_error.empty() ? TextRole::Secondary : TextRole::Critical);
    m_status->setText(line);
    m_status->setVisible(!line.empty());
}

void SideDownloadButton::click()
{
    if (!m_button || !m_button->isEnabled())
        return;
    switch (m_action) {
    case Action::None:
        return;
    case Action::Cancel:
        m_controller->cancelModelInstall();
        break;
    case Action::Use:
        m_error.clear();
        take.emit();
        break;
    case Action::Fetch:
        m_error.clear();
        m_line.clear();
        m_progress->setIndeterminate(true);
        if (m_download.install())
            m_mine = true;
        else
            m_error = "Another download is under way: try again once it is done.";
        break;
    }
    changed.emit();
}

std::string SideDownloadButton::text() const
{
    return m_button ? m_button->text() : std::string();
}

bool SideDownloadButton::enabled() const
{
    return m_button && m_button->isEnabled();
}

bool SideDownloadButton::shown() const
{
    return m_button && !m_button->isHidden();
}

std::string SideDownloadButton::status() const
{
    return m_status && !m_status->isHidden() ? m_status->text() : std::string();
}

bool SideDownloadButton::progressShown() const
{
    return m_progress && !m_progress->isHidden();
}

// ---------------------------------------------------------------------
// SideDownloadTick
// ---------------------------------------------------------------------

SideDownloadTick::SideDownloadTick(ServerController* controller, SideDownload download, const char* title,
                                   const char* line, std::function<std::string()> there)
    : m_controller(controller)
    , m_download(std::move(download))
    , m_title(title)
    , m_what(line)
    , m_there(std::move(there))
{
    m_download.progress->connect(this, [this](const ModelInstallProgress& progress) {
        m_line = progressLine(progress, m_download.noun);
        if (m_progress) {
            showProgress(m_progress, progress);
            m_detail->setText(m_line);
        }
    });
    m_download.finished->connect(this, [this](const ModelInstallResult& result) {
        // Failed: the tick off again, why beside it; ticked again, it
        // tries again. A cancel is the user's own untick.
        if (!result.ok && !result.cancelled) {
            m_error = result.error;
            m_on = false;
            m_queued = false;
        }
        changed.emit();
    });
}

void SideDownloadTick::build(Card* card, Widget* choiceRow)
{
    m_choiceRow = choiceRow;
    m_foot = PageKit::row(card, 0);
    card->contentLayout()->addWidget(m_foot);
    m_group = PageKit::column(m_foot, 2);
    Widget* row = PageKit::row(m_group, 12);
    m_box = new CheckBox(m_title, row);
    row->layout()->addWidget(m_box, 0, AlignVCenter);
    m_detail = PageKit::label(row, "", TextStyle::Caption, TextRole::Secondary, true);
    row->layout()->addWidget(m_detail, 1, AlignVCenter);
    m_license = licenseLink(m_download, row);
    m_group->layout()->addWidget(row);
    m_progress = new ProgressBar(m_group);
    m_group->layout()->addWidget(m_progress);
    m_foot->layout()->addWidget(m_group, 1);
    m_box->toggled.connect(this, [this](bool on) {
        if (!m_syncing)
            use(on);
    });
}

void SideDownloadTick::reset(bool on)
{
    m_on = on;
    m_queued = false;
    m_error.clear();
}

void SideDownloadTick::use(bool on)
{
    if (on != m_on) {
        m_on = on;
        m_error.clear();
        if (!on) {
            // Stopped: what it has is kept, for the next tick to go on from.
            m_queued = false;
            if (m_download.running())
                m_controller->cancelModelInstall();
        } else if (!there()) {
            // Another job first (the model's download, say): this one after
            // it, by itself.
            if (!m_controller->installing()) {
                start();
                return;
            }
            m_queued = true;
        }
    }
    changed.emit();
}

void SideDownloadTick::start()
{
    m_error.clear();
    m_line = std::string("Looking at the ") + m_download.noun;
    if (m_progress)
        m_progress->setIndeterminate(true);
    if (!m_download.install())
        m_queued = true;
    changed.emit();
}

void SideDownloadTick::startQueued()
{
    m_queued = false;
    if (m_on && !there())
        start();
    else
        changed.emit();
}

bool SideDownloadTick::ready() const
{
    return !m_on || (there() && !m_download.running() && !m_queued);
}

std::string SideDownloadTick::text() const
{
    return m_detail ? m_detail->text() : std::string();
}

void SideDownloadTick::place(bool inChoice)
{
    Widget* host = inChoice ? m_choiceRow : m_foot;
    Widget* from = m_group->parentWidget();
    if (from == host)
        return;
    if (from && from->layout())
        from->layout()->removeWidget(m_group);
    m_group->setParent(host);
    host->layout()->addWidget(m_group, 1);
}

void SideDownloadTick::refresh(bool choiceOpen, bool shown)
{
    if (!m_group)
        return;
    place(choiceOpen);
    m_foot->setVisible(!choiceOpen && shown);
    m_group->setVisible(shown);
    if (m_box->isChecked() != m_on) {
        m_syncing = true;
        m_box->setChecked(m_on);
        m_syncing = false;
    }
    const bool running = m_download.running();
    m_progress->setVisible(running);
    const std::string there = m_there();
    if (running)
        m_detail->setText(m_line);
    else if (m_queued)
        m_detail->setText("Downloads once the other download is done.");
    else if (!m_error.empty())
        m_detail->setText(m_error);
    else
        m_detail->setText(std::string(m_what) + " "
                          + (!there.empty() ? there
                                            : "Downloads " + DisplayText::bytes(m_download.inspect().bytesTotal)
                                                  + " more."));
    m_detail->setTextRole(running || m_queued || m_error.empty() ? TextRole::Secondary : TextRole::Critical);
    if (m_license)
        m_license->setVisible(!running && !m_queued && there.empty());
}

} // namespace nibbler
