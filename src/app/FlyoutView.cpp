#include "FlyoutView.h"

#include "DisplayText.h"
#include "PageKit.h"
#include "RoutesFeed.h"
#include "ServerController.h"
#include "core/settings/UiInterfaceSettings.h"
#include "icons/IconEngine.h"
#include "platform/ShellOpen.h"
#include "theme/PlatformStyle.h"
#include "theme/ThemeManager.h"
#include "theme/Typography.h"
#include "ui/Font.h"
#include "ui/Layout.h"
#include "ui/Painter.h"
#include "widgets/ExpertGrid.h"
#include "widgets/InfoBar.h"
#include "widgets/Label.h"
#include "widgets/ProgressBar.h"
#include "widgets/PushButton.h"
#include "widgets/SpeedChart.h"

#include <optional>
#include <vector>

namespace nibbler {

namespace {

// The chart's scales never drop below this many tokens a second, so an
// idle server's trickle stays low on it.
constexpr double kSpeedFloor = 20.0;

} // namespace

// The flyout's foot, on the flyout's own ground: a hairline along its top
// edge, the whole width -- the line between it and what is above, and the
// speed chart's zero, as the chart sits on it -- and under it, side by
// side, the play/stop button, the line with the model's state and the
// address, the gear. While the model loads or unloads, or a setup job
// runs, the progress bar lies along its top edge, over the hairline.
class FlyoutView::Footer : public Widget
{
public:
    using Widget::Widget;

    // The hairline's height, kept clear above the row.
    static constexpr int kRule = 1;

    // Made after the tiles, so that it is drawn over them.
    void makeProgress()
    {
        progress = new ProgressBar(this);
        progress->hide();
        placeProgress();
    }

    ProgressBar* progress = nullptr;

protected:
    void paintEvent(Painter& painter) override
    {
        painter.fillRect(RectF(0.0f, 0.0f, static_cast<float>(width()), static_cast<float>(kRule)),
                         theme().dividerStroke);
    }

    void resizeEvent(const Size& oldSize, const Size& newSize) override
    {
        Widget::resizeEvent(oldSize, newSize);
        placeProgress();
    }

private:
    void placeProgress()
    {
        if (progress)
            progress->setGeometry(Rect(0, 0, width(), progress->sizeHint().height));
    }
};

// A button of the footer: its glyph in the middle of a square of the
// flyout's ground, which a Subtle button's fill lights under the pointer
// and, less, held down. The fill takes the whole square: square at every
// corner but the window's own bottom corner it lies in (`corner`,
// RoundBottomLeft or RoundBottomRight), which it rounds as the window is
// rounded there (OverlayCornerRadius).
class FlyoutView::FooterTile : public Widget
{
public:
    FooterTile(int corner, Widget* parent)
        : Widget(parent)
        , m_corner(corner)
    {
        setSizePolicy(SizePolicy::Fixed, SizePolicy::Fixed);
    }

    Signal<> clicked;

    const IconSpec& icon() const { return m_icon; }
    void setIcon(const IconSpec& icon)
    {
        m_icon = icon;
        update();
    }

protected:
    void paintEvent(Painter& painter) override
    {
        const Theme& t = theme();
        const RectF tile(rect());
        const float radius = static_cast<float>(controlStyle().overlayCornerRadius);
        const bool enabled = isEnabled();
        if (enabled && (m_hovered || m_pressed))
            painter.fillRoundedRect(tile, radius, m_pressed ? t.subtleFillPressed : t.subtleFillHover,
                                    m_corner);
        const int size = m_icon.size;
        IconEngine::paint(painter, Rect((width() - size) / 2, (height() - size) / 2, size, size),
                          m_icon,
                          !enabled  ? t.disabledForegroundColor
                          : m_pressed ? t.secondaryForegroundColor
                                      : t.primaryForegroundColor);
    }

    void enterEvent(const Point& pos) override
    {
        m_hovered = true;
        update();
        Widget::enterEvent(pos);
    }

