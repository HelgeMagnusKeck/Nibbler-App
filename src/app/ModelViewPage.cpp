// The main window's Model view: the model's routed experts at work, token
// by token, from the server's /api/routes (ModelViewPage.h).

#include "ModelViewPage.h"

#include "CardBuilder.h"
#include "PageKit.h"
#include "ServerController.h"
#include "core/utils/Paths.h"
#include "platform/NativeWindow.h"
#include "theme/PlatformStyle.h"
#include "theme/Typography.h"
#include "ui/Layout.h"
#include "ui/Window.h"
#include "widgets/ExpertGrid.h"
#include "widgets/InfoBar.h"
#include "widgets/Label.h"
#include "widgets/PushButton.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace nibbler {

namespace {

// How often the window's state is looked at while the page is on show.
constexpr int kWatchMs = 500;
// The speed's least width, "12,345 tok/s" in Subtitle: the buttons beside
// it keep their place as it changes.
constexpr int kRateWidth = 130;

} // namespace

ModelViewPage::ModelViewPage(ServerController* controller, Widget* parent, std::shared_ptr<RoutesFeed> feed)
    : Widget(parent)
    , m_feed(feed ? std::move(feed) : std::make_shared<RoutesFeed>(controller))
{
    m_activity.setShape(RoutesFeed::kDefaultLayers, RoutesFeed::kDefaultExperts, RoutesFeed::kDefaultTopK);
    const NavigationStyle style = navigationStyle();

    auto* layout = new VBoxLayout(this);
    layout->setContentsMargins(style.pageLeft, style.pageTop, style.pageMargin, 24);
    layout->setSpacing(16);
    layout->addWidget(PageKit::label(this, kTitle, TextStyle::Title));
    layout->addWidget(PageKit::label(this, descriptionText(), TextStyle::Body, TextRole::Secondary, true));

    m_notice = new InfoBar(this);
    m_notice->hide();
    layout->addWidget(m_notice);

    auto* card = new CardPart(this);
    card->setCorners(RoundAll);
    card->setSizePolicy(SizePolicy::Expanding, SizePolicy::Expanding);
    auto* inner = new VBoxLayout(card);
    inner->setContentsMargins(CardBuilder::kSide, 12, CardBuilder::kSide, 12);
    inner->setSpacing(12);

    // The slots' selector at the left, the speed at the right.
    Widget* top = PageKit::row(card, 8);
    m_slotRow = PageKit::row(top, 8);
    top->layout()->addWidget(m_slotRow);
    top->layout()->addWidget(PageKit::stretch(top), 1);
    // The order: learned or by number, and its reset.
    // As the shared order is: the flyout's grid shows it the same way.
    const bool sorted = m_feed->order().sorted();
    m_sortedButton = new PushButton("Sorted", sorted ? PushButton::Kind::Accent : PushButton::Kind::Standard, top);
    m_sortedButton->clicked.connect(this, [this] { setSorted(true); });
    top->layout()->addWidget(m_sortedButton, 0, AlignVCenter);
    m_numberButton = new PushButton("By number", sorted ? PushButton::Kind::Standard : PushButton::Kind::Accent, top);
    m_numberButton->clicked.connect(this, [this] { setSorted(false); });
    top->layout()->addWidget(m_numberButton, 0, AlignVCenter);
    m_resetButton = new PushButton("Reset order", PushButton::Kind::Standard, top);
    m_resetButton->clicked.connect(this, [this] { resetOrder(); });
    top->layout()->addWidget(m_resetButton, 0, AlignVCenter);
    m_pathsButton = new PushButton("Paths", PushButton::Kind::Accent, top);
    m_pathsButton->clicked.connect(this, [this] { setShowPaths(!m_grid->showPaths()); });
    top->layout()->addWidget(m_pathsButton, 0, AlignVCenter);
    m_rateLabel = PageKit::label(top, "", TextStyle::Subtitle);
    m_rateLabel->setAlignment(AlignRight | AlignVCenter);
    m_rateLabel->setMinimumSize(kRateWidth, 0);
    top->layout()->addWidget(m_rateLabel, 0, AlignVCenter);
    top->setMinimumSize(0, 32);
    inner->addWidget(top);

    m_grid = new ExpertGrid(&m_activity, card);
    m_grid->setOrder(&m_feed->order());
    inner->addWidget(m_grid, 1);
    m_line = new TokenLine(&m_activity, card);
    inner->addWidget(m_line);
    // A token traced is meant to be seen: with the paths off it would show
    // nothing (the token marked in the line, the grid without its path).
    m_line->tokenTraced.connect(this, [this] {
        if (!m_grid->showPaths())
            setShowPaths(true);
    });
    layout->addWidget(card, 1);

    m_rateLabel->setText(rateText());
    updateSlots();

    // The feed's answers, while the page asks: the flyout may be asking
    // while the page is away, and a page that does not paint would only
    // pile the tokens up.
    m_feed->received.connect(this, [this](const RoutesReply& reply, double seconds) {
        if (m_wanted)
            showReply(reply, seconds);
    });
    m_watch.setInterval(kWatchMs);
    m_watch.timeout.connect(this, [this] { updatePolling(); });
}

