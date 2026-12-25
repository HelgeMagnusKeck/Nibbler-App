#pragma once

// The main window's Benchmark, the last item of its navigation: coding
// requests as an agent sends them, run against the server on this PC, and
// how fast it writes and reads them.

#include "core/Timer.h"
#include "server/Benchmark.h"
#include "server/MistralServer.h"
#include "ui/Widget.h"
#include "widgets/XyChart.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace nibbler {

class CardPart;
class CheckBox;
class ConsoleView;
class ExpanderHeader;
class InfoBar;
class Label;
class PushButton;
class ScrollArea;
class ServerController;

// The title, how far a run is, the requests' output as it streams, and a
// card for each group of tests: in its header its speed now, its average
// and its peak, and its start button; its speed over its tests as a
// chart; and its tests, each picked or not, with what it gave:
//
//   Benchmark
//   Coding requests as an agent sends them ...
//   Test 5 of 10: C# rewrite file · 0:42
//   +- Output -------------------------------------+
//   | (the console)                                |
//   +----------------------------------------------+
//   +- Writing code   261 tok/s   255.1 average tok/s   300 peak tok/s   [ Start ] ^ +
//   | o Writing, tok/s                                                      |
//   | (axes, gridlines, the line, test markers)                             |
//   | [x] C++ new code                               232.4 tok/s  peak 268  |
//   |     A thread-safe LRU cache ...       1,234 tokens · 77% of drafts · 5.3 s
//   | ...
//
// The output's card and each group's close down to their headers with a
// click on the header, and open again with one; a group's header goes on
// showing its figures. The time to first token's card has no chart: its
// rows show each test's milliseconds. Nor has the agent turns' card: its
// header shows the mean first token of the steps after the first and the
// whole session's time, its rows each step's first token and speed.
//
// The trick under the page's intro: how to point the same tests at another
// engine -- whatever answers an OpenAI API on this PC at the port set.
std::string benchmarkOtherServerHint(int port);

// A run -- of one group's tests picked -- goes through BenchmarkRun, on a
// thread of its own; a timer reads what it did ten times a second: the
// output, the chart's points, and the running test's figures for its row
// and its group's header. The run is kept to the
// page: leaving the page lets it go on, closing the window ends it.
//
// Each model has its own results: a switch to another one shows what that
// one gave, or nothing yet, and a switch back brings the first one's again.
// A run under way when the switch comes ends with it, as the model's it was.
class BenchmarkPage : public Widget
{
public:
    explicit BenchmarkPage(ServerController* controller, Widget* parent = nullptr);
    ~BenchmarkPage() override;

private:
    // One for each BenchmarkGroup.
    static constexpr size_t kGroups = 7;
    struct Row {
        CardPart* part;
        CheckBox* check;
        Label* detail;
        Label* figure;
        Label* peak;
    };
    // A figure in a group's header: the value large, and after it on one
    // line what it is, "average tok/s"; hidden while it has none.
    struct HeadFigure {
        Widget* box = nullptr;
        Label* value = nullptr;
    };
    // A group's card: its header -- the speed now, the average and the
    // peak of its tests, its button -- its chart, and where in the run it
    // began (its chart's zero), -1 before. The time to first token's card
    // has neither the chart nor the speeds: its rows say what it measured;
    // the agent turns' has no chart and the session's figures in the
    // average's and the peak's place.
    struct Group {
        ExpanderHeader* head = nullptr;
        HeadFigure now;
        HeadFigure average;
        HeadFigure peak;
        PushButton* button = nullptr;
        // At the header's left, with the group's name: checks or clears
        // every test of the group; checked while all those offered are.
        CheckBox* all = nullptr;
        // Null for the time to first token and the agent turns.
        XyChart* chart = nullptr;
        int series = 0;
        double start = -1.0;
        // The highest speed now of the run, over a whole second.
        double highest = -1.0;
    };