    void leaveEvent() override
    {
        m_hovered = false;
        m_pressed = false;
        update();
        Widget::leaveEvent();
    }

    void mousePressEvent(MouseEvent& e) override
    {
        if (e.button != MouseButton::Left || !isEnabled()) {
            Widget::mousePressEvent(e);
            return;
        }
        m_pressed = true;
        update();
    }

    void mouseReleaseEvent(MouseEvent& e) override
    {
        if (e.button != MouseButton::Left) {
            Widget::mouseReleaseEvent(e);
            return;
        }
        const bool wasPressed = m_pressed;
        m_pressed = false;
        update();
        // Only a release inside the tile counts.
        if (wasPressed && isEnabled() && rect().contains(e.pos))
            clicked.emit();
    }

private:
    const int m_corner;
    IconSpec m_icon;
    bool m_hovered = false;
    bool m_pressed = false;
};

// A word of the footer's line: drawn in the row's full height and centred
// on its capitals (Painter::drawText), as the glyph buttons beside it are
// on their bounds, so the text and the glyphs share one middle. As a link,
// in the accent's text colour, the accent's own under the pointer, and
// clicked; exactly as wide as its text, so the gaps round it are the
// layout's alone (a Hyperlink PushButton keeps 12 on either side).
class FlyoutView::FooterText : public Widget
{
public:
    FooterText(bool link, Widget* parent)
        : Widget(parent)
        , m_link(link)
    {
        setSizePolicy(SizePolicy::Fixed, SizePolicy::Fixed);
        if (link)
            setCursor(CursorShape::PointingHand);
    }

    Signal<> clicked;

    const std::string& text() const { return m_text; }
    void setText(const std::string& text)
    {
        if (text == m_text)
            return;
        m_text = text;
        updateGeometry();
        update();
    }

    Size sizeHint() const override
    {
        return Size(FontMetrics(Typography::body()).horizontalAdvance(m_text) + 1,
                    quickSettingsStyle().footerButtonSize);
    }

protected:
    void paintEvent(Painter& painter) override
    {
        const Theme& t = theme();
        painter.save();
        painter.setFont(Typography::body());
        painter.setPen(!m_link ? t.primaryForegroundColor
                       : (m_hovered || m_pressed) ? t.primaryAccentColor
                                                  : t.accentTextColor);
        // Centred on its capitals, then a pixel lower.
        painter.drawText(RectF(0.0f, 1.0f, static_cast<float>(width()), static_cast<float>(height())),
                         AlignLeft | AlignVCenter, m_text);
        painter.restore();
    }

    void enterEvent(const Point& pos) override
    {
        m_hovered = true;
        update();
        Widget::enterEvent(pos);
    }

    void leaveEvent() override
    {
        m_hovered = false;
        m_pressed = false;
        update();
        Widget::leaveEvent();
    }

    void mousePressEvent(MouseEvent& e) override
    {
        if (!m_link || e.button != MouseButton::Left) {
            Widget::mousePressEvent(e);
            return;
        }
        m_pressed = true;
        update();
    }