const char* ModelViewPage::descriptionText()
{
    return "Which of the model's routed experts each token goes through, live: in each of its 40 layers the "
           "router picks 8 of 256 experts for every token the server writes. The latest token's experts light up "
           "and fade over a second; at the right, how many different experts each layer used over the last 32 "
           "tokens. The line joins each token's highest-weighted expert from layer to layer: all 8 experts of a "
           "layer work on the token and their outputs are summed, so it shows the router's choices in turn, not a "
           "wire between experts. Each layer's columns are reordered so that experts often used one after the other sit "
           "near each other (By number shows the router's numbering). Point at a token under the grid to trace it; "
           "click to keep it.";
}

void ModelViewPage::setShowPaths(bool show)
{
    m_grid->setShowPaths(show);
    m_pathsButton->setKind(show ? PushButton::Kind::Accent : PushButton::Kind::Standard);
}

void ModelViewPage::setSorted(bool sorted)
{
    m_feed->order().setSorted(sorted);
    m_sortedButton->setKind(sorted ? PushButton::Kind::Accent : PushButton::Kind::Standard);
    m_numberButton->setKind(sorted ? PushButton::Kind::Standard : PushButton::Kind::Accent);
    m_grid->refreshAnimation();
    m_grid->update();
}

void ModelViewPage::resetOrder()
{
    m_feed->resetOrder();
    m_grid->refreshAnimation();
    m_grid->update();
}

void ModelViewPage::setOrderFile(const std::string& path)
{
    m_feed->setOrderFile(path);
    m_grid->update();
}

ModelViewPage::~ModelViewPage()
{
    m_feed->setWanted(this, false);
    m_feed->saveOrder();
}

void ModelViewPage::setEndpoint(int port, const std::string& apiKey)
{
    m_feed->setEndpoint(port, apiKey);
}

void ModelViewPage::showEvent()
{
    m_watch.start();
    updatePolling();
}

void ModelViewPage::hideEvent()
{
    m_watch.stop();
    updatePolling();
    saveOrder();
}

void ModelViewPage::updatePolling()
{
    const Window* top = window();
    const bool wanted = isVisible() && top && top->isWindowVisible() && !NativeWindow::isMinimized(top);
    if (wanted == m_wanted)
        return;
    m_wanted = wanted;
    // The speed from this start's answers, not across the time away.
    m_rate.reset();
    m_feed->setWanted(this, wanted);
    if (!wanted)
        m_rateLabel->setText(rateText());
    m_grid->refreshAnimation();
}

void ModelViewPage::apply(const RoutesReply& reply, double seconds)
{
    m_feed->learn(reply, seconds);
    showReply(reply, seconds);
}

