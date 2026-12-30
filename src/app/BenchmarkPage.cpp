// The main window's Benchmark: the tests picked, run against the server on
// this PC, their speeds as figures, a chart and the output (BenchmarkPage.h).

#include "BenchmarkPage.h"

#include "CardBuilder.h"
#include "PageKit.h"
#include "ServerController.h"
#include "theme/PlatformStyle.h"
#include "theme/Typography.h"
#include "ui/Layout.h"
#include "widgets/CheckBox.h"
#include "widgets/ComboBox.h"
#include "widgets/ConsoleView.h"
#include "widgets/InfoBar.h"
#include "widgets/Label.h"
#include "widgets/PushButton.h"
#include "widgets/ScrollArea.h"
#include "widgets/XyChart.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include <string>

namespace nibbler {

namespace {

// Ten times a second: the figures as they change, near enough.
constexpr int kPollMs = 100;
// A group's chart.
constexpr int kChartHeight = 220;
constexpr int kConsoleHeight = 340;
// The least width of a row's figures, so they stand in a column: the
// widest, "12,345 tok/s  peak 13,000", in Body Large.
constexpr int kFigureWidth = 240;
// A test's name, a step over Body so it reads as the row's title above
// its Caption line.
constexpr int kTestNameSize = 16;
// The least width of a figure in a group's header, "12,345" in Subtitle:
// the figures after it keep their place as it changes.
constexpr int kHeadValueWidth = 60;
// A card's header: as tall with a button in it as without, so the Output
// header and the groups' are alike.
constexpr int kHeaderHeight = 52;
// The chart's rates: tokens over the last second, a point every half.
constexpr double kRateWindow = 1.0;
constexpr double kPointEvery = 0.5;

// Parts of a line, the empty ones left out, a dot between the others.
std::string joined(std::initializer_list<std::string> parts)
{
    std::string out;
    for (const std::string& part : parts) {
        if (part.empty())
            continue;
        if (!out.empty())
            out += " · ";
        out += part;
    }
    return out;
}

std::string tokS(double value, int decimals)
{
    return benchmarkFigure(value, decimals) + " tok/s";
}

std::string tokens(int64_t count)
{
    return count >= 0 ? benchmarkFigure(static_cast<double>(count), 0) + " tokens" : std::string();
}

std::string peakOf(double peak)
{
    return peak > 0 ? "peak " + benchmarkFigure(peak, 0) : std::string();
}

std::string ms(double value)
{
    return benchmarkFigure(value, 0) + " ms";
}

int groupIndex(BenchmarkGroup group)
{
    return static_cast<int>(group);
}

// What a group's chart draws: the tokens written, or read, a second.
const char* seriesName(BenchmarkGroup group)
{
    switch (group) {
    case BenchmarkGroup::Writing: return "Writing, tok/s";
    case BenchmarkGroup::Prose: return "Writing prose, tok/s";
    case BenchmarkGroup::Numbered: return "Writing, tok/s";
    case BenchmarkGroup::Reading: return "Prefill, tok/s";
    case BenchmarkGroup::FirstToken:
    case BenchmarkGroup::Agent: return "";
    case BenchmarkGroup::AtOnce: return "All requests together, tok/s";
    }
    return "";
}

const char* groupTitle(BenchmarkGroup group)
{
    switch (group) {
    case BenchmarkGroup::Writing: return "Writing code";
    case BenchmarkGroup::Prose: return "Writing prose";
    case BenchmarkGroup::Numbered: return "Files with line numbers";
    case BenchmarkGroup::Reading: return "Prefill: reading a long prompt";
    case BenchmarkGroup::FirstToken: return "Time to first token";
    case BenchmarkGroup::Agent: return "Agent turns";
    case BenchmarkGroup::AtOnce: return "Several requests at once";
    }
    return "";
}

// "0:42", "1:02:03".
std::string runTime(double seconds)
{
    const long total = std::max(0L, std::lround(seconds));
    char buffer[32];
    if (total < 3600)
        std::snprintf(buffer, sizeof buffer, "%ld:%02ld", total / 60, total % 60);
    else
        std::snprintf(buffer, sizeof buffer, "%ld:%02ld:%02ld", total / 3600, total / 60 % 60, total % 60);
    return buffer;
}

ConsoleView::Tone toneOf(BenchmarkRun::Output::Kind kind)
{
    switch (kind) {
    case BenchmarkRun::Output::Kind::Log: return ConsoleView::Tone::Accent;
    case BenchmarkRun::Output::Kind::Answer: return ConsoleView::Tone::Normal;
    case BenchmarkRun::Output::Kind::Thinking: return ConsoleView::Tone::Quiet;
    case BenchmarkRun::Output::Kind::Result: return ConsoleView::Tone::Success;
    case BenchmarkRun::Output::Kind::Error: return ConsoleView::Tone::Error;
    }
    return ConsoleView::Tone::Normal;
}

// What the test under way has given so far, as its group's figures count
// it; below zero for nothing yet.
double liveMetric(BenchmarkGroup group, const BenchmarkRun::Live& live)
{
    switch (group) {
    case BenchmarkGroup::Writing:
    case BenchmarkGroup::Prose:
    case BenchmarkGroup::Numbered: return live.writePerSecond > 0 ? live.writePerSecond : -1.0;
    case BenchmarkGroup::Reading: return live.readPerSecond > 0 ? live.readPerSecond : -1.0;
    case BenchmarkGroup::AtOnce: return live.together > 0 ? live.together : -1.0;
    case BenchmarkGroup::FirstToken:
    case BenchmarkGroup::Agent: return -1.0;
    }
    return -1.0;
}

// The groups whose cards have a chart and speeds in their header: all but
// the time to first token, a few milliseconds a test, whose rows say it,
// and the agent's turns, a second or two each, whose header has the
// session's figures.
bool charted(BenchmarkGroup group)
{
    return group != BenchmarkGroup::FirstToken && group != BenchmarkGroup::Agent;
}

} // namespace

BenchmarkPage::BenchmarkPage(ServerController* controller, Widget* parent)
    : Widget(parent)
    , m_controller(controller)
{
    const NavigationStyle style = navigationStyle();
    const std::vector<BenchmarkTest>& tests = benchmarkTests();
    m_results.resize(tests.size());
    m_written.resize(tests.size(), 0);
    m_marked.resize(tests.size(), false);

    auto* layout = new VBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_header = PageKit::column(this, 0);
    m_header->layout()->setContentsMargins(style.pageLeft, style.pageTop, style.pageMargin, 16);
    m_header->layout()->addWidget(PageKit::label(m_header, "Benchmark", TextStyle::Title));
    layout->addWidget(m_header);

    m_scroll = new ScrollArea(this);
    m_page = new Widget;
    auto* page = new VBoxLayout(m_page);
    page->setContentsMargins(style.pageLeft, 0, style.pageMargin, 24);
    page->setSpacing(16);
    m_scroll->setContent(m_page);
    layout->addWidget(m_scroll, 1);

    page->addWidget(PageKit::label(m_page,
                                   "Requests as a coding agent sends them, run one after the other: new code, "
                                   "rewrites, edits and tests, long prompts read, an agent's session, and several "
                                   "requests at once.",
                                   TextStyle::Body, TextRole::Secondary, true));

    {
        Widget* line = PageKit::row(m_page, 12);
        line->layout()->addWidget(PageKit::label(line, "Model"), 0, AlignVCenter);
        m_choice = new ComboBox(line);
        line->layout()->addWidget(m_choice, 0, AlignVCenter);
        line->layout()->addWidget(PageKit::stretch(line), 1);
        page->addWidget(line);
        m_choice->activated.connect(this, [this](int index) {
            if (m_run || m_waiting >= 0 || index < 0 || index >= static_cast<int>(m_choices.size()))
                return;
            m_loadError.clear();
            showModel(m_choices[static_cast<size_t>(index)]);
            refresh();
        });
    }

    // Its port follows the settings, so refresh() writes it.
    m_otherHint = PageKit::label(m_page, benchmarkOtherServerHint(m_controller->endpoint().port), TextStyle::Body,
                                 TextRole::Secondary, true);
    page->addWidget(m_otherHint);

    m_info = new InfoBar(m_page);
    page->addWidget(m_info);

    // How far the run is; the test under way's row fills as it goes.
    m_state = PageKit::label(m_page, "", TextStyle::Body, TextRole::Secondary);
    page->addWidget(m_state);

    // What the requests write, as it streams.
    {
        CardBuilder card(m_page);
        ExpanderHeader* head = card.expander(Margins { CardBuilder::kSide, 10, 8, 10 });
        head->setMinimumSize(0, kHeaderHeight);
        head->layout()->addWidget(PageKit::label(head, "Output", TextStyle::Subtitle), 1, AlignVCenter);
        CardPart* part = card.add(false, Margins { CardBuilder::kSide, 12, CardBuilder::kSide, 16 }, 0);
        m_console = new ConsoleView(part);
        m_console->setFixedHeight(kConsoleHeight);
        m_console->append("Pick tests in a group below, then its Start: each request's answer streams "
                          "here, the first one's of a test with several.\n",
                          ConsoleView::Tone::Quiet);
        part->layout()->addWidget(m_console);
        page->addWidget(card.finish());
    }

    // The tests, a card for each group.
    m_rows.resize(tests.size());
    // A description under the name, where the name starts: after the mark.
    const int markIndent = controlStyle().checkBoxSize + controlStyle().toggleTextGap;
    for (const BenchmarkGroup group : { BenchmarkGroup::Writing, BenchmarkGroup::Prose, BenchmarkGroup::Numbered,
                                     BenchmarkGroup::Reading, BenchmarkGroup::FirstToken, BenchmarkGroup::Agent,
                                     BenchmarkGroup::AtOnce }) {
        CardBuilder card(m_page);
        Group& g = m_groups[static_cast<size_t>(groupIndex(group))];
        // The header: the group's name, its speed now in red while it runs,
        // its tests' average and peak, and at the right its button; a click
        // on the rest of it closes the card down to it.
        ExpanderHeader* head = card.expander(Margins { CardBuilder::kSide, 10, 8, 10 });
        head->setMinimumSize(0, kHeaderHeight);
        g.head = head;
        head->layout()->setSpacing(28);
        // The group's name on its check box, which picks or clears all its
        // tests; a click on it is the box's, not the header's.
        g.all = new CheckBox(groupTitle(group), head);
        g.all->setFont(Typography::subtitle());
        g.all->setChecked(true);
        head->layout()->addWidget(g.all, 0, AlignVCenter);
        head->addControl(g.all);
        // A figure: the value large, and what it is on one line after it,
        // on the value's baseline. Centred in the same line height, Body's
        // text sits 2 px above Subtitle's; at the bottom of a line 2 px
        // short of Subtitle's, it sits on it.
        const int baselineLine = Typography::lineHeight(TextStyle::Subtitle) - 2;
        auto headFigure = [head, baselineLine](TextRole role, const std::string& what) {
            HeadFigure f;
            f.box = PageKit::row(head, 8);
            f.value = PageKit::label(f.box, "", TextStyle::Subtitle, role);
            f.value->setMinimumSize(kHeadValueWidth, 0);
            f.value->setAlignment(AlignRight | AlignVCenter);
            f.box->layout()->addWidget(f.value, 0, AlignTop);
            Label* line = PageKit::label(f.box, what, TextStyle::Body, TextRole::Secondary);
            line->setFixedHeight(baselineLine);
            line->setAlignment(AlignLeft | AlignBottom);
            f.box->layout()->addWidget(line, 0, AlignTop);
            f.box->setVisible(false);
            head->layout()->addWidget(f.box, 0, AlignVCenter);
            return f;
        };
        // The group's title says what they measure. The agent's turns: the
        // mean first token of the steps that go on from the one before, and
        // the whole session's time.
        const bool agent = group == BenchmarkGroup::Agent;
        g.now = headFigure(TextRole::Critical, "tok/s");
        g.average = headFigure(TextRole::Primary, agent ? "ms to the first token, later steps" : "average tok/s");
        g.peak = headFigure(TextRole::Primary, agent ? "s the session" : "peak tok/s");
        head->layout()->addWidget(PageKit::stretch(head), 1);
        g.button = new PushButton("Start", PushButton::Kind::Standard, head);
        g.button->setIcon(":/nibbler/icons/play.svg");
        head->layout()->addWidget(g.button, 0, AlignVCenter);
        head->addControl(g.button);
        // The group's speed over its tests.
        if (charted(group)) {
            CardPart* plot = card.add(false, Margins { CardBuilder::kSide, 12, CardBuilder::kSide, 12 }, 0);
            g.chart = new XyChart(plot);
            g.chart->setFixedHeight(kChartHeight);
            g.series = g.chart->addSeries(seriesName(group), XyChart::Scale::Left,
                                          group == BenchmarkGroup::Reading ? XyChart::Tint::Reading
                                                                           : XyChart::Tint::Writing);
            g.chart->setScaleFloor(XyChart::Scale::Left, group == BenchmarkGroup::Reading ? 1000.0 : 100.0);
            g.chart->setMinimumSpan(30.0);
            g.chart->setPlaceholder("The speed shows here as these tests run.");
            plot->layout()->addWidget(g.chart);
        }
        for (size_t i = 0; i < tests.size(); ++i) {
            if (tests[i].group != group)
                continue;
            CardPart* part = card.add(true, Margins { CardBuilder::kSide, 6, CardBuilder::kSide, 10 },
                                      CardBuilder::kTallRowHeight);
            part->layout()->setSpacing(24);
            Row& row = m_rows[i];
            row.part = part;
            // At the left the check box with the test's name, and under the
            // name what the test asks for.
            Widget* texts = PageKit::column(part, 0);
            row.check = new CheckBox(tests[i].name, texts);
            row.check->setFont(Font(kTestNameSize));
            row.check->setChecked(true);
            texts->layout()->addWidget(row.check);
            Widget* line = PageKit::row(texts, 0);
            line->layout()->setContentsMargins(markIndent, 0, 0, 0);
            line->layout()->addWidget(
                PageKit::label(line, tests[i].description, TextStyle::Caption, TextRole::Secondary, true), 1);
            texts->layout()->addWidget(line);
            part->layout()->addWidget(texts, 1, AlignVCenter);
            // At the right what it gave with its peak after it, and the
            // rest under them.
            Widget* results = PageKit::column(part, 2);
            results->setMinimumSize(kFigureWidth, 0);
            Widget* top = PageKit::row(results, 10);
            top->layout()->addWidget(PageKit::stretch(top), 1);
            row.figure = PageKit::label(top, "", TextStyle::BodyLarge);
            top->layout()->addWidget(row.figure, 0, AlignVCenter);
            row.peak = PageKit::label(top, "", TextStyle::BodyLarge, TextRole::Secondary);
            top->layout()->addWidget(row.peak, 0, AlignVCenter);
            results->layout()->addWidget(top);
            row.detail = PageKit::label(results, "", TextStyle::Caption, TextRole::Secondary);
            row.detail->setAlignment(AlignRight | AlignVCenter);
            results->layout()->addWidget(row.detail);
            part->layout()->addWidget(results, 0, AlignVCenter);
            row.check->toggled.connect(this, [this](bool) {
                if (!m_syncing)
                    refresh();
            });
        }
        const int gi = groupIndex(group);
        g.all->toggled.connect(this, [this, gi](bool on) {
            if (m_syncing)
                return;
            m_syncing = true;
            const std::vector<BenchmarkTest>& all = benchmarkTests();
            for (size_t i = 0; i < all.size(); ++i)
                if (groupIndex(all[i].group) == gi)
                    m_rows[i].check->setChecked(on);
            m_syncing = false;
            refresh();
        });
        page->addWidget(card.finish());
    }
    page->addWidget(PageKit::stretch(m_page), 1);

    m_timer.setInterval(kPollMs);
    m_timer.timeout.connect(this, [this] { poll(); });
    // A group's button starts its tests, or stops the run under way.
    auto press = [this](int group) {
        if (m_run) {
            m_stopping = true;
            m_run->stop();
            refresh();
        } else if (m_waiting >= 0) {
            m_waiting = -1;
            refresh();
        } else {
            start(group);
        }
    };
    for (size_t g = 0; g < m_groups.size(); ++g)
        m_groups[g].button->clicked.connect(this, [press, g] { press(static_cast<int>(g)); });
    m_controller->statusChanged.connect(this, [this](const ServerStatus&) {
        takeUpWaiting();
        refresh();
    });
    m_controller->statsUpdated.connect(this, [this](const ServerStats&) {
        takeUpWaiting();
        if (!m_run)
            refresh();
    });
    m_controller->modelsChanged.connect(this, [this] {
        takeUpWaiting();
        refresh();
    });
    m_controller->changed.connect(this, [this] { refresh(); });
    m_controller->plansChanged.connect(this, [this] { refresh(); });
    m_probeTimer.setInterval(3000);
    m_probeTimer.timeout.connect(this, [this] { probe(); });
    m_probeTimer.start();

    updateSummary();
    probe();
    refresh();
}

BenchmarkPage::~BenchmarkPage()
{
    m_probeTimer.stop();
    if (m_probe.joinable())
        m_probe.join();
    m_timer.stop();
    // BenchmarkRun's own end breaks off the request under way and waits.
    m_run.reset();
}

void BenchmarkPage::start(int group)
{
    const std::vector<BenchmarkTest>& tests = benchmarkTests();
    std::vector<int> picked;
    for (size_t i = 0; i < tests.size(); ++i)
        if (m_rows[i].check->isChecked() && offered(i) && groupIndex(tests[i].group) == group)
            picked.push_back(static_cast<int>(i));
    if (picked.empty())
        return;
    if (!measurable()) {
        if (!loadable())
            return;
        // Loaded first; takeUpWaiting() goes on from there.
        m_loadError.clear();
        m_waiting = group;
        m_controller->load(m_model);
        refresh();
        return;
    }
    m_tests = std::move(picked);

    // A run of its own: the groups it runs start their charts again; what
    // the tests not run gave stays, with their groups' charts.
    for (size_t g = 0; g < m_groups.size(); ++g) {
        if (inRun(static_cast<int>(g))) {
            if (m_groups[g].chart)
                m_groups[g].chart->clearPoints();
            m_groups[g].start = -1.0;
            m_groups[g].highest = -1.0;
        }
        showCurrent(static_cast<int>(g), -1.0);
    }
    for (const int index : m_tests) {
        m_results[static_cast<size_t>(index)].reset();
        m_rows[static_cast<size_t>(index)].detail->setText("");
        m_rows[static_cast<size_t>(index)].peak->setText("");
        m_rows[static_cast<size_t>(index)].figure->setTextRole(TextRole::Tertiary);
        m_rows[static_cast<size_t>(index)].figure->setText("Waiting");
    }
    std::fill(m_marked.begin(), m_marked.end(), false);
    m_chartGroup = -1;
    m_history.clear();
    m_lastPoint = -1.0;
    m_done = 0;
    m_current = -1;
    m_liveIndex = -1;
    m_elapsed = 0.0;
    m_stopping = false;
    m_console->clear();
    updateSummary();

    m_run = std::make_unique<BenchmarkRun>(m_controller->endpoint(), m_model, m_tests);
    m_timer.start();
    refresh();
}

void BenchmarkPage::poll()
{
    if (!m_run)
        return;
    BenchmarkRun::Update u = m_run->take();
    for (const BenchmarkRun::Output& out : u.output)
        m_console->append(out.text, toneOf(out.kind));
    for (const auto& [index, result] : u.results) {
        const size_t i = static_cast<size_t>(index);
        // A test skipped never ran: no marker on its chart.
        if (result.status != BenchmarkResult::Status::Skipped)
            markStart(index, result.started);
        m_results[i] = result;
        ++m_done;
        showResult(index);
        // What a request of it wrote: how far along it is, the next time.
        const int requests = std::max(1, benchmarkTests()[i].requests);
        if (result.status == BenchmarkResult::Status::Ok && result.outputTokens > 0)
            m_written[i] = result.outputTokens / requests;
        // Its card goes back to the average, which has it now.
        if (index == m_liveIndex)
            m_liveIndex = -1;
    }
    m_current = u.current;
    if (m_current >= 0) {
        markStart(m_current, u.currentStart);
        m_liveIndex = m_current;
        m_live = u.live;
        showLive();
    }
    showProgress(m_current);
    updateSummary();
    m_elapsed = u.totals.seconds;
    addReadSteps(u.readSteps);
    addChartPoint(u.totals);
    if (u.finished)
        finish();
    else
        refresh();
}

void BenchmarkPage::addChartPoint(const BenchmarkRun::Totals& totals)
{
    m_history.push_back(totals);
    // The latest moment at least a window before: the rates' start.
    while (m_history.size() > 2 && m_history[1].seconds <= totals.seconds - kRateWindow)
        m_history.pop_front();
    if (m_chartGroup < 0 || !m_groups[static_cast<size_t>(m_chartGroup)].chart)
        return;
    const BenchmarkRun::Totals& from = m_history.front();
    const double span = totals.seconds - from.seconds;
    // Reading: the server's last step, while a prompt is read; its steps
    // come about a second apart, and a window of its own would catch one
    // or none. Writing: the tokens of the last second.
    Group& g = m_groups[static_cast<size_t>(m_chartGroup)];
    double rate = -1.0;
    if (m_chartGroup == groupIndex(BenchmarkGroup::Reading)) {
        if (m_current >= 0 && benchmarkTests()[static_cast<size_t>(m_current)].group == BenchmarkGroup::Reading
            && m_live.readStep > 0) {
            rate = m_live.readStep;
            g.highest = std::max(g.highest, rate);
        }
    } else if (span >= kPointEvery) {
        rate = static_cast<double>(totals.written - from.written) / span;
        // Over a whole second, the speed now is a peak's candidate: the
        // header's peak is never under it.
        if (span >= kRateWindow)
            g.highest = std::max(g.highest, rate);
    }
    if (rate < 0)
        return;
    // The header's figure at every poll, as the rows' are. The chart's
    // point: writing, one every half second; reading's come from the run
    // (addReadSteps()).
    showCurrent(m_chartGroup, rate);
    if (m_chartGroup == groupIndex(BenchmarkGroup::Reading) || totals.seconds - m_lastPoint < kPointEvery)
        return;
    m_lastPoint = totals.seconds;
    g.chart->addPoint(g.series, std::max(0.0, totals.seconds - g.start), rate);
}

void BenchmarkPage::addReadSteps(const std::vector<std::pair<double, double>>& steps)
{
    // Every step of every reading test, at the moment the run took it: a
    // test shorter than a poll, or the step at a prompt's end, which the
    // answer follows at once, is there as well.
    Group& g = m_groups[static_cast<size_t>(groupIndex(BenchmarkGroup::Reading))];
    if (g.start < 0)
        return;
    for (const auto& [at, rate] : steps) {
        g.chart->addPoint(g.series, std::max(0.0, at - g.start), rate);
        g.highest = std::max(g.highest, rate);
    }
}

void BenchmarkPage::markStart(int index, double at)
{
    const size_t i = static_cast<size_t>(index);
    const BenchmarkTest& t = benchmarkTests()[i];
    // The group before stops: its speed now goes.
    if (m_chartGroup >= 0 && m_chartGroup != groupIndex(t.group))
        showCurrent(m_chartGroup, -1.0);
    m_chartGroup = groupIndex(t.group);
    Group& g = m_groups[static_cast<size_t>(m_chartGroup)];
    if (g.start < 0)
        g.start = at;
    if (m_marked[i])
        return;
    m_marked[i] = true;
    if (g.chart)
        g.chart->addMarker(at - g.start, t.name);
}

bool BenchmarkPage::offered(size_t index) const
{
    // As loaded, else as planned; another engine is asked everything.
    int64_t context = 0;
    int slots = 0;
    if (const ServerModel* loaded = m_controller->model(m_model); loaded && loaded->context > 0) {
        context = loaded->context;
        slots = loaded->slots;
    } else if (const ModelPlan* plan = m_controller->plan(m_model)) {
        context = plan->context;
        slots = plan->slots;
    }
    return benchmarkShown(benchmarkTests()[index], slots, static_cast<int>(context));
}

bool BenchmarkPage::inRun(int group) const
{
    const std::vector<BenchmarkTest>& tests = benchmarkTests();
    return std::any_of(m_tests.begin(), m_tests.end(), [&](int index) {
        return groupIndex(tests[static_cast<size_t>(index)].group) == group;
    });
}

void BenchmarkPage::showCurrent(int group, double perSecond)
{
    showHeadFigure(m_groups[static_cast<size_t>(group)].now, perSecond, 0);
}

void BenchmarkPage::showHeadFigure(HeadFigure& figure, double perSecond, int decimals)
{
    if (perSecond < 0) {
        figure.box->setVisible(false);
        figure.value->setText("");
        return;
    }
    figure.value->setText(benchmarkFigure(perSecond, decimals));
    figure.box->setVisible(true);
}

void BenchmarkPage::showProgress(int index)
{
    if (index != m_progressRow && m_progressRow >= 0)
        m_rows[static_cast<size_t>(m_progressRow)].part->setProgress(-1.0);
    m_progressRow = index;
    if (index < 0)
        return;
    // Reading and the first token: the prompt read, as the server reports
    // it. Writing: the tokens written, of what the test wrote the last time it ran, or of
    // what it writes as a rule.
    const size_t i = static_cast<size_t>(index);
    const BenchmarkTest& t = benchmarkTests()[i];
    double progress = 0.0;
    if (t.group == BenchmarkGroup::Reading || t.group == BenchmarkGroup::FirstToken) {
        progress = std::max(0.0, m_live.readFraction);
    } else {
        const int64_t each = m_written[i] > 0 ? m_written[i] : t.expectedTokens;
        const double expected = static_cast<double>(each) * std::max(1, t.requests);
        if (expected > 0)
            progress = static_cast<double>(m_live.outputTokens) / expected;
    }
    m_rows[i].part->setProgress(progress);
}

void BenchmarkPage::finish()
{
    m_timer.stop();
    m_run.reset();
    m_liveIndex = -1;
    showProgress(-1);
    for (size_t g = 0; g < m_groups.size(); ++g) {
        showCurrent(static_cast<int>(g), -1.0);
        // The run is over: each chart's line reaches its right edge.
        if (m_groups[g].chart)
            m_groups[g].chart->setFitToPoints(true);
    }
    updateSummary();
    // Tests the run never came to.
    for (const int index : m_tests) {
        if (!m_results[static_cast<size_t>(index)]) {
            m_rows[static_cast<size_t>(index)].figure->setTextRole(TextRole::Tertiary);
            m_rows[static_cast<size_t>(index)].figure->setText("Not run");
            m_rows[static_cast<size_t>(index)].peak->setText("");
        }
    }
    refresh();
}

void BenchmarkPage::showResult(int index)
{
    const size_t i = static_cast<size_t>(index);
    const BenchmarkTest& t = benchmarkTests()[i];
    const BenchmarkResult& r = *m_results[i];
    Row& row = m_rows[i];
    row.peak->setText("");
    if (r.status == BenchmarkResult::Status::Stopped) {
        row.figure->setTextRole(TextRole::Tertiary);
        row.figure->setText("Stopped");
        row.detail->setText("");
        return;
    }
    if (r.status == BenchmarkResult::Status::Error) {
        row.figure->setTextRole(TextRole::Critical);
        row.figure->setText("Failed");
        row.detail->setText(r.error);
        return;
    }
    if (r.status == BenchmarkResult::Status::Skipped) {
        row.figure->setTextRole(TextRole::Tertiary);
        row.figure->setText("Skipped");
        row.detail->setText(r.error);
        return;
    }
    const std::string seconds = benchmarkFigure(r.seconds, 1) + " s";
    std::string detail;
    std::string figure;
    std::string beside;
    switch (t.group) {
    case BenchmarkGroup::Writing:
    case BenchmarkGroup::Prose:
    case BenchmarkGroup::Numbered:
        figure = tokS(r.writePerSecond, 1);
        detail = joined({ tokens(r.outputTokens),
                          r.accepted >= 0 ? benchmarkFigure(100.0 * r.accepted, 0) + "% of drafts taken" : "",
                          seconds });
        break;
    case BenchmarkGroup::FirstToken:
        figure = ms(r.firstTokenMs);
        if (!t.prompts.empty()) {
            // Each prompt's, shortest first, as they were sent.
            std::string each;
            for (const double one : r.firstTokens)
                each += (each.empty() ? "" : " · ") + benchmarkFigure(one, 0);
            beside = "median";
            detail = joined({ each + " ms, shortest first", seconds });
        } else if (!t.nextTurn.empty()) {
            detail = joined({ r.cachedTokens > 0
                                  ? benchmarkFigure(static_cast<double>(r.cachedTokens), 0) + " tokens from the cache"
                                  : std::string(),
                              r.promptTokens >= 0 ? tokens(r.promptTokens) + " read" : std::string(),
                              r.firstTokens.size() == 2 ? "the first turn " + ms(r.firstTokens[0]) : std::string() });
        } else {
            detail = joined({ r.promptTokens >= 0 ? tokens(r.promptTokens) + " read" : std::string(),
                              r.readPerSecond > 0 && r.promptTokens >= 1000 ? tokS(r.readPerSecond, 0) : std::string(),
                              seconds });
        }
        break;
    case BenchmarkGroup::Agent:
        // The first token, the writing speed beside it; what it read and
        // what the cache gave, what it wrote, and the step's whole time.
        figure = ms(r.firstTokenMs);
        beside = r.writePerSecond > 0 ? tokS(r.writePerSecond, 1) : std::string();
        detail = joined({ r.promptTokens >= 0 ? tokens(r.promptTokens) + " read" : std::string(),
                          r.cachedTokens >= 0 ? benchmarkFigure(static_cast<double>(r.cachedTokens), 0) + " from the cache"
                                              : std::string(),
                          r.outputTokens >= 0 ? benchmarkFigure(static_cast<double>(r.outputTokens), 0) + " written"
                                              : std::string(),
                          r.accepted >= 0 ? benchmarkFigure(100.0 * r.accepted, 0) + "% of drafts taken" : "",
                          seconds });
        break;
    case BenchmarkGroup::Reading:
        figure = tokS(r.readPerSecond, 0);
        detail = joined({ tokens(r.promptTokens), seconds });
        break;
    case BenchmarkGroup::AtOnce:
        figure = tokS(r.together, 0);
        detail = joined({ r.writePerSecond > 0 ? benchmarkFigure(r.writePerSecond, 1) + " each" : "",
                          tokens(r.outputTokens), seconds });
        break;
    }
    row.figure->setTextRole(TextRole::Primary);
    row.figure->setText(figure);
    const bool ownBeside = t.group == BenchmarkGroup::FirstToken || t.group == BenchmarkGroup::Agent;
    row.peak->setText(ownBeside ? beside : peakOf(r.peak > 0 ? benchmarkPeak(t, r) : r.peak));
    row.detail->setText(detail);
}

void BenchmarkPage::showLive()
{
    const BenchmarkTest& t = benchmarkTests()[static_cast<size_t>(m_liveIndex)];
    const BenchmarkRun::Live& l = m_live;
    Row& row = m_rows[static_cast<size_t>(m_liveIndex)];
    const std::string seconds = benchmarkFigure(l.seconds, 1) + " s";
    std::string figure = "Starting";
    std::string detail;
    switch (t.group) {
    case BenchmarkGroup::Writing:
    case BenchmarkGroup::Prose:
    case BenchmarkGroup::Numbered:
        if (l.writePerSecond > 0)
            figure = tokS(l.writePerSecond, 1);
        detail = joined({ l.outputTokens > 0 ? tokens(l.outputTokens) : "", seconds });
        break;
    case BenchmarkGroup::FirstToken:
        // No seconds ticking, as for the reads: every change of the page is
        // frames on the GPU whose first token is measured.
        figure = "Measuring";
        detail = l.promptTokens > 0 ? tokens(l.promptTokens) + " read" : std::string();
        break;
    case BenchmarkGroup::Agent:
        // Still until the first token, as above; then the writing figures.
        if (l.outputTokens <= 0) {
            figure = "Measuring";
            break;
        }
        if (l.writePerSecond > 0)
            figure = tokS(l.writePerSecond, 1);
        detail = joined({ tokens(l.outputTokens), seconds });
        break;
    case BenchmarkGroup::Reading:
        if (l.readPerSecond > 0) {
            figure = tokS(l.readPerSecond, 0);
        } else if (l.silentRead) {
            // Another engine tells nothing while it reads (TensorFold sends
            // only keepalives, even asked for progress): what it does and
            // for how long, in whole seconds -- a change a second, as
            // Nibbler's steps are.
            figure = "Reading";
            detail = benchmarkFigure(l.seconds, 0) + " s, its speed when it answers";
            break;
        }
        // No seconds ticking here: the reading figures change at the
        // server's steps only, and each change of the page is frames on
        // the GPU that reads the prompt.
        detail = l.promptTokens > 0 ? tokens(l.promptTokens) + " read" : std::string();
        break;
    case BenchmarkGroup::AtOnce:
        if (l.together > 0)
            figure = tokS(l.together, 0);
        detail = joined({ l.writePerSecond > 0 ? benchmarkFigure(l.writePerSecond, 1) + " each" : "",
                          l.outputTokens > 0 ? tokens(l.outputTokens) : "", seconds });
        break;
    }
    row.figure->setTextRole(TextRole::Accent);
    row.figure->setText(figure);
    const bool noPeak = t.group == BenchmarkGroup::FirstToken || t.group == BenchmarkGroup::Agent;
    row.peak->setText(noPeak ? std::string() : peakOf(l.peak));
    row.detail->setText(detail);
}

void BenchmarkPage::updateSummary()
{
    // Each group's average and peak: of its tests done, and of the one
    // under way as it goes, so they move as the speed now does.
    const std::vector<BenchmarkTest>& tests = benchmarkTests();
    // Each group's own: the prose average does not join the coding one.
    std::array<double, kGroups> sums {};
    std::array<int, kGroups> counts {};
    std::array<double, kGroups> peaks;
    peaks.fill(-1.0);
    // At once, the average is the same request's alone, as in runs before the
    // different requests came: those rows show their own figures.
    const auto averaged = [](const BenchmarkTest& t) {
        return t.group != BenchmarkGroup::AtOnce || t.prompts.empty();
    };
    for (size_t i = 0; i < tests.size(); ++i) {
        if (!m_results[i] || m_results[i]->status != BenchmarkResult::Status::Ok)
            continue;
        const size_t g = static_cast<size_t>(groupIndex(tests[i].group));
        peaks[g] = std::max(peaks[g], benchmarkPeak(tests[i], *m_results[i]));
        const double metric = benchmarkMetric(tests[i], *m_results[i]);
        if (metric < 0 || !averaged(tests[i]))
            continue;
        sums[g] += metric;
        ++counts[g];
    }
    if (m_run && m_liveIndex >= 0) {
        const BenchmarkGroup group = tests[static_cast<size_t>(m_liveIndex)].group;
        const size_t g = static_cast<size_t>(groupIndex(group));
        peaks[g] = std::max(peaks[g], m_live.peak);
        const double live = liveMetric(group, m_live);
        if (live > 0 && averaged(tests[static_cast<size_t>(m_liveIndex)])) {
            sums[g] += live;
            ++counts[g];
        }
    }
    for (size_t g = 0; g < m_groups.size(); ++g) {
        // The time to first token has its figures in its rows only.
        if (g == static_cast<size_t>(groupIndex(BenchmarkGroup::FirstToken)))
            continue;
        if (g == static_cast<size_t>(groupIndex(BenchmarkGroup::Agent))) {
            showAgentSummary();
            continue;
        }
        const bool writes = g == static_cast<size_t>(groupIndex(BenchmarkGroup::Writing))
                            || g == static_cast<size_t>(groupIndex(BenchmarkGroup::Prose))
                            || g == static_cast<size_t>(groupIndex(BenchmarkGroup::Numbered));
        const int decimals = writes ? 1 : 0;
        const double peak = std::max(peaks[g], m_groups[g].highest);
        showHeadFigure(m_groups[g].average, counts[g] ? sums[g] / counts[g] : -1.0, decimals);
        showHeadFigure(m_groups[g].peak, peak > 0 ? peak : -1.0, 0);
    }
}

void BenchmarkPage::showAgentSummary()
{
    // The steps after the first go on from the one before in the server's
    // cache: their first tokens' mean is what an agent's user waits for at
    // every turn. The session: all the steps' times, as far as it got.
    const std::vector<BenchmarkTest>& tests = benchmarkTests();
    double firstTokens = 0.0;
    int later = 0;
    double session = 0.0;
    bool any = false;
    for (size_t i = 0; i < tests.size(); ++i) {
        if (tests[i].group != BenchmarkGroup::Agent || !m_results[i]
            || m_results[i]->status != BenchmarkResult::Status::Ok)
            continue;
        session += m_results[i]->seconds;
        any = true;
        if (tests[i].agentStep > 0 && m_results[i]->firstTokenMs >= 0) {
            firstTokens += m_results[i]->firstTokenMs;
            ++later;
        }
    }
    Group& g = m_groups[static_cast<size_t>(groupIndex(BenchmarkGroup::Agent))];
    showHeadFigure(g.average, later > 0 ? firstTokens / later : -1.0, 0);
    showHeadFigure(g.peak, any ? session : -1.0, 1);
}

void BenchmarkPage::refreshModels()
{
    // Another engine on the port stands in for them all.
    std::vector<std::string> names;
    std::vector<std::string> titles;
    if (m_otherShown) {
        names.push_back("");
        titles.push_back("The other server on the port");
    } else {
        for (const ModelEntry& entry : m_controller->settings().models) {
            names.push_back(entry.name);
            titles.push_back(m_controller->modelTitle(entry.name));
        }
    }
    if (m_run || m_waiting >= 0)
        return;
    if (titles != m_choice->items())
        m_choice->setItems(titles);
    m_choices = std::move(names);
    auto at = std::find(m_choices.begin(), m_choices.end(), m_model);
    if (at == m_choices.end()) {
        // The one loaded, else the default.
        const ServerModel* current = m_controller->currentModel();
        at = std::find(m_choices.begin(), m_choices.end(), current ? current->id : m_controller->settings().defaultName());
        showModel(at == m_choices.end() ? std::string() : *at);
    }
    m_choice->setCurrentIndex(at == m_choices.end() ? -1 : static_cast<int>(at - m_choices.begin()));
}

void BenchmarkPage::showModel(const std::string& model)
{
    if (m_run || model == m_model)
        return;
    Kept& out = m_kept[m_model];
    out.results = m_results;
    out.written = m_written;
    out.tests = m_tests;
    out.done = m_done;
    out.elapsed = m_elapsed;
    for (size_t g = 0; g < m_groups.size(); ++g) {
        out.highest[g] = m_groups[g].highest;
        if (m_groups[g].chart)
            out.charts[g] = m_groups[g].chart->data();
    }

    m_model = model;
    if (!m_kept.contains(model)) {
        Kept& fresh = m_kept[model];
        fresh.results.resize(m_results.size());
        fresh.written.resize(m_written.size(), 0);
        fresh.highest.fill(-1.0);
    }
    const Kept* kept = &m_kept[model];
    m_results = kept->results;
    m_written = kept->written;
    m_tests = kept->tests;
    m_done = kept->done;
    m_elapsed = kept->elapsed;
    for (size_t g = 0; g < m_groups.size(); ++g) {
        m_groups[g].highest = kept->highest[g];
        if (m_groups[g].chart)
            m_groups[g].chart->setData(kept->charts[g]);
    }
    for (size_t i = 0; i < m_rows.size(); ++i) {
        if (m_results[i]) {
            showResult(static_cast<int>(i));
            continue;
        }
        m_rows[i].figure->setText("");
        m_rows[i].peak->setText("");
        m_rows[i].detail->setText("");
    }
    m_current = -1;
    updateSummary();
}

bool BenchmarkPage::measurable() const
{
    if (m_otherShown)
        return true;
    const ServerModel* its = m_controller->model(m_model);
    return its && its->state == ServerModel::State::Loaded;
}

bool BenchmarkPage::loadable() const
{
    return !m_model.empty() && m_controller->canLoad();
}

void BenchmarkPage::takeUpWaiting()
{
    if (m_waiting < 0)
        return;
    if (measurable()) {
        start(std::exchange(m_waiting, -1));
        return;
    }
    const ServerStatus& status = m_controller->status();
    if (status.state == ServerState::Failed)
        m_loadError = status.error.empty() ? std::string("The server stopped.") : status.error;
    else if (m_controller->running() && m_controller->modelBusy().empty())
        m_loadError = m_controller->modelError(m_model);
    if (!m_loadError.empty())
        m_waiting = -1;
}

std::string benchmarkOtherServerHint(int port)
{
    // The probe and the run ask 127.0.0.1 at the port for /v1/models and
    // /v1/chat/completions (server/Benchmark.cpp), so any engine there is
    // measured the same way.
    return "Tip: another engine can be measured too. Stop the server here and start the other one on port "
         + std::to_string(port) + " with an OpenAI-compatible API; the page notices it within a few seconds.";
}

void BenchmarkPage::probe()
{
    if (m_controller->serverActive()) {
        m_otherServer = false;
    } else if (!m_run && !m_probing) {
        if (m_probe.joinable())
            m_probe.join();
        m_probing = true;
        m_probe = std::thread([this, where = m_controller->endpoint()] {
            m_otherServer = benchmarkServerAnswers(where);
            m_probing = false;
        });
    }
    // What the last probe found, shown at the next tick.
    if (!m_run && m_otherServer != m_otherShown) {
        m_otherShown = m_otherServer;
        refresh();
    }
}

void BenchmarkPage::refresh()
{
    refreshModels();
    const bool waiting = m_waiting >= 0;
    const bool active = m_run != nullptr || waiting;
    const bool startable = measurable() || loadable();
    m_choice->setEnabled(!active && m_choices.size() > 1);
    m_otherHint->setText(benchmarkOtherServerHint(m_controller->endpoint().port));

    for (Row& row : m_rows)
        row.check->setEnabled(!active);
    for (Group& g : m_groups)
        g.all->setEnabled(!active);

    // The tests at once go up to the requests at once set (the server's
    // default, 8, at the least): more would only wait for a slot. Not
    // during a run, which keeps the rows it has.
    const std::vector<BenchmarkTest>& tests = benchmarkTests();
    if (!active)
        for (size_t i = 0; i < tests.size(); ++i)
            m_groups[static_cast<size_t>(groupIndex(tests[i].group))].head->setPartShown(m_rows[i].part,
                                                                                         offered(i));

    // A group's button: Stop while the run has its tests, else Start where
    // it has a test picked; nothing while another group's run is under way.
    for (size_t g = 0; g < m_groups.size(); ++g) {
        bool groupPicked = false;
        for (size_t i = 0; i < tests.size(); ++i)
            if (groupIndex(tests[i].group) == static_cast<int>(g) && m_rows[i].check->isChecked()
                && offered(i))
                groupPicked = true;
        // The group's box: checked while every test it offers is.
        bool allPicked = true;
        for (size_t i = 0; i < tests.size(); ++i)
            if (groupIndex(tests[i].group) == static_cast<int>(g) && offered(i) && !m_rows[i].check->isChecked())
                allPicked = false;
        m_syncing = true;
        m_groups[g].all->setChecked(allPicked);
        m_syncing = false;
        const bool stops = waiting ? m_waiting == static_cast<int>(g) : active && inRun(static_cast<int>(g));
        PushButton* button = m_groups[g].button;
        button->setText(stops ? (waiting ? "Cancel" : m_stopping ? "Stopping" : "Stop") : "Start");
        // Set only when it changes: a button repaints at every icon set, and
        // this runs ten times a second during a run.
        const char* icon = stops ? ":/nibbler/icons/stop.svg" : ":/nibbler/icons/play.svg";
        if (button->icon().svg != icon)
            button->setIcon(icon);
        button->setEnabled(stops ? waiting || !m_stopping : !active && startable && groupPicked);
    }

    const int total = static_cast<int>(m_tests.size());
    if (waiting) {
        m_state->setText("");
    } else if (active) {
        std::string state = m_current >= 0
            ? "Test " + std::to_string(std::min(m_done + 1, total)) + " of " + std::to_string(total) + ": "
                + tests[static_cast<size_t>(m_current)].name
            : std::to_string(m_done) + " of " + std::to_string(total) + " tests done";
        m_state->setText(state + " · " + runTime(m_elapsed));
    } else {
        int finished = 0;
        for (const int index : m_tests)
            if (m_results[static_cast<size_t>(index)]
                && m_results[static_cast<size_t>(index)]->status != BenchmarkResult::Status::Stopped)
                ++finished;
        if (total > 0 && finished < total)
            m_state->setText("Stopped after " + std::to_string(finished) + " of " + std::to_string(total)
                             + " tests · " + runTime(m_elapsed));
        else if (total > 0)
            m_state->setText("Done: " + std::to_string(total) + (total == 1 ? " test in " : " tests in ")
                             + runTime(m_elapsed));
        else
            m_state->setText("");
    }
    // Before the first run there is nothing to say: no line, and no room
    // kept for one.
    m_state->setVisible(!m_state->text().empty());

    const auto say = [this](InfoBar::Severity severity, const std::string& title, const std::string& message) {
        m_info->setSeverity(severity);
        m_info->setTitle(title);
        m_info->setMessage(message);
        m_info->show();
    };
    using Severity = InfoBar::Severity;
    if (waiting)
        say(Severity::Informational, "The model is loading", "The tests start once it is loaded.");
    else if (!m_loadError.empty())
        say(Severity::Error, "The model could not be loaded", m_loadError);
    else if (!active && m_otherShown)
        say(Severity::Informational, "Another server answers on port " + std::to_string(m_controller->endpoint().port),
            "It is measured as it is; its tokens are counted from what it streams.");
    else if (!active && !startable)
        say(Severity::Informational, "No model to measure",
            m_controller->ready() ? "The server is busy." : "Add one on the Models page.");
    else
        m_info->hide();
}

} // namespace nibbler