    void mouseReleaseEvent(MouseEvent& e) override
    {
        if (!m_link || e.button != MouseButton::Left) {
            Widget::mouseReleaseEvent(e);
            return;
        }
        const bool wasPressed = m_pressed;
        m_pressed = false;
        update();
        if (wasPressed && rect().contains(e.pos))
            clicked.emit();
    }

private:
    const bool m_link;
    std::string m_text;
    bool m_hovered = false;
    bool m_pressed = false;
};

FlyoutView::FlyoutView(ServerController* controller, Widget* parent, std::shared_ptr<RoutesFeed> feed,
                       UiInterfaceSettings* ui)
    : Widget(parent)
    , m_controller(controller)
    , m_feed(feed ? std::move(feed) : std::make_shared<RoutesFeed>(controller))
    , m_ui(ui)
{
    m_activity.setShape(RoutesFeed::kDefaultLayers, RoutesFeed::kDefaultExperts, RoutesFeed::kDefaultTopK);
    const QuickSettingsStyle style = quickSettingsStyle();

    auto* layout = new VBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    // Above, until the setup is through: what it needs, in a box of its own
    // with the padding round it (arrange() shows it, and sets its foot) ...
    m_upper = PageKit::column(this, controlStyle().spacingLarge);
    m_info = new InfoBar(m_upper);
    m_upper->layout()->addWidget(m_info);
    layout->addWidget(m_upper);

    // ... and the two speeds as one chart of two lines, the whole width and
    // up to the top (or the box), standing on the footer's hairline: the
    // lines take all of it, the texts the padding's insets -- the figures
    // in the top corners and, between the names, whose flyout it is and
    // which version, and under that the model the server runs.
    m_chart = new SpeedChart(this);
    m_chart->setInsets(style.padding, style.paddingTop, style.padding);
    m_chart->setCaptions("Writing", "Reading");
    m_chart->setTitle(std::string("Nibbler ") + APP_VERSION);
    m_chart->setUnit("tok/s");
    m_chart->setFloor(kSpeedFloor);
    m_chart->setCapacity(static_cast<int>(ServerMonitor::kHistory));
    layout->addWidget(m_chart, 1);
    // The experts' grid in the lines' place, the cells alone, in the
    // page's column order; a click on the graph switches between them.
    m_grid = new ExpertGrid(&m_activity);
    m_grid->setCellsOnly(true);
    m_grid->setOrder(&m_feed->order());
    m_chart->setPlotWidget(m_grid);
    m_chart->setPlotClickable(true);
    m_chart->plotClicked.connect(this, [this] { toggleGraph(); });
    m_graph = m_ui && m_ui->flyoutGraph() == UiInterfaceSettings::FlyoutGraphExperts ? Graph::Experts
                                                                                     : Graph::Speeds;
    m_chart->setPlotWidgetShown(m_graph == Graph::Experts);
    // What has gone wrong, over the graph -- the lines or the grid -- in
    // the place they take: the title and its button alone, in the middle.
    m_notice = new InfoBar;
    m_notice->setCentered(true);
    m_chart->setPlotCover(m_notice);
    // The feed's answers while the grid asks; the page may be asking
    // while the flyout is away, and a grid that does not paint would only
    // pile the tokens up. Whatever is not tokens leaves the grid as it is:
    // empty, fading, with nothing said.
    m_feed->received.connect(this, [this](const RoutesReply& reply, double) {
        if (!m_routesWanted || !reply.ok())
            return;
        const int topK = reply.topK > 0 ? reply.topK
                       : (m_activity.topK() > 0 ? m_activity.topK() : RoutesFeed::kDefaultTopK);
        m_activity.setShape(reply.layers, reply.experts, topK);
        for (const RouteToken& token : reply.tokens)
            m_activity.push(token);
        m_grid->refreshAnimation();
        m_grid->update();
    });

    // Below, under the hairline: the button that loads and unloads the
    // model -- a glyph, as the gear is, in the text colour -- at the left;
    // between, what the model is doing and, at its right end, the server's
    // address, a link to its dashboard while it answers; the gear at the
    // right.
    const int tile = style.footerButtonSize;
    m_footer = new Footer(this);
    auto* row = new HBoxLayout(m_footer);
    row->setContentsMargins(0, Footer::kRule, 0, 0);
    row->setSpacing(style.footerGap);
    m_toggle = new FooterTile(RoundBottomLeft, m_footer);
    m_toggle->setFixedSize(tile, tile);
    row->addWidget(m_toggle);
    auto* middle = new Widget(m_footer);
    middle->setFixedHeight(tile);
    auto* line = new HBoxLayout(middle);
    line->setContentsMargins(style.footerTextInset, 0, style.footerTextInset, 0);
    m_footerLine = line;
    line->setSpacing(0);
    m_state = new FooterText(false, middle);
    line->addWidget(m_state, 0, AlignVCenter);
    line->addWidget(PageKit::stretch(middle), 1);
    m_address = new FooterText(true, middle);
    line->addWidget(m_address, 0, AlignVCenter);
    row->addWidget(middle, 1);
    m_settings = new FooterTile(RoundBottomRight, m_footer);
    m_settings->setIcon(IconSpec::svgIcon(":/nibbler/icons/settings.svg", 16));
    m_settings->setFixedSize(tile, tile);
    row->addWidget(m_settings);
    m_footer->makeProgress();
    layout->addWidget(m_footer);

    m_toggle->clicked.connect(this, [this] { m_controller->toggle(); });
    m_address->clicked.connect(this, [this] {
        ShellOpen::openUrl(m_controller->dashboardUrl());
        dismissRequested.emit();
    });
    m_settings->clicked.connect(this, [this] {
        settingsRequested.emit();
        dismissRequested.emit();
    });
    m_info->actionClicked.connect(this, [this] {
        openRequested.emit();
        dismissRequested.emit();
    });
    m_notice->actionClicked.connect(this, [this] {
        openRequested.emit();
        dismissRequested.emit();
    });

    m_controller->statusChanged.connect(this, [this](const ServerStatus&) { refresh(); });
    m_controller->statsUpdated.connect(this, [this](const ServerStats&) { refresh(); });
    m_controller->installationChanged.connect(this, [this] { refresh(); });
    m_controller->kindChanged.connect(this, [this] { refresh(); });
    // The setup's jobs, whichever model's.
    for (Signal<ModelInstallProgress>* job : { &m_controller->modelInstallProgress,
                                               &m_controller->mistralModelProgress,
                                               &m_controller->mistralTrunk4Progress,
                                               &m_controller->cascadeModelProgress,
                                               &m_controller->cascadeDraftProgress })
        job->connect(this, [this](const ModelInstallProgress& p) {
            showInstallProgress(DisplayText::modelPhase(p), DisplayText::modelFraction(p));
        });
    for (Signal<PackageProgress>* job : { &m_controller->serverInstallProgress,
                                          &m_controller->mistralInstallProgress,
                                          &m_controller->cascadeInstallProgress })
        job->connect(this, [this](const PackageProgress& p) {
            showInstallProgress(DisplayText::packagePhase(p), DisplayText::packageFraction(p));
        });
    for (Signal<ModelInstallResult>* job : { &m_controller->modelInstallFinished,
                                             &m_controller->mistralModelFinished,
                                             &m_controller->mistralTrunk4Finished,
                                             &m_controller->cascadeModelFinished,
                                             &m_controller->cascadeDraftFinished })
        job->connect(this, [this](const ModelInstallResult&) { showInstallProgress({}, -1); });
    for (Signal<PackageResult>* job : { &m_controller->serverInstallFinished,
                                        &m_controller->mistralInstallFinished,
                                        &m_controller->cascadeInstallFinished })
        job->connect(this, [this](const PackageResult&) { showInstallProgress({}, -1); });

    refresh();
}

FlyoutView::~FlyoutView()
{
    m_feed->setWanted(this, false);
}

void FlyoutView::setGraph(Graph graph)
{
    if (graph == m_graph)
        return;
    m_graph = graph;
    if (m_ui)
        m_ui->setFlyoutGraph(graph == Graph::Experts ? UiInterfaceSettings::FlyoutGraphExperts
                                                     : UiInterfaceSettings::FlyoutGraphSpeeds);
    m_chart->setPlotWidgetShown(graph == Graph::Experts);
    updateRoutes();
}

void FlyoutView::toggleGraph()
{
    setGraph(m_graph == Graph::Speeds ? Graph::Experts : Graph::Speeds);
}

bool FlyoutView::isPollingRoutes() const
{
    return m_routesWanted && m_feed->isPolling();
}

void FlyoutView::showEvent()
{
    Widget::showEvent();
    updateRoutes();
}

void FlyoutView::hideEvent()
{
    Widget::hideEvent();
    updateRoutes();
}

void FlyoutView::updateRoutes()
{
    if (!m_grid)
        return;
    // Only the Qwen server has routes: the others' graph is the speeds', whatever
    // was chosen for the Qwen server's.
    const bool gridShown = m_graph == Graph::Experts && m_controller->installation().isQwen();
    m_chart->setPlotClickable(m_controller->installation().isQwen());
    m_chart->setPlotWidgetShown(gridShown);
    const bool wanted = gridShown && m_grid->isVisible();
    if (wanted == m_routesWanted)
        return;
    m_routesWanted = wanted;
    if (wanted) {
        // From nothing: what was lit when the flyout went away is long
        // past.
        const int layers = m_activity.layers();
        const int experts = m_activity.experts();
        const int topK = m_activity.topK();
        m_activity = ExpertActivity();
        m_activity.setShape(layers, experts, topK);
    }
    m_feed->setWanted(this, wanted);
    m_grid->refreshAnimation();
}

ProgressBar* FlyoutView::progressBar() const
{
    return m_footer->progress;
}

FlyoutView::FooterShown FlyoutView::footerShown() const
{
    FooterShown shown;
    shown.toggle = !m_toggle->isHidden();
    shown.toggleIcon = m_toggle->icon().svg;
    shown.toggleIconSize = m_toggle->icon().size;
    shown.gearIcon = m_settings->icon().svg;
    shown.gearIconSize = m_settings->icon().size;
    if (m_toggle->minimumSize() == m_settings->minimumSize())
        shown.tileSize = m_toggle->minimumSize();
    shown.state = m_state->text();
    shown.address = !m_address->isHidden();
    shown.addressText = m_address->text();
    shown.model = m_chart->subtitle();
    return shown;
}

void FlyoutView::clickGear()
{
    m_settings->clicked.emit();
}

void FlyoutView::refreshModel()
{
    // The model, not the server: what the user chose. During a switch the
    // one that is coming.
    if (!m_setupDone)
        m_chart->setSubtitle({});
    else if (m_controller->switching())
        m_chart->setSubtitle(std::string("Switching to ") + ServerKinds::modelName(m_controller->switchTarget()));
    else
        m_chart->setSubtitle(ServerKinds::modelName(m_controller->kind()));
}

void FlyoutView::setSetupDone(bool done)
{
    if (m_setupDone == done)
        return;
    m_setupDone = done;
    refresh();
}

void FlyoutView::showInstallProgress(const std::string& what, double fraction)
{
    m_jobText = what;
    m_jobFraction = fraction;
    refresh();
}

void FlyoutView::arrange(bool infoShown, bool chartShown, bool noticeShown)
{
    // The info bar's box has the padding round it; over the chart, its foot
    // and the chart's top inset make the column's usual gap between them,
    // and without the chart the box keeps the padding under it as well.
    const QuickSettingsStyle style = quickSettingsStyle();
    const int foot = chartShown ? controlStyle().spacingLarge - style.paddingTop : style.padding;
    m_upper->layout()->setContentsMargins(style.padding, style.paddingTop, style.padding, foot);
    m_info->setVisible(infoShown);
    m_upper->setVisible(infoShown);
    m_chart->setVisible(chartShown);
    // Over the graph, not in the column: the flyout's height stays.
    m_chart->setPlotCoverShown(chartShown && noticeShown);
    updateRoutes();
}

void FlyoutView::refresh()
{
    const ServerStatus& status = m_controller->status();
    const ServerStats& stats = m_controller->stats();
    const bool setupRunning = m_controller->installing();
    ProgressBar* progress = m_footer->progress;

    // Until the setup is through, the flyout leads to it -- through the
    // info bar's button, which says so; the round one has nothing to play,
    // and there is no server to give an address for.
    refreshModel();
    if (!m_setupDone) {
        m_toggle->hide();
        // No tile at the left, so the text would stand on the window's
        // edge: the padding the info bar above keeps instead.
        const QuickSettingsStyle style = quickSettingsStyle();
        m_footerLine->setContentsMargins(style.padding, 0, style.footerTextInset, 0);
        m_state->setText(setupRunning && !m_jobText.empty() ? m_jobText
                                                            : std::string("Not set up yet"));
        m_address->hide();
        progress->setVisible(setupRunning);
        progress->setIndeterminate(m_jobFraction < 0);
        if (m_jobFraction >= 0)
            progress->setValue(m_jobFraction);
        m_info->setSeverity(InfoBar::Severity::Informational);
        m_info->setTitle(setupRunning ? "Setting up" : "Finish setting up Nibbler");
        m_info->setMessage(setupRunning ? "The setup goes on in Nibbler's window."
                                        : "Install the server and its model to use it.");
        m_info->setAction(setupRunning ? "Show" : "Set up");
        arrange(true, false, false);
        m_footer->update();
        updateGeometry();
        sizeChanged.emit();
        return;
    }

    const int port = m_controller->servingPort();
    const bool active = status.state == ServerState::Starting || status.state == ServerState::Running;
    m_toggle->show();
    {
        const QuickSettingsStyle style = quickSettingsStyle();
        m_footerLine->setContentsMargins(style.footerTextInset, 0, style.footerTextInset, 0);
    }
    m_toggle->setIcon(IconSpec::svgIcon(active ? ":/nibbler/icons/stop.svg" : ":/nibbler/icons/play.svg",
                                        quickSettingsStyle().footerToggleIconSize));
    m_toggle->setEnabled(status.state != ServerState::Stopping
                         && (active || m_controller->canStart()));
    m_state->setText(DisplayText::modelState(status));
    // Only while the server answers: before, the dashboard would not open,
    // and the loading line with its percentage needs the room.
    m_address->setText(DisplayText::serverAddress(port));
    m_address->setVisible(status.state == ServerState::Running);

    const bool moving = status.state == ServerState::Starting || status.state == ServerState::Stopping
                     || m_controller->switching();
    progress->setVisible(moving);
    if (status.state == ServerState::Starting && status.loadProgress >= 0) {
        progress->setIndeterminate(false);
        progress->setValue(status.loadProgress);
    } else {
        progress->setIndeterminate(true);
    }
    m_footer->update();

    // The title alone: the whole of it -- the server's reason and its log's
    // last lines -- is Home's, where the button leads.
    bool noticeShown = true;
    if (status.state == ServerState::Failed) {
        m_notice->setSeverity(InfoBar::Severity::Error);
        m_notice->setTitle("Something went wrong");
        m_notice->setAction("Details");
    } else if (!m_controller->switchError().empty()) {
        m_notice->setSeverity(InfoBar::Severity::Warning);
        m_notice->setTitle("Could not switch");
        m_notice->setAction("Details");
    } else if (!m_controller->installation().ready()) {
        m_notice->setSeverity(InfoBar::Severity::Warning);
        m_notice->setTitle("Something is missing");
        m_notice->setAction("Repair");
    } else {
        noticeShown = false;
    }

    const bool running = status.state == ServerState::Running;
    arrange(false, true, noticeShown);
    m_chart->setValues(running ? DisplayText::tokensPerSecond(stats.writeTokS) : std::string("0.0"),
                       running ? DisplayText::tokensPerSecond(stats.readTokS) : std::string("0.0"));
    m_chart->setSamples(running ? stats.writeHistory : std::vector<std::optional<double>>(),
                        running ? stats.readHistory : std::vector<std::optional<double>>());
    updateGeometry();
    sizeChanged.emit();
}

} // namespace nibbler