    // Runs the tests picked of one group.
    void start(int group);
    void poll();
    void finish();
    void refresh();
    // While the application has no server of its own running: whether
    // another one answers on the port (benchmarkServerAnswers()), asked on
    // a thread every few seconds. While its own runs: the context that one
    // took (benchmarkServerContext()), asked on the thread once a start.
    void probe();
    // Puts the results of the active model on show in place of the other
    // one's, which are kept; not during a run.
    void showKind();
    // A server to measure: the application's, loaded, or another one that
    // answers on the port.
    bool serverReady() const;
    void showResult(int index);
    // The test under way's row, as it runs.
    void showLive();
    // The groups' averages and peaks in their headers.
    void updateSummary();
    // The agent turns' header: the later steps' mean first token and the
    // session's time.
    void showAgentSummary();
    void addChartPoint(const BenchmarkRun::Totals& totals);
    // The reading chart's points: the run's steps of reading.
    void addReadSteps(const std::vector<std::pair<double, double>>& steps);
    // A test of the run under way began: its group's chart starts, if it
    // did not, and marks it.
    void markStart(int index, double at);
    // Whether the page offers test `index`: the tests at once up to the
    // requests at once set, the reads that fit the context (benchmarkShown())
    // -- the one set, or the own server's where it reports less.
    bool offered(size_t index) const;
    // Whether the run under way has tests of `group`.
    bool inRun(int group) const;
    // The row of the test under way fills as a progress bar does; the
    // one before goes back. -1 for none.
    void showProgress(int index);
    // The speed now in a group's header; below zero for none.
    void showCurrent(int group, double perSecond);
    static void showHeadFigure(HeadFigure& figure, double perSecond, int decimals);

    ServerController* m_controller;

    Widget* m_header;
    ScrollArea* m_scroll;
    Widget* m_page;
    Label* m_otherHint;
    InfoBar* m_info;
    Label* m_state;
    ConsoleView* m_console;
    std::vector<Row> m_rows;
    std::array<Group, kGroups> m_groups;

    std::unique_ptr<BenchmarkRun> m_run;
    Timer m_timer;
    // The run's tests, and how many of them have finished.
    std::vector<int> m_tests;
    int m_done = 0;
    bool m_stopping = false;
    // While the page itself sets check boxes: a group's box set to match its
    // rows must not set the rows in turn.
    bool m_syncing = false;
    // What each test gave in the last run that ran it, by its index.
    std::vector<std::optional<BenchmarkResult>> m_results;
    // Which tests have their marker on their chart.
    std::vector<bool> m_marked;
    int m_current = -1;
    // The row showing its progress, -1 for none.
    int m_progressRow = -1;
    // What a request of each test wrote the last time it ran, 0 before:
    // how far along it is, the next time.
    std::vector<int64_t> m_written;
    // The test whose figures the cards and its row show as it runs, -1
    // for none, and those figures.
    int m_liveIndex = -1;
    BenchmarkRun::Live m_live;
    // The group whose chart takes the points: the last test's.
    int m_chartGroup = -1;
    double m_elapsed = 0.0;
    // The model whose results are on show, and those of the others.
    ServerKind m_kind = ServerKinds::kDefault;
    struct Kept {
        std::vector<std::optional<BenchmarkResult>> results;
        std::vector<int64_t> written;
        std::vector<int> tests;
        int done = 0;
        double elapsed = 0.0;
        std::array<double, kGroups> highest;
        std::array<XyChart::Data, kGroups> charts;
    };
    // By ServerKinds::indexOf().
    std::array<std::optional<Kept>, ServerKinds::kAll.size()> m_kept;
    // The run's totals of the last second and a half, for the charts'
    // rates.
    std::deque<BenchmarkRun::Totals> m_history;
    double m_lastPoint = -1.0;
    // The probe for another server on the port, and what it found; what the
    // page last showed of it.
    Timer m_probeTimer;
    std::thread m_probe;
    std::atomic<bool> m_probing { false };
    std::atomic<bool> m_otherServer { false };
    bool m_otherShown = false;
    // The own server: running at the last change of its state; its context
    // asked for this start, what it answered (0 for nothing), and what
    // offered() goes by -- 0 while it does not run.
    bool m_ownRunning = false;
    bool m_contextAsked = false;
    std::atomic<int> m_serverContext { 0 };
    int m_reportedContext = 0;
};

} // namespace nibbler