void ModelViewPage::showReply(const RoutesReply& reply, double seconds)
{
    switch (reply.status) {
    case RoutesReply::Status::Ok: {
        m_notice->hide();
        const int topK = reply.topK > 0 ? reply.topK
                       : (m_activity.topK() > 0 ? m_activity.topK() : RoutesFeed::kDefaultTopK);
        m_activity.setShape(reply.layers, reply.experts, topK);
        for (const RouteToken& token : reply.tokens)
            m_activity.push(token);
        m_rate.add(seconds, reply.next);
        break;
    }
    case RoutesReply::Status::Unsupported:
        m_rate.reset();
        showNotice("Expert routes", kUnsupportedText);
        break;
    case RoutesReply::Status::Unreachable:
        m_rate.reset();
        showNotice("The server is not running", "Load the model on Home to watch its experts at work.");
        break;
    case RoutesReply::Status::Invalid:
        m_rate.reset();
        showNotice("Expert routes", "The server's answer could not be read: " + reply.error + ".");
        break;
    }
    m_rateLabel->setText(rateText());
    updateSlots();
    m_grid->refreshAnimation();
    m_grid->update();
}

void ModelViewPage::showNotice(const std::string& title, const std::string& message)
{
    if (m_notice->title() != title)
        m_notice->setTitle(title);
    if (m_notice->message() != message)
        m_notice->setMessage(message);
    m_notice->setSeverity(InfoBar::Severity::Informational);
    m_notice->show();
}

std::string ModelViewPage::rateText() const
{
    char buffer[32];
    std::snprintf(buffer, sizeof buffer, "%.0f tok/s", std::max(0.0, std::round(m_rate.perSecond())));
    return buffer;
}

std::vector<PushButton*> ModelViewPage::slotButtons() const
{
    std::vector<PushButton*> shown;
    if (m_slotRow->isHidden())
        return shown;
    for (PushButton* button : m_slotButtons)
        if (!button->isHidden())
            shown.push_back(button);
    return shown;
}

void ModelViewPage::updateSlots()
{
    std::vector<int> ids { ExpertActivity::kAllSlots };
    const std::vector<int> slots = m_activity.recentSlots();
    ids.insert(ids.end(), slots.begin(), slots.end());
    // A slot chosen stays on offer, seen lately or not.
    const int filter = m_activity.slotFilter();
    if (filter != ExpertActivity::kAllSlots && std::find(slots.begin(), slots.end(), filter) == slots.end())
        ids.push_back(filter);

    // A selector only where there is something to choose between.
    const bool wanted = ids.size() > 2 || filter != ExpertActivity::kAllSlots;
    if (ids != m_slotIds) {
        m_slotIds = ids;
        // The buttons are kept and reused, hidden where there are fewer
        // slots than before.
        while (m_slotButtons.size() < ids.size()) {
            auto* button = new PushButton(m_slotRow);
            const size_t at = m_slotButtons.size();
            button->clicked.connect(this, [this, at] {
                if (at < m_slotIds.size())
                    selectSlot(m_slotIds[at]);
            });
            m_slotRow->layout()->addWidget(button);
            m_slotButtons.push_back(button);
        }
        for (size_t i = 0; i < m_slotButtons.size(); ++i) {
            PushButton* button = m_slotButtons[i];
            if (i < ids.size()) {
                button->setText(ids[i] == ExpertActivity::kAllSlots ? std::string("All")
                                                                    : "Slot " + std::to_string(ids[i]));
                button->show();
            } else {
                button->hide();
            }
        }
    }
    for (size_t i = 0; i < m_slotIds.size() && i < m_slotButtons.size(); ++i)
        m_slotButtons[i]->setKind(m_slotIds[i] == filter ? PushButton::Kind::Accent : PushButton::Kind::Standard);
    m_slotRow->setVisible(wanted);
}

void ModelViewPage::selectSlot(int slot)
{
    m_activity.setSlotFilter(slot);
    updateSlots();
    m_grid->update();
}

} // namespace nibbler
