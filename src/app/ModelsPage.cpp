#include "ModelsPage.h"

#include "ModelCards.h"
#include "PageKit.h"
#include "ServerController.h"
#include "ServerNotice.h"
#include "theme/PlatformStyle.h"
#include "ui/Layout.h"
#include "widgets/InfoBar.h"
#include "widgets/ScrollArea.h"

namespace nibbler {

ModelsPage::ModelsPage(ServerController* controller, Window* owner, Widget* parent)
    : Widget(parent)
    , m_controller(controller)
{
    const NavigationStyle style = navigationStyle();
    auto* layout = new VBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    Widget* header = PageKit::column(this, 4);
    header->layout()->setContentsMargins(style.pageLeft, style.pageTop, style.pageMargin, 16);
    header->layout()->addWidget(PageKit::label(header, "Models", TextStyle::Title));
    header->layout()->addWidget(PageKit::label(header, "The server loads and unloads them while it runs.",
                                               TextStyle::Body, TextRole::Secondary, true));
    layout->addWidget(header);

    auto* scroll = new ScrollArea(this);
    auto* page = new Widget;
    auto* column = new VBoxLayout(page);
    column->setContentsMargins(style.pageLeft, 0, style.pageMargin, 24);
    column->setSpacing(16);
    m_info = new InfoBar(page);
    column->addWidget(m_info);
    m_cards = new ModelCards(controller, owner, false, page);
    column->addWidget(m_cards);
    column->addWidget(PageKit::stretch(page), 1);
    scroll->setContent(page);
    layout->addWidget(scroll, 1);

    m_cards->optionsRequested.connect(this, [this](const std::string& model) { optionsRequested.emit(model); });
    m_info->actionClicked.connect(this, [this] {
        if (const auto notice = ServerNotice::of(*m_controller, ServerNotice::Page::Models)) {
            if (notice->act == ServerNotice::Act::Setup)
                setupRequested.emit();
            else
                notice->run(*m_controller);
        }
    });
    m_controller->changed.connect(this, [this] { refresh(); });
    m_controller->statusChanged.connect(this, [this](const ServerStatus&) { refresh(); });
    refresh();
}

void ModelsPage::showEvent()
{
    Widget::showEvent();
    // The facts the memory and the parts for this GPU are told by.
    if (!m_controller->pcFacts())
        m_controller->checkPc();
    m_controller->refreshKernelList();
    // Other programs take memory, too.
    m_controller->askPlans();
}

void ModelsPage::refresh()
{
    ServerNotice::show(ServerNotice::of(*m_controller, ServerNotice::Page::Models), m_info);
    updateGeometry();
}

} // namespace nibbler
