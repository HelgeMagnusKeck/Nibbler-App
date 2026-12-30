#include "FormPage.h"

#include "PageKit.h"
#include "ServerController.h"
#include "theme/PlatformStyle.h"
#include "theme/ThemeManager.h"
#include "ui/Layout.h"
#include "widgets/InfoBar.h"
#include "widgets/PushButton.h"
#include "widgets/ScrollArea.h"
#include "widgets/Separator.h"

namespace nibbler {

FormPage::FormPage(ServerController* controller, const std::string& title, bool withBack, Widget* parent)
    : Widget(parent)
    , m_controller(controller)
{
    const NavigationStyle style = navigationStyle();
    auto* layout = new VBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    Widget* header = PageKit::column(this, 4);
    header->layout()->setContentsMargins(style.pageLeft, style.pageTop, style.pageMargin, 16);
    Widget* line = PageKit::row(header, 8);
    if (withBack) {
        auto* button = new PushButton("Back", PushButton::Kind::Standard, line);
        button->setIcon(":/nibbler/icons/back.svg");
        button->clicked.connect(this, [this] { back.emit(); });
        line->layout()->addWidget(button, 0, AlignVCenter);
    }
    m_title = PageKit::label(line, title, TextStyle::Title);
    line->layout()->addWidget(m_title, 1, AlignVCenter);
    header->layout()->addWidget(line);
    m_subtitle = PageKit::label(header, "", TextStyle::Body, TextRole::Secondary, true);
    header->layout()->addWidget(m_subtitle);
    layout->addWidget(header);

    Widget* bar = PageKit::column(this, 0);
    bar->layout()->setContentsMargins(style.pageLeft, 0, style.pageMargin, 16);
    m_info = new InfoBar(bar);
    bar->layout()->addWidget(m_info);
    layout->addWidget(bar);
    m_info->hide();

    m_scroll = new ScrollArea(this);
    layout->addWidget(m_scroll, 1);

    Widget* foot = PageKit::column(this, 0);
    foot->layout()->setContentsMargins(style.pageLeft, 0, style.pageMargin, 16);
    foot->layout()->addWidget(new Separator(foot));
    foot->layout()->addWidget(PageKit::space(foot, 0, 16));
    Widget* buttons = PageKit::row(foot, 8);
    m_reset = new PushButton("Reset to defaults", PushButton::Kind::Standard, buttons);
    m_discard = new PushButton("Discard changes", PushButton::Kind::Standard, buttons);
    m_save = new PushButton("Save", PushButton::Kind::Accent, buttons);
    buttons->layout()->addWidget(m_reset);
    buttons->layout()->addWidget(PageKit::stretch(buttons), 1);
    buttons->layout()->addWidget(m_discard);
    buttons->layout()->addWidget(m_save);
    foot->layout()->addWidget(buttons);
    layout->addWidget(foot);

    m_reset->clicked.connect(this, [this] { resetToDefaults(); });
    m_discard->clicked.connect(this, [this] { discard(); });
    m_save->clicked.connect(this, [this] { save(); });
    m_info->actionClicked.connect(this, [this] { m_controller->restart(); });
}

Widget* FormPage::newCards()
{
    const NavigationStyle style = navigationStyle();
    auto* page = new Widget;
    auto* layout = new VBoxLayout(page);
    layout->setContentsMargins(style.pageLeft, 0, style.pageMargin, 24);
    layout->setSpacing(0);
    Widget* cards = PageKit::column(page, PageKit::kCardGap);
    layout->addWidget(cards);
    layout->addWidget(PageKit::stretch(page), 1);
    m_scroll->setContent(page);
    return cards;
}

void FormPage::setSubtitle(const std::string& text)
{
    m_subtitle->setText(text);
    m_subtitle->setVisible(!text.empty());
}

void FormPage::setSaved(bool ok, const std::string& error)
{
    m_justSaved = ok;
    m_error = ok ? std::string() : error.empty() ? std::string("The settings could not be saved.") : error;
}

void FormPage::clearSaved()
{
    m_justSaved = false;
    m_error.clear();
}

void FormPage::refreshState(bool changed)
{
    m_save->setEnabled(canSave());
    m_discard->setEnabled(changed);
    const auto show = [this](InfoBar::Severity severity, const char* title, const std::string& message,
                             const char* action) {
        m_info->setSeverity(severity);
        m_info->setTitle(title);
        m_info->setMessage(message);
        m_info->setAction(action);
        m_info->show();
    };
    if (!m_error.empty())
        show(InfoBar::Severity::Error, "Not saved", m_error, "");
    else if (m_controller->restarting())
        show(InfoBar::Severity::Informational, "Restarting", "The server takes up the new settings.", "");
    else if (m_controller->restartNeeded())
        show(InfoBar::Severity::Warning, "Saved", "The server goes on with its old settings until it is restarted.",
             "Restart now");
    else if (m_justSaved)
        show(InfoBar::Severity::Success, "Saved", "Read by the server as it starts.", "");
    else
        m_info->hide();
    updateGeometry();
}

std::string FormPage::stateText() const
{
    return m_info->isHidden() ? std::string() : m_info->title() + " " + m_info->message();
}

std::string FormPage::stateAction() const
{
    return m_info->isHidden() ? std::string() : m_info->action();
}

void FormPage::clickStateAction()
{
    if (!stateAction().empty())
        m_info->actionClicked.emit();
}

} // namespace nibbler
