#define NIBBLER_TEST_SUITE "TestWidgets"
#include "NibblerTest.h"

#include "core/utils/Resources.h"
#include "theme/PlatformStyle.h"
#include "theme/ThemeManager.h"
#include "theme/Typography.h"
#include "ui/Application.h"
#include "ui/Font.h"
#include "ui/Layout.h"
#include "ui/Painter.h"
#include "widgets/AnimationTicker.h"
#include "widgets/Card.h"
#include "widgets/CheckBox.h"
#include "widgets/InfoBar.h"
#include "widgets/Label.h"
#include "widgets/NavigationView.h"
#include "widgets/ProgressBar.h"
#include "widgets/ProgressRing.h"
#include "widgets/PushButton.h"
#include "widgets/RadioButton.h"
#include "widgets/Readout.h"
#include "widgets/XyChart.h"
#include "widgets/ScrollArea.h"
#include "widgets/Separator.h"
#include "widgets/Slider.h"
#include "widgets/Sparkline.h"
#include "widgets/SpeedChart.h"
#include "widgets/StatTile.h"
#include "widgets/StatusGlyph.h"
#include "widgets/StepIndicator.h"
#include "widgets/TextField.h"
#include "widgets/ToggleSwitch.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

using namespace nibbler;

// The widgets of Windows 11's design the application's pages are built
// from: how they measure, how they lay out -- text wrapped to the width it
// is given, through nested boxes -- how they answer a click, when they ask
// for frames, and that each paints in both schemes.
//
// Text is measured in the system's own font, which takes an ImGui context
// with the fonts loaded: an Application for the run, its window never
// shown. Widgets that have to be on the screen stand in a root that counts
// as a window without being one, so nothing comes up on the desktop.

namespace {

std::unique_ptr<Application> application;

// The root of a widget tree on the screen, as far as the widgets in it can
// tell: a window, shown, with no platform window behind it.
class TestRoot : public Widget
{
public:
    TestRoot() { setIsWindow(true); }
};

void press(Widget* widget, const Point& at, MouseButton button = MouseButton::Left)
{
    MouseEvent e;
    e.pos = at;
    e.button = button;
    e.buttons = static_cast<int>(button);
    widget->dispatchMousePress(e);
}

void release(Widget* widget, const Point& at, MouseButton button = MouseButton::Left)
{
    MouseEvent e;
    e.pos = at;
    e.button = button;
    e.buttons = 0;
    widget->dispatchMouseRelease(e);
}

// A press and a release at the same place, as the window delivers a click:
// both to the widget the press went to.
void click(Widget* widget, const Point& at, MouseButton button = MouseButton::Left)
{
    press(widget, at, button);
    release(widget, at, button);
}

// Every character 10 px wide, spaces too: wrapping without a font.
float tenPerCharacter(std::string_view text)
{
    float width = 0;
    for (const char byte : text) {
        // Counted per code point, not per byte.
        if ((static_cast<unsigned char>(byte) & 0xC0) != 0x80)
            width += 10.0f;
    }
    return width;
}

using Lines = std::vector<std::string>;
using Samples = std::vector<std::optional<double>>;

int bodyAdvance(const std::string& text)
{
    return FontMetrics(Typography::body()).horizontalAdvance(text);
}

const char* kindName(PushButton::Kind kind)
{
    switch (kind) {
    case PushButton::Kind::Standard: return "Standard";
    case PushButton::Kind::Accent: return "Accent";
    case PushButton::Kind::Subtle: return "Subtle";
    case PushButton::Kind::Hyperlink: return "Hyperlink";
    }
    return "?";
}

} // namespace

NIBBLER_INIT_TEST_CASE()
{
    application = std::make_unique<Application>("Nibbler test", Size(800, 600));
    NIBBLER_VERIFY(ImGui::GetCurrentContext() != nullptr);
    // The interface font is there to measure with.
    NIBBLER_VERIFY(FontManager::instance().imFont(Font::Weight::Normal) != nullptr);
    NIBBLER_VERIFY(bodyAdvance("Nibbler") > 0);
}

NIBBLER_CLEANUP_TEST_CASE()
{
    ThemeManager::instance().setWindowStyle(WindowStyle::Dark);
    application.reset();
}

// ---------------------------------------------------------------------
// The type ramp and the metrics
// ---------------------------------------------------------------------

NIBBLER_TEST_CASE(typeRamp_asWindowsSetsIt)
{
    struct Row {
        TextStyle style;
        int size;
        Font::Weight weight;
        int lineHeight;
    };
    const Row rows[] = {
        { TextStyle::Caption, 12, Font::Weight::Normal, 16 },
        { TextStyle::Body, 14, Font::Weight::Normal, 20 },
        { TextStyle::BodyStrong, 14, Font::Weight::DemiBold, 20 },
        { TextStyle::BodyLarge, 18, Font::Weight::Normal, 24 },
        { TextStyle::Subtitle, 20, Font::Weight::DemiBold, 28 },
        { TextStyle::Title, 28, Font::Weight::DemiBold, 36 },
        { TextStyle::TitleLarge, 40, Font::Weight::DemiBold, 52 },
        { TextStyle::Display, 68, Font::Weight::DemiBold, 92 },
    };
    for (const Row& row : rows) {
        const Font font = Typography::font(row.style);
        NIBBLER_COMPARE(font.pixelSize, row.size);
        NIBBLER_COMPARE(font.weight, row.weight);
        NIBBLER_COMPARE(Typography::lineHeight(row.style), row.lineHeight);
        NIBBLER_COMPARE(Typography::lineHeight(font), row.lineHeight);
    }
    NIBBLER_COMPARE(Typography::body().pixelSize, 14);
    NIBBLER_COMPARE(Typography::caption().pixelSize, 12);
    NIBBLER_COMPARE(Typography::subtitle().weight, Font::Weight::DemiBold);
    // A size off the ramp gets a third more, made even.
    NIBBLER_COMPARE(Typography::lineHeight(Font(16)), 22);
    NIBBLER_COMPARE(Typography::lineHeight(Font(15)), 20);
}

NIBBLER_TEST_CASE(controlMetrics_asWindowsSetsThem)
{
    const ControlStyle style = controlStyle();
    NIBBLER_COMPARE(style.controlCornerRadius, 4);
    NIBBLER_COMPARE(style.overlayCornerRadius, 8);
    NIBBLER_COMPARE(style.controlHeight, 32);
    NIBBLER_COMPARE(style.controlBorderWidth, 1);
    NIBBLER_COMPARE(style.buttonPadding.left, 11);
    NIBBLER_COMPARE(style.buttonPadding.top, 5);
    NIBBLER_COMPARE(style.buttonPadding.right, 11);
    NIBBLER_COMPARE(style.buttonPadding.bottom, 6);
    NIBBLER_COMPARE(style.dialogButtonMinWidth, 120);
    NIBBLER_COMPARE(style.checkBoxSize, 20);
    NIBBLER_COMPARE(style.radioButtonSize, 20);
    NIBBLER_COMPARE(style.progressTrackHeight, 1);
    NIBBLER_COMPARE(style.progressIndicatorHeight, 3);
    NIBBLER_COMPARE(style.spacingXSmall, 4);
    NIBBLER_COMPARE(style.spacingSmall, 8);
    NIBBLER_COMPARE(style.spacingMedium, 12);
    NIBBLER_COMPARE(style.spacingLarge, 16);
    NIBBLER_COMPARE(style.spacingXLarge, 24);
    // A text box: its text 10 px in, a 2 px foot while it is typed in,
    // the eye of a password box 30 px wide.
    NIBBLER_COMPARE(style.textBoxPadding.left, 10);
    NIBBLER_COMPARE(style.textBoxPadding.top, 5);
    NIBBLER_COMPARE(style.textBoxPadding.right, 6);
    NIBBLER_COMPARE(style.textBoxPadding.bottom, 6);
    NIBBLER_COMPARE(style.textBoxMinWidth, 64);
    NIBBLER_COMPARE(style.textBoxFocusStroke, 2);
    NIBBLER_COMPARE(style.textBoxButtonWidth, 30);
    NIBBLER_COMPARE(style.textBoxButtonMargin, 4);
    // A toggle switch: a 40 x 20 pill, a 12 px knob, 14 under the pointer
    // and 17 wide pressed, 12 px from its text.
    NIBBLER_COMPARE(style.toggleSwitchWidth, 40);
    NIBBLER_COMPARE(style.toggleSwitchHeight, 20);
    NIBBLER_COMPARE(style.toggleKnobSize, 12);
    NIBBLER_COMPARE(style.toggleKnobHoverSize, 14);
    NIBBLER_COMPARE(style.toggleKnobPressedWidth, 17);
    NIBBLER_COMPARE(style.toggleSwitchTextGap, 12);
    // A slider: a 4 px track, a 20 px thumb, its dot 12, 14 under the
    // pointer and 10 pressed.
    NIBBLER_COMPARE(style.sliderTrackHeight, 4);
    NIBBLER_COMPARE(style.sliderThumbSize, 20);
    NIBBLER_COMPARE(style.sliderDotSize, 12);
    NIBBLER_COMPARE(style.sliderDotHoverSize, 14);
    NIBBLER_COMPARE(style.sliderDotPressedSize, 10);
    // A scroll bar: a 2 px line, a 6 px thumb under the pointer, in 12 px
    // of room; a notch of the wheel is three lines of 16.
    NIBBLER_COMPARE(style.scrollBarWidth, 12);
    NIBBLER_COMPARE(style.scrollThumbThin, 2);
    NIBBLER_COMPARE(style.scrollThumbWide, 6);
    NIBBLER_COMPARE(style.scrollBarInset, 3);
    NIBBLER_COMPARE(style.wheelStep, 48);
}

NIBBLER_TEST_CASE(settingsCards_asWindowsSettingsDrawsThem)
{
    const SettingsCardStyle card = settingsCardStyle();
    NIBBLER_COMPARE(card.minHeight, 68);
    NIBBLER_COMPARE(card.padding.left, 16);
    NIBBLER_COMPARE(card.padding.top, 12);
    NIBBLER_COMPARE(card.padding.right, 16);
    NIBBLER_COMPARE(card.padding.bottom, 12);
    NIBBLER_COMPARE(card.cornerRadius, 4);
    NIBBLER_COMPARE(card.rowSpacing, 4);
    NIBBLER_COMPARE(card.groupSpacing, 30);
    NIBBLER_COMPARE(card.headingGap, 8);
    NIBBLER_COMPARE(card.contentGap, 16);
    NIBBLER_COMPARE(card.controlMinWidth, 120);
    NIBBLER_COMPARE(card.textBoxWidth, 240);
}

// ---------------------------------------------------------------------
// Wrapping and labels
// ---------------------------------------------------------------------

NIBBLER_TEST_CASE(wrapText_breaksAtSpaces)
{
    NIBBLER_COMPARE(wrapText("aa bb cc", 50.0f, tenPerCharacter), (Lines { "aa bb", "cc" }));
    NIBBLER_COMPARE(wrapText("aa bb cc", 80.0f, tenPerCharacter), (Lines { "aa bb cc" }));
    NIBBLER_COMPARE(wrapText("aa bb cc", 20.0f, tenPerCharacter), (Lines { "aa", "bb", "cc" }));
    // A run of spaces is one break.
    NIBBLER_COMPARE(wrapText("aa   bb", 100.0f, tenPerCharacter), (Lines { "aa bb" }));
    NIBBLER_COMPARE(wrapText("aa   bb", 30.0f, tenPerCharacter), (Lines { "aa", "bb" }));
}

NIBBLER_TEST_CASE(wrapText_breaksAWordLongerThanALine)
{
    NIBBLER_COMPARE(wrapText("abcdefghij", 35.0f, tenPerCharacter),
                    (Lines { "abc", "def", "ghi", "j" }));
    NIBBLER_COMPARE(wrapText("abcdefgh ij", 40.0f, tenPerCharacter),
                    (Lines { "abcd", "efgh", "ij" }));
    // What is left of it takes the next word if that fits.
    NIBBLER_COMPARE(wrapText("abcde f", 40.0f, tenPerCharacter), (Lines { "abcd", "e f" }));
    // By character, not by byte.
    NIBBLER_COMPARE(wrapText("\xC3\xA4\xC3\xB6\xC3\xBC", 25.0f, tenPerCharacter),
                    (Lines { "\xC3\xA4\xC3\xB6", "\xC3\xBC" }));
    // Narrower than a character: one to a line all the same.
    NIBBLER_COMPARE(wrapText("abc", 5.0f, tenPerCharacter), (Lines { "a", "b", "c" }));
}

NIBBLER_TEST_CASE(wrapText_keepsTheTextsOwnLineBreaks)
{
    NIBBLER_COMPARE(wrapText("aa\nbb", 100.0f, tenPerCharacter), (Lines { "aa", "bb" }));
    NIBBLER_COMPARE(wrapText("aa\r\nbb", 100.0f, tenPerCharacter), (Lines { "aa", "bb" }));
    NIBBLER_COMPARE(wrapText("aa\n\nbb", 100.0f, tenPerCharacter), (Lines { "aa", "", "bb" }));
    NIBBLER_COMPARE(wrapText("", 100.0f, tenPerCharacter), (Lines { "" }));
    // At no width there is nothing to wrap to.
    NIBBLER_COMPARE(wrapText("aa bb\ncc", 0.0f, tenPerCharacter), (Lines { "aa bb", "cc" }));
}

NIBBLER_TEST_CASE(wrapText_inTheInterfaceFont)
{
    const std::string text = "The quick brown fox jumps over the lazy dog, and back again.";
    const FontMetrics metrics(Typography::body());
    const int width = 120;
    const Lines lines = wrapText(text, width, metrics);
    NIBBLER_VERIFY(lines.size() > 2);
    std::string joined;
    for (const std::string& line : lines) {
        NIBBLER_VERIFY(metrics.horizontalAdvanceF(line) <= width);
        joined += (joined.empty() ? "" : " ") + line;
    }
    NIBBLER_COMPARE(joined, text);
    // Each line but the last took as many words as fit: the next word
    // would not have.
    for (size_t i = 0; i + 1 < lines.size(); ++i) {
        const std::string next = lines[i + 1].substr(0, lines[i + 1].find(' '));
        NIBBLER_VERIFY(metrics.horizontalAdvanceF(lines[i] + " " + next) > width);
    }
}

// While a run goes on the x axis keeps its least span; once its points
// are complete it ends at the last one, so the line reaches the right edge
// (a 26 s reading run on a 30 s axis looked unfinished); new points start
// over with the least span.
NIBBLER_TEST_CASE(xyChart_aFinishedRunReachesTheRightEdge)
{
    XyChart chart;
    const int line = chart.addSeries("Reading, tok/s", XyChart::Scale::Left);
    chart.setMinimumSpan(30.0);
    NIBBLER_COMPARE(chart.xSpan(), 30.0);
    chart.addPoint(line, 1.0, 7300.0);
    chart.addPoint(line, 26.3, 6400.0);
    NIBBLER_COMPARE(chart.xSpan(), 30.0);
    chart.setFitToPoints(true);
    NIBBLER_COMPARE(chart.xSpan(), 26.3);
    // A run longer than the least span is unchanged either way.
    chart.addPoint(line, 41.0, 6300.0);
    NIBBLER_COMPARE(chart.xSpan(), 41.0);
    // A very short run still spans a second.
    chart.clearPoints();
    chart.addPoint(line, 0.4, 7000.0);
    NIBBLER_COMPARE(chart.xSpan(), 30.0);
    chart.setFitToPoints(true);
    NIBBLER_COMPARE(chart.xSpan(), 1.0);
    // Cleared for the next run: the least span again, also with no points.
    chart.clearPoints();
    NIBBLER_COMPARE(chart.xSpan(), 30.0);
    chart.setFitToPoints(true);
    NIBBLER_COMPARE(chart.xSpan(), 30.0);
}

NIBBLER_TEST_CASE(label_elidesWhenItDoesNotWrap)
{
    Label label("A line rather too long for its label");
    NIBBLER_VERIFY(!label.hasHeightForWidth());
    NIBBLER_COMPARE(label.heightForWidth(100), -1);

    const Size hint = label.sizeHint();
    NIBBLER_COMPARE(hint.width, bodyAdvance(label.text()));
    NIBBLER_COMPARE(hint.height, 20);

    label.resize(hint.width, 20);
    NIBBLER_COMPARE(label.visibleLines(), (Lines { label.text() }));

    label.resize(80, 20);
    const Lines lines = label.visibleLines();
    NIBBLER_COMPARE(lines.size(), size_t(1));
    NIBBLER_VERIFY(lines[0].size() > 3);
    NIBBLER_COMPARE(lines[0].substr(lines[0].size() - 3), std::string("\xE2\x80\xA6"));
    NIBBLER_COMPARE(lines[0].substr(0, 6), std::string("A line"));
    NIBBLER_VERIFY(bodyAdvance(lines[0]) <= 81);
    // It gives way down to an ellipsis.
    NIBBLER_VERIFY(label.minimumSizeHint().width < 20);
    NIBBLER_COMPARE(label.minimumSizeHint().height, 20);

    // A style changes the measure.
    label.setTextStyle(TextStyle::Title);
    NIBBLER_COMPARE(label.sizeHint().height, 36);
    NIBBLER_VERIFY(label.sizeHint().width > hint.width);

    // A line of its own for each of the text's own.
    Label twoLines("One\nTwo");
    NIBBLER_COMPARE(twoLines.sizeHint().height, 40);
}

NIBBLER_TEST_CASE(label_wrapsToItsWidth)
{
    Label label("Nibbler keeps an eye on the connection and tells you when it changes.");
    label.setWordWrap(true);
    NIBBLER_VERIFY(label.hasHeightForWidth());

    const int wide = bodyAdvance(label.text()) + 10;
    NIBBLER_COMPARE(label.heightForWidth(wide), 20);
    const int narrow = label.heightForWidth(120);
    NIBBLER_VERIFY(narrow > 40);
    NIBBLER_COMPARE(narrow % 20, 0);
    NIBBLER_VERIFY(label.heightForWidth(200) < narrow);

    label.resize(120, narrow);
    NIBBLER_COMPARE(label.visibleLines(),
                    wrapText(label.text(), 120, FontMetrics(Typography::body())));
    // Its hint is at the width it has.
    NIBBLER_COMPARE(label.sizeHint().height, narrow);
    NIBBLER_VERIFY(label.minimumSizeHint().width <= 120);

    // New text, new height.
    label.setText("Short.");
    NIBBLER_COMPARE(label.heightForWidth(120), 20);
}

// ---------------------------------------------------------------------
// Height for width through the layouts
// ---------------------------------------------------------------------

NIBBLER_TEST_CASE(heightForWidth_aColumnGivesAWrappingLabelItsHeight)
{
    Widget page;
    auto* column = new VBoxLayout(&page);
    column->setContentsMargins(10, 10, 10, 10);
    column->setSpacing(6);
    auto* label = new Label("A paragraph that has to wrap to fit the column it stands in, "
                            "over more than one line.");
    label->setWordWrap(true);
    auto* below = new Widget;
    below->setFixedHeight(30);
    auto* filler = new Widget;
    filler->setSizePolicy(SizePolicy::Preferred, SizePolicy::Expanding);
    column->addWidget(label);
    column->addWidget(below);
    column->addWidget(filler);

    NIBBLER_VERIFY(page.hasHeightForWidth());
    page.setGeometry(Rect(0, 0, 200, 400));
    page.activateLayout();

    const int lines = label->heightForWidth(180);
    NIBBLER_VERIFY(lines > 20);
    NIBBLER_COMPARE(label->geometry(), Rect(10, 10, 180, lines));
    NIBBLER_COMPARE(below->geometry().y, 10 + lines + 6);

    // The column reports it: its height at a width, and its hints at the
    // width it has.
    const int needed = 10 + lines + 6 + 30 + 6 + 0 + 10;
    NIBBLER_COMPARE(page.heightForWidth(200), needed);
    NIBBLER_COMPARE(page.sizeHint().height, needed);
    NIBBLER_COMPARE(page.minimumSizeHint().height, needed);

    // Narrower, taller.
    page.setGeometry(Rect(0, 0, 120, 400));
    page.activateLayout();
    NIBBLER_VERIFY(label->height() > lines);
    NIBBLER_COMPARE(label->height(), label->heightForWidth(100));
    NIBBLER_COMPARE(page.sizeHint().height, needed - lines + label->height());
}

NIBBLER_TEST_CASE(heightForWidth_throughNestedBoxes)
{
    Widget outer;
    auto* outerColumn = new VBoxLayout(&outer);
    outerColumn->setContentsMargins(8, 8, 8, 8);
    auto* inner = new Widget;
    auto* innerColumn = new VBoxLayout(inner);
    innerColumn->setContentsMargins(4, 4, 4, 4);
    auto* label = new Label("Words enough to wrap twice or more in a narrow column of text.");
    label->setWordWrap(true);
    innerColumn->addWidget(label);
    outerColumn->addWidget(inner);
    // The room to spare goes below.
    auto* filler = new Widget;
    filler->setSizePolicy(SizePolicy::Preferred, SizePolicy::Expanding);
    outerColumn->addWidget(filler);

    NIBBLER_VERIFY(inner->hasHeightForWidth());
    NIBBLER_VERIFY(outer.hasHeightForWidth());
    NIBBLER_VERIFY(label->heightForWidth(142) > 40);
    NIBBLER_COMPARE(inner->heightForWidth(150), 4 + label->heightForWidth(142) + 4);
    NIBBLER_COMPARE(outer.heightForWidth(166), 8 + inner->heightForWidth(150) + 6 + 8);

    outer.setGeometry(Rect(0, 0, 166, 600));
    outer.activateLayout();
    NIBBLER_COMPARE(inner->geometry(), Rect(8, 8, 150, inner->heightForWidth(150)));
    NIBBLER_COMPARE(label->geometry(), Rect(4, 4, 142, label->heightForWidth(142)));
    NIBBLER_COMPARE(outer.sizeHint().height, outer.heightForWidth(166));

    // Hidden, the label no longer counts.
    label->hide();
    NIBBLER_VERIFY(!inner->hasHeightForWidth());
    NIBBLER_VERIFY(!outer.hasHeightForWidth());
}

NIBBLER_TEST_CASE(heightForWidth_aRowSharesOutItsWidthFirst)
{
    // The label's height is the one at its share of the row.
    Widget row;
    auto* across = new HBoxLayout(&row);
    across->setSpacing(10);
    auto* text = new Label("Another paragraph, beside a button, that wraps at its share.");
    text->setWordWrap(true);
    text->setSizePolicy(SizePolicy::Expanding, SizePolicy::Preferred);
    auto* button = new PushButton("Go");
    across->addWidget(text);
    across->addWidget(button);
    const int share = 200 - 10 - button->sizeHint().width;
    NIBBLER_VERIFY(row.hasHeightForWidth());
    NIBBLER_VERIFY(text->heightForWidth(share) > 32);
    NIBBLER_COMPARE(row.heightForWidth(200), text->heightForWidth(share));
    // Wide, the button is the taller.
    NIBBLER_COMPARE(row.heightForWidth(2000), 32);

    row.setGeometry(Rect(0, 0, 200, 300));
    row.activateLayout();
    NIBBLER_COMPARE(text->width(), share);
}

NIBBLER_TEST_CASE(heightForWidth_aFixedHeightStaysFixed)
{
    Widget page;
    auto* column = new VBoxLayout(&page);
    auto* label = new Label("A paragraph long enough to wrap at a narrow width, given room.");
    label->setWordWrap(true);
    label->setFixedHeight(20);
    column->addWidget(label);
    NIBBLER_VERIFY(!page.hasHeightForWidth());
    page.setGeometry(Rect(0, 0, 100, 300));
    page.activateLayout();
    NIBBLER_COMPARE(label->height(), 20);
}

NIBBLER_TEST_CASE(layout_aWidgetHeldToOneSizeTakesNoRoomToSpare)
{
    // A tile's line expands, but a tile held to one size cannot: the row
    // it stands in keeps its height, and the room to spare goes to what
    // can take it.
    Widget page;
    auto* column = new VBoxLayout(&page);
    column->setSpacing(0);
    auto* row = new Widget;
    auto* across = new HBoxLayout(row);
    auto* tile = new StatTile;
    tile->setFixedSize(160, 100);
    across->addWidget(tile);
    auto* filler = new Widget;
    filler->setSizePolicy(SizePolicy::Preferred, SizePolicy::Expanding);
    column->addWidget(row);
    column->addWidget(filler);
    page.setGeometry(Rect(0, 0, 300, 500));
    page.activateLayout();
    NIBBLER_COMPARE(row->geometry(), Rect(0, 0, 300, 100));
    NIBBLER_COMPARE(filler->geometry(), Rect(0, 100, 300, 400));

    // So does one whose policy keeps it from growing.
    delete tile;
    auto* pinned = new StatTile;
    pinned->setSizePolicy(SizePolicy::Preferred, SizePolicy::Fixed);
    across->addWidget(pinned);
    page.activateLayout();
    NIBBLER_COMPARE(row->height(), pinned->sizeHint().height);
    NIBBLER_COMPARE(filler->height(), 500 - row->height());
}

// ---------------------------------------------------------------------
// Buttons
// ---------------------------------------------------------------------

namespace {

void checkButtonSizes(PushButton::Kind kind)
{
    NIBBLER_DATA_ROW(kindName(kind));
    const ControlStyle style = controlStyle();
    const int frame = 2 * style.controlBorderWidth + style.buttonPadding.left
                    + style.buttonPadding.right;
    PushButton button("Next", kind);
    NIBBLER_COMPARE(button.kind(), kind);
    NIBBLER_COMPARE(button.sizeHint(), Size(frame + bodyAdvance("Next"), 32));
    NIBBLER_COMPARE(button.minimumSizeHint(), button.sizeHint());

    // An icon before the text: 16 px and 8 px of room.
    button.setIcon(":/nibbler/icons/play.svg");
    NIBBLER_COMPARE(button.icon().size, 16);
    NIBBLER_COMPARE(button.sizeHint(), Size(frame + 16 + 8 + bodyAdvance("Next"), 32));

    // Nothing but the icon: square.
    button.setText("");
    NIBBLER_COMPARE(button.sizeHint(), Size(32, 32));
}

} // namespace

NIBBLER_TEST_CASE(pushButton_sizesToItsContent)
{
    for (const PushButton::Kind kind : { PushButton::Kind::Standard, PushButton::Kind::Accent,
                                         PushButton::Kind::Subtle, PushButton::Kind::Hyperlink })
        checkButtonSizes(kind);

    // It keeps its size unless told otherwise.
    PushButton plain("OK");
    NIBBLER_COMPARE(plain.horizontalPolicy(), SizePolicy::Fixed);
    NIBBLER_COMPARE(plain.verticalPolicy(), SizePolicy::Fixed);
    NIBBLER_COMPARE(plain.kind(), PushButton::Kind::Standard);
}

NIBBLER_TEST_CASE(pushButton_roundAndDialogShapes)
{
    PushButton play("Play", PushButton::Kind::Accent);
    play.setIcon(":/nibbler/icons/play.svg");
    play.setRound(true);
    NIBBLER_VERIFY(play.isRound());
    NIBBLER_COMPARE(play.sizeHint(), Size(32, 32));
    play.setFixedSize(40, 40);
    NIBBLER_COMPARE(play.effectiveSizeHint(), Size(40, 40));

    // A dialog's button is at least 120 px wide, as WinUI's ContentDialog
    // makes them.
    PushButton back("Back");
    NIBBLER_VERIFY(back.sizeHint().width < 120);
    back.setDialogButton(true);
    NIBBLER_VERIFY(back.isDialogButton());
    NIBBLER_COMPARE(back.sizeHint(), Size(120, 32));
    PushButton longer("Download and install everything");
    const int natural = longer.sizeHint().width;
    NIBBLER_VERIFY(natural > 120);
    longer.setDialogButton(true);
    NIBBLER_COMPARE(longer.sizeHint().width, natural);
}

NIBBLER_TEST_CASE(pushButton_clicksOnARelease)
{
    PushButton button("Next");
    button.resize(80, 32);
    int clicks = 0;
    button.clicked.connect([&clicks] { ++clicks; });

    click(&button, Point(10, 10));
    NIBBLER_COMPARE(clicks, 1);
    NIBBLER_VERIFY(!button.isPressed());

    // Held down, it is drawn pressed; let go outside, nothing.
    press(&button, Point(10, 10));
    NIBBLER_VERIFY(button.isPressed());
    NIBBLER_COMPARE(clicks, 1);
    release(&button, Point(200, 10));
    NIBBLER_VERIFY(!button.isPressed());
    NIBBLER_COMPARE(clicks, 1);

    // Only the left button.
    click(&button, Point(10, 10), MouseButton::Right);
    NIBBLER_COMPARE(clicks, 1);

    // Disabled, it takes no click.
    button.setEnabled(false);
    click(&button, Point(10, 10));
    NIBBLER_COMPARE(clicks, 1);
    button.setEnabled(true);
    click(&button, Point(10, 10));
    NIBBLER_COMPARE(clicks, 2);
}

// ---------------------------------------------------------------------
// Check boxes and radio buttons
// ---------------------------------------------------------------------

NIBBLER_TEST_CASE(checkBox_togglesOnAClick)
{
    CheckBox box("Start with Windows");
    box.resize(300, 32);
    std::vector<bool> seen;
    int clicks = 0;
    box.toggled.connect([&seen](bool on) { seen.push_back(on); });
    box.clicked.connect([&clicks] { ++clicks; });

    NIBBLER_VERIFY(!box.isChecked());
    // Anywhere on the row: past the text too.
    click(&box, Point(250, 16));
    NIBBLER_VERIFY(box.isChecked());
    click(&box, Point(5, 16));
    NIBBLER_VERIFY(!box.isChecked());
    NIBBLER_COMPARE(seen, (std::vector<bool> { true, false }));
    NIBBLER_COMPARE(clicks, 2);

    // Set from the code: toggled, but not clicked; set again, nothing.
    box.setChecked(true);
    box.setChecked(true);
    NIBBLER_COMPARE(seen, (std::vector<bool> { true, false, true }));
    NIBBLER_COMPARE(clicks, 2);

    // Let go off the row, nothing.
    press(&box, Point(5, 16));
    release(&box, Point(5, 60));
    NIBBLER_VERIFY(box.isChecked());

    // The mark and the text, on a 32 px row.
    NIBBLER_COMPARE(box.sizeHint(), Size(20 + 8 + bodyAdvance(box.text()), 32));
}

NIBBLER_TEST_CASE(radioGroup_choosesOneAtATime)
{
    RadioGroup group;
    RadioButton a("Every day");
    RadioButton b("Every week");
    RadioButton c("Never");
    for (RadioButton* button : { &a, &b, &c })
        button->resize(300, 32);
    NIBBLER_COMPARE(group.addButton(&a), 0);
    NIBBLER_COMPARE(group.addButton(&b), 1);
    NIBBLER_COMPARE(group.addButton(&c), 2);
    NIBBLER_COMPARE(group.selectedIndex(), -1);
    NIBBLER_COMPARE(b.group(), &group);

    std::vector<int> changes;
    group.selectionChanged.connect([&changes](int index) { changes.push_back(index); });

    // A click anywhere on the row chooses.
    click(&b, Point(280, 16));
    NIBBLER_COMPARE(group.selectedIndex(), 1);
    NIBBLER_VERIFY(!a.isChecked() && b.isChecked() && !c.isChecked());
    // Again: no change, and it stays chosen.
    click(&b, Point(5, 16));
    NIBBLER_VERIFY(b.isChecked());
    NIBBLER_COMPARE(changes, (std::vector<int> { 1 }));

    group.setSelectedIndex(2);
    NIBBLER_VERIFY(!a.isChecked() && !b.isChecked() && c.isChecked());
    a.setChecked(true);
    NIBBLER_COMPARE(group.selectedIndex(), 0);
    NIBBLER_VERIFY(a.isChecked() && !b.isChecked() && !c.isChecked());
    // Out of range: ignored. -1: none.
    group.setSelectedIndex(7);
    NIBBLER_COMPARE(group.selectedIndex(), 0);
    group.setSelectedIndex(-1);
    NIBBLER_VERIFY(!a.isChecked() && !b.isChecked() && !c.isChecked());
    NIBBLER_COMPARE(changes, (std::vector<int> { 1, 2, 0, -1 }));

    // A button deleted leaves the group, the ones after it moving up.
    group.setSelectedIndex(2);
    {
        RadioButton gone("Gone");
        NIBBLER_COMPARE(group.addButton(&gone), 3);
        NIBBLER_COMPARE(group.count(), 4);
    }
    NIBBLER_COMPARE(group.count(), 3);
    group.removeButton(&a);
    NIBBLER_COMPARE(group.count(), 2);
    NIBBLER_COMPARE(group.selectedIndex(), 1);
    NIBBLER_COMPARE(group.indexOf(&c), 1);
    NIBBLER_VERIFY(c.isChecked());
    NIBBLER_COMPARE(a.group(), static_cast<RadioGroup*>(nullptr));
}

NIBBLER_TEST_CASE(toggleSwitch_flipsOnAClick)
{
    ToggleSwitch toggle;
    // Its text, the wider of the two, 12 px, the 40 px pill, on a 32 px
    // row.
    const int text = std::max(bodyAdvance("On"), bodyAdvance("Off"));
    NIBBLER_COMPARE(toggle.sizeHint(), Size(text + 12 + 40, 32));
    NIBBLER_COMPARE(toggle.minimumSizeHint(), toggle.sizeHint());
    NIBBLER_COMPARE(toggle.horizontalPolicy(), SizePolicy::Fixed);
    toggle.resize(toggle.sizeHint().width, 32);

    std::vector<bool> seen;
    toggle.toggled.connect([&seen](bool on) { seen.push_back(on); });
    NIBBLER_VERIFY(!toggle.isOn());
    // On its text as on the pill.
    click(&toggle, Point(2, 16));
    NIBBLER_VERIFY(toggle.isOn());
    click(&toggle, Point(toggle.width() - 5, 16));
    NIBBLER_VERIFY(!toggle.isOn());
    NIBBLER_COMPARE(seen, (std::vector<bool> { true, false }));

    // Held down it is pressed; let go off it, nothing.
    press(&toggle, Point(5, 16));
    NIBBLER_VERIFY(toggle.isPressed());
    release(&toggle, Point(5, 80));
    NIBBLER_VERIFY(!toggle.isPressed());
    NIBBLER_VERIFY(!toggle.isOn());
    // Only the left button.
    click(&toggle, Point(5, 16), MouseButton::Right);
    NIBBLER_VERIFY(!toggle.isOn());

    // Set from the code it says so too, once.
    toggle.setOn(true);
    toggle.setOn(true);
    NIBBLER_COMPARE(seen, (std::vector<bool> { true, false, true }));

    // Disabled, it takes no click.
    toggle.setEnabled(false);
    click(&toggle, Point(5, 16));
    NIBBLER_VERIFY(toggle.isOn());

    // Texts of its own, the switch moved over for the wider one.
    toggle.setStateTexts("Shown", "Hidden");
    NIBBLER_COMPARE(toggle.sizeHint().width,
                    std::max(bodyAdvance("Shown"), bodyAdvance("Hidden")) + 12 + 40);
    // Without text, the pill alone.
    toggle.setStateTexts("", "");
    NIBBLER_COMPARE(toggle.sizeHint(), Size(40, 32));
}

NIBBLER_TEST_CASE(slider_snapsToItsSteps)
{
    Slider slider;
    NIBBLER_COMPARE(slider.stepCount(), 2);
    NIBBLER_COMPARE(slider.value(), 0);
    slider.setStepCount(5);
    NIBBLER_COMPARE(slider.stepCount(), 5);
    // On a 32 px row, as tall as a text box; as wide as its page makes it.
    NIBBLER_COMPARE(slider.sizeHint().height, 32);
    NIBBLER_COMPARE(slider.verticalPolicy(), SizePolicy::Fixed);
    slider.resize(220, 32);

    // The steps evenly along the track, the thumb's 20 px inside its ends:
    // 10, 60, 110, 160, 210.
    for (int i = 0; i < 5; ++i) {
        NIBBLER_DATA_ROW(std::to_string(i));
        NIBBLER_COMPARE(slider.stepPosition(i), 10.0f + 50.0f * static_cast<float>(i));
    }
    // An x goes to the nearest step, the steps at the ends past the track.
    NIBBLER_COMPARE(slider.stepAt(34), 0);
    NIBBLER_COMPARE(slider.stepAt(36), 1);
    NIBBLER_COMPARE(slider.stepAt(219), 4);
    NIBBLER_COMPARE(slider.stepAt(-50), 0);
    NIBBLER_COMPARE(slider.stepAt(500), 4);

    const auto move = [&slider](const Point& at) {
        MouseEvent e;
        e.pos = at;
        e.buttons = static_cast<int>(MouseButton::Left);
        slider.dispatchMouseMove(e);
    };
    std::vector<int> seen;
    std::vector<int> let;
    slider.valueChanged.connect([&seen](int index) { seen.push_back(index); });
    slider.released.connect([&let](int index) { let.push_back(index); });

    // A click on the track: the thumb to the nearest step.
    click(&slider, Point(115, 16));
    NIBBLER_COMPARE(slider.value(), 2);
    NIBBLER_COMPARE(seen, (std::vector<int> { 2 }));
    // On the step it is at: no change, but let go there.
    click(&slider, Point(108, 16));
    NIBBLER_COMPARE(seen, (std::vector<int> { 2 }));
    NIBBLER_COMPARE(let, (std::vector<int> { 2, 2 }));

    // A drag from step to step, on past the slider's ends, each step said
    // once as it is reached.
    press(&slider, Point(110, 16));
    NIBBLER_VERIFY(slider.isPressed());
    move(Point(130, 16));
    NIBBLER_COMPARE(slider.value(), 2);
    move(Point(140, 16));
    NIBBLER_COMPARE(slider.value(), 3);
    move(Point(150, 20));
    move(Point(400, 16));
    NIBBLER_COMPARE(slider.value(), 4);
    move(Point(-30, 60));
    NIBBLER_COMPARE(slider.value(), 0);
    release(&slider, Point(-30, 60));
    NIBBLER_VERIFY(!slider.isPressed());
    NIBBLER_COMPARE(slider.value(), 0);
    NIBBLER_COMPARE(seen, (std::vector<int> { 2, 3, 4, 0 }));
    NIBBLER_COMPARE(let, (std::vector<int> { 2, 2, 0 }));
    // Let go elsewhere than the last move: where it was let go.
    press(&slider, Point(10, 16));
    release(&slider, Point(160, 16));
    NIBBLER_COMPARE(slider.value(), 3);
    NIBBLER_COMPARE(let, (std::vector<int> { 2, 2, 0, 3 }));

    // A move with no press, and the right button, do nothing.
    move(Point(210, 16));
    click(&slider, Point(210, 16), MouseButton::Right);
    NIBBLER_COMPARE(slider.value(), 3);
    NIBBLER_COMPARE(seen, (std::vector<int> { 2, 3, 4, 0, 3 }));

    // By a call: clamped to the steps, said where it changed.
    slider.setValue(1);
    slider.setValue(1);
    slider.setValue(99);
    NIBBLER_COMPARE(slider.value(), 4);
    slider.setValue(-1);
    NIBBLER_COMPARE(slider.value(), 0);
    NIBBLER_COMPARE(seen, (std::vector<int> { 2, 3, 4, 0, 3, 1, 4, 0 }));
    // Fewer steps take a value past them back to the last; two at least.
    slider.setValue(4);
    slider.setStepCount(3);
    NIBBLER_COMPARE(slider.value(), 2);
    slider.setStepCount(1);
    NIBBLER_COMPARE(slider.stepCount(), 2);
    NIBBLER_COMPARE(slider.value(), 1);
    slider.setStepCount(5);

    // Under the pointer the dot grows; disabled, it does not, and the
    // slider takes no press or drag.
    slider.dispatchEnter(Point(10, 16));
    NIBBLER_VERIFY(slider.isHovered());
    const std::vector<int> before = seen;
    const std::vector<int> letBefore = let;
    slider.setEnabled(false);
    NIBBLER_VERIFY(!slider.isHovered());
    click(&slider, Point(210, 16));
    press(&slider, Point(10, 16));
    NIBBLER_VERIFY(!slider.isPressed());
    move(Point(210, 16));
    release(&slider, Point(210, 16));
    NIBBLER_COMPARE(slider.value(), 1);
    NIBBLER_COMPARE(seen, before);
    NIBBLER_COMPARE(let, letBefore);
    // Disabled mid-drag, the drag ends.
    slider.setEnabled(true);
    press(&slider, Point(110, 16));
    NIBBLER_VERIFY(slider.isPressed());
    slider.setEnabled(false);
    NIBBLER_VERIFY(!slider.isPressed());
}

NIBBLER_TEST_CASE(radioButton_withoutAGroupStaysChecked)
{
    RadioButton alone("Alone");
    alone.resize(200, 32);
    click(&alone, Point(10, 16));
    NIBBLER_VERIFY(alone.isChecked());
    // A radio button is not unchecked by a click.
    click(&alone, Point(10, 16));
    NIBBLER_VERIFY(alone.isChecked());

    // A group let go of first leaves its buttons free.
    auto group = std::make_unique<RadioGroup>();
    RadioButton member("Member");
    group->addButton(&member);
    group.reset();
    NIBBLER_COMPARE(member.group(), static_cast<RadioGroup*>(nullptr));
    member.setChecked(true);
    NIBBLER_VERIFY(member.isChecked());
}

// ---------------------------------------------------------------------
// Progress
// ---------------------------------------------------------------------

NIBBLER_TEST_CASE(progressBar_clampsItsValue)
{
    ProgressBar bar;
    NIBBLER_COMPARE(bar.value(), 0.0);
    bar.setValue(0.25);
    NIBBLER_COMPARE(bar.value(), 0.25);
    bar.setValue(1.5);
    NIBBLER_COMPARE(bar.value(), 1.0);
    bar.setValue(-0.2);
    NIBBLER_COMPARE(bar.value(), 0.0);
    bar.setValue(std::nan(""));
    NIBBLER_COMPARE(bar.value(), 0.0);
    // The indicator's height; as wide as it is given.
    NIBBLER_COMPARE(bar.sizeHint().height, 3);
    NIBBLER_COMPARE(bar.horizontalPolicy(), SizePolicy::Expanding);
}

NIBBLER_TEST_CASE(progressBar_animatesOnlyIndeterminateAndShown)
{
    // Not on the screen: never.
    ProgressBar loose;
    loose.setIndeterminate(true);
    NIBBLER_VERIFY(loose.isIndeterminate());
    NIBBLER_VERIFY(!loose.isAnimating());

    TestRoot root;
    auto* bar = new ProgressBar(&root);
    NIBBLER_VERIFY(bar->isVisible());
    NIBBLER_VERIFY(!bar->isAnimating());

    bar->setIndeterminate(true);
    NIBBLER_VERIFY(bar->isAnimating());

    // Hidden, it asks for no frames; shown again, it does.
    root.hide();
    NIBBLER_VERIFY(!bar->isAnimating());
    root.show();
    NIBBLER_VERIFY(bar->isAnimating());
    bar->hide();
    NIBBLER_VERIFY(!bar->isAnimating());
    bar->show();
    NIBBLER_VERIFY(bar->isAnimating());

    // Paused or failed, it stands still.
    bar->setState(ProgressBar::State::Paused);
    NIBBLER_VERIFY(!bar->isAnimating());
    bar->setState(ProgressBar::State::Error);
    NIBBLER_VERIFY(!bar->isAnimating());
    bar->setState(ProgressBar::State::Running);
    NIBBLER_VERIFY(bar->isAnimating());

    bar->setIndeterminate(false);
    NIBBLER_VERIFY(!bar->isAnimating());
}

NIBBLER_TEST_CASE(progressRing_animatesOnlyActiveAndShown)
{
    TestRoot root;
    auto* ring = new ProgressRing(20, &root);
    NIBBLER_COMPARE(ring->sizeHint(), Size(20, 20));
    NIBBLER_COMPARE(ring->ringSize(), 20);
    NIBBLER_VERIFY(ring->isActive());
    // Shown after it was made, it starts.
    root.hide();
    NIBBLER_VERIFY(!ring->isAnimating());
    root.show();
    NIBBLER_VERIFY(ring->isAnimating());
    ring->setActive(false);
    NIBBLER_VERIFY(!ring->isAnimating());
    ring->setActive(true);
    NIBBLER_VERIFY(ring->isAnimating());
    ring->hide();
    NIBBLER_VERIFY(!ring->isAnimating());
}

NIBBLER_TEST_CASE(statusGlyph_spinsOnlyWhilePending)
{
    TestRoot root;
    auto* mark = new StatusGlyph(StatusGlyph::Kind::Pending, &root);
    NIBBLER_COMPARE(mark->sizeHint(), Size(16, 16));
    NIBBLER_COMPARE(mark->children().size(), size_t(1));
    auto* ring = static_cast<ProgressRing*>(mark->children().front());
    NIBBLER_VERIFY(ring->isVisible());
    NIBBLER_VERIFY(ring->isAnimating());

    mark->setKind(StatusGlyph::Kind::Success);
    NIBBLER_VERIFY(ring->isHidden());
    NIBBLER_VERIFY(!ring->isAnimating());
    mark->setKind(StatusGlyph::Kind::Pending);
    NIBBLER_VERIFY(ring->isAnimating());

    mark->setGlyphSize(24);
    NIBBLER_COMPARE(mark->sizeHint(), Size(24, 24));
}

NIBBLER_TEST_CASE(easing_runsFromStartToEnd)
{
    NIBBLER_COMPARE(easeCubicBezier(0.4f, 0.0f, 0.6f, 1.0f, 0.0f), 0.0f);
    NIBBLER_VERIFY(std::abs(easeCubicBezier(0.4f, 0.0f, 0.6f, 1.0f, 1.0f) - 1.0f) < 1e-4f);
    // Symmetric: half way through the time, half way there.
    NIBBLER_VERIFY(std::abs(easeCubicBezier(0.4f, 0.0f, 0.6f, 1.0f, 0.5f) - 0.5f) < 1e-4f);
    // Eased in: slower than linear at first.
    NIBBLER_VERIFY(easeCubicBezier(0.4f, 0.0f, 0.6f, 1.0f, 0.2f) < 0.2f);
    // A straight line is no easing.
    NIBBLER_VERIFY(std::abs(easeCubicBezier(0.25f, 0.25f, 0.75f, 0.75f, 0.3f) - 0.3f) < 1e-4f);
    // Outside the time, the ends.
    NIBBLER_COMPARE(easeCubicBezier(0.4f, 0.0f, 0.6f, 1.0f, -1.0f), 0.0f);
}

// ---------------------------------------------------------------------
// The sparkline
// ---------------------------------------------------------------------

NIBBLER_TEST_CASE(sparkline_mapsSamplesWithGaps)
{
    const Samples samples { 0.0, 5.0, std::nullopt, 10.0, 2.5 };
    const RectF area(0.0f, 0.0f, 40.0f, 10.0f);

    NIBBLER_COMPARE(sparklineScale(samples, 0.0), 10.0);
    const auto runs = sparklineRuns(samples, 0.0, area);
    NIBBLER_COMPARE(runs.size(), size_t(2));
    NIBBLER_COMPARE(runs[0].size(), size_t(2));
    NIBBLER_COMPARE(runs[1].size(), size_t(2));
    // Spread across the width, up from the bottom by the share of the top.
    NIBBLER_COMPARE(runs[0][0].x, 0.0f);
    NIBBLER_COMPARE(runs[0][0].y, 10.0f);
    NIBBLER_COMPARE(runs[0][1].x, 10.0f);
    NIBBLER_COMPARE(runs[0][1].y, 5.0f);
    NIBBLER_COMPARE(runs[1][0].x, 30.0f);
    NIBBLER_COMPARE(runs[1][0].y, 0.0f);
    NIBBLER_COMPARE(runs[1][1].x, 40.0f);
    NIBBLER_COMPARE(runs[1][1].y, 7.5f);

    // A sample alone between gaps is a run of one.
    const auto lone = sparklineRuns(Samples { std::nullopt, 4.0, std::nullopt }, 8.0, area);
    NIBBLER_COMPARE(lone.size(), size_t(1));
    NIBBLER_COMPARE(lone[0].size(), size_t(1));
    NIBBLER_COMPARE(lone[0][0].x, 20.0f);
    NIBBLER_COMPARE(lone[0][0].y, 5.0f);

    NIBBLER_VERIFY(sparklineRuns(Samples {}, 1.0, area).empty());
    NIBBLER_VERIFY(sparklineRuns(Samples { std::nullopt, std::nullopt }, 1.0, area).empty());
}

NIBBLER_TEST_CASE(sparkline_scalesToItsFloor)
{
    const Samples samples { 0.0, 5.0, std::nullopt, 10.0, 2.5 };
    const RectF area(0.0f, 0.0f, 40.0f, 10.0f);

    // A floor above the samples keeps a quiet series low.
    NIBBLER_COMPARE(sparklineScale(samples, 20.0), 20.0);
    const auto low = sparklineRuns(samples, 20.0, area);
    NIBBLER_COMPARE(low[0][1].y, 7.5f);
    NIBBLER_COMPARE(low[1][0].y, 5.0f);
    // Below the samples it changes nothing.
    NIBBLER_COMPARE(sparklineScale(samples, 4.0), 10.0);

    // Nothing but zeros still has a scale, and lies along the bottom.
    NIBBLER_VERIFY(sparklineScale(Samples { 0.0, 0.0 }, 0.0) > 0.0);
    const auto flat = sparklineRuns(Samples { 0.0, 0.0 }, 0.0, area);
    NIBBLER_COMPARE(flat[0][0].y, 10.0f);
    NIBBLER_COMPARE(flat[0][1].y, 10.0f);
    // Below zero is zero; the scale is the top.
    const auto clamped = sparklineRuns(Samples { -3.0, 1.0 }, 0.0, area);
    NIBBLER_COMPARE(clamped[0][0].y, 10.0f);
    NIBBLER_COMPARE(clamped[0][1].y, 0.0f);
}

NIBBLER_TEST_CASE(sparkline_runsInFromTheRight)
{
    // With slots to spare, a short series stands at the right end, where
    // the newest sample goes.
    const auto growing = sparklineRuns(Samples { 1.0, 1.0 }, 1.0, RectF(0, 0, 40, 10), 5);
    NIBBLER_COMPARE(growing[0][0].x, 30.0f);
    NIBBLER_COMPARE(growing[0][1].x, 40.0f);
    // A single slot is the right end.
    const auto single = sparklineRuns(Samples { 1.0 }, 1.0, RectF(0, 0, 40, 10));
    NIBBLER_COMPARE(single[0][0].x, 40.0f);
    // An area away from the origin is honoured.
    const auto moved = sparklineRuns(Samples { 0.0, 1.0 }, 1.0, RectF(5, 2, 10, 4));
    NIBBLER_COMPARE(moved[0][0].x, 5.0f);
    NIBBLER_COMPARE(moved[0][0].y, 6.0f);
    NIBBLER_COMPARE(moved[0][1].x, 15.0f);
    NIBBLER_COMPARE(moved[0][1].y, 2.0f);

    Sparkline line;
    line.setCapacity(60);
    line.setFloor(2.0);
    line.setSamples({ 1.0, std::nullopt });
    NIBBLER_COMPARE(line.capacity(), 60);
    NIBBLER_COMPARE(line.floor(), 2.0);
    NIBBLER_COMPARE(line.samples().size(), size_t(2));
}

NIBBLER_TEST_CASE(statTile_carriesItsFigures)
{
    StatTile tile;
    tile.setCaption("Download");
    tile.setValue("12.4");
    tile.setUnit("Mbit/s");
    tile.setFloor(5.0);
    tile.setSamples({ 1.0, std::nullopt, 3.0 });
    NIBBLER_COMPARE(tile.caption(), std::string("Download"));
    NIBBLER_COMPARE(tile.value(), std::string("12.4"));
    NIBBLER_COMPARE(tile.unit(), std::string("Mbit/s"));
    NIBBLER_COMPARE(tile.sparkline()->floor(), 5.0);
    NIBBLER_COMPARE(tile.sparkline()->samples().size(), size_t(3));

    // At the size it has in a flyout, the line has room under the figures.
    tile.setGeometry(Rect(0, 0, 160, 100));
    tile.activateLayout();
    const Rect line = tile.sparkline()->geometry();
    NIBBLER_COMPARE(line.x, 12);
    NIBBLER_COMPARE(line.width, 160 - 24);
    NIBBLER_COMPARE(line.y + line.height, 100 - 12);
    NIBBLER_VERIFY(line.height >= 20);
}

NIBBLER_TEST_CASE(readout_nameFigureAndGraph_withoutAFrame)
{
    const QuickSettingsStyle style = quickSettingsStyle();
    Readout readout;
    readout.setCaption("Writing");
    readout.setValue("52.3");
    readout.setUnit("tok/s");
    readout.setFloor(20.0);
    readout.setSamples({ 1.0, std::nullopt, 3.0 });
    NIBBLER_COMPARE(readout.caption(), std::string("Writing"));
    NIBBLER_COMPARE(readout.value(), std::string("52.3"));
    NIBBLER_COMPARE(readout.unit(), std::string("tok/s"));
    NIBBLER_COMPARE(readout.sparkline()->floor(), 20.0);
    NIBBLER_COMPARE(readout.sparkline()->samples().size(), size_t(3));

    // Half the flyout's content wide; as high as the name, the gap, a
    // capital of Title Large, and the graph under the baseline.
    const int half = (style.flyoutWidth - 2 * style.padding - style.readoutGap) / 2;
    const Size hint = readout.sizeHint();
    NIBBLER_COMPARE(hint.width, half);
    const float base = readout.baseline();
    NIBBLER_VERIFY(base > static_cast<float>(Typography::lineHeight(TextStyle::Body) + style.captionGap));
    NIBBLER_VERIFY(base < static_cast<float>(Typography::lineHeight(TextStyle::Body) + style.captionGap
                                             + Typography::titleLarge().pixelSize));
    NIBBLER_COMPARE(hint.height,
                    static_cast<int>(std::ceil(base)) + style.graphGap + style.graphHeight);
    NIBBLER_COMPARE(readout.minimumSizeHint().height, hint.height);

    // The graph spans the whole width, at the foot.
    readout.setGeometry(Rect(Point(0, 0), hint));
    const Rect graph = readout.sparkline()->geometry();
    NIBBLER_COMPARE(graph, readout.graphRect());
    NIBBLER_COMPARE(graph.x, 0);
    NIBBLER_COMPARE(graph.width, half);
    NIBBLER_COMPARE(graph.height, style.graphHeight);
    NIBBLER_COMPARE(graph.y + graph.height, hint.height);

    // The figure in Title Large with its unit while the two fit, a size
    // down where they do not -- and the height stays as it was.
    NIBBLER_COMPARE(readout.figureStyle(), TextStyle::TitleLarge);
    readout.setValue("888,888,888");
    NIBBLER_VERIFY(readout.figureStyle() != TextStyle::TitleLarge);
    const int unit = FontMetrics(Typography::body()).horizontalAdvance("tok/s") + style.unitGap;
    if (readout.figureStyle() == TextStyle::Title)
        NIBBLER_VERIFY(FontMetrics(Typography::title()).horizontalAdvance("888,888,888") + unit <= half);
    else
        NIBBLER_COMPARE(readout.figureStyle(), TextStyle::Subtitle);
    NIBBLER_COMPARE(readout.sizeHint(), hint);

    // Laid out in a row, it takes its share of the width.
    readout.setGeometry(Rect(0, 0, 200, hint.height));
    NIBBLER_COMPARE(readout.sparkline()->width(), 200);
}

// ---------------------------------------------------------------------
// The step indicator, the card, the InfoBar, the separator
// ---------------------------------------------------------------------

NIBBLER_TEST_CASE(stepIndicator_marksDoneCurrentAndToCome)
{
    using State = StepIndicator::StepState;
    StepIndicator steps({ "Welcome", "Connection", "Finish" });
    NIBBLER_COMPARE(steps.count(), 3);
    NIBBLER_COMPARE(steps.currentIndex(), 0);
    NIBBLER_COMPARE(steps.stateOf(0), State::Current);
    NIBBLER_COMPARE(steps.stateOf(1), State::Upcoming);

    steps.setCurrentIndex(1);
    NIBBLER_COMPARE(steps.stateOf(0), State::Done);
    NIBBLER_COMPARE(steps.stateOf(1), State::Current);
    NIBBLER_COMPARE(steps.stateOf(2), State::Upcoming);
    NIBBLER_COMPARE(steps.stateOf(3), State::Upcoming);
    NIBBLER_COMPARE(steps.stateOf(-1), State::Upcoming);

    // Past either end, the end.
    steps.setCurrentIndex(9);
    NIBBLER_COMPARE(steps.currentIndex(), 2);
    NIBBLER_COMPARE(steps.stateOf(1), State::Done);
    steps.setCurrentIndex(-4);
    NIBBLER_COMPARE(steps.currentIndex(), 0);

    // Fewer steps keep the current one among them.
    steps.setCurrentIndex(2);
    steps.setSteps({ "One", "Two" });
    NIBBLER_COMPARE(steps.currentIndex(), 1);
    steps.setSteps({});
    NIBBLER_COMPARE(steps.currentIndex(), -1);
    steps.setCurrentIndex(0);
    NIBBLER_COMPARE(steps.currentIndex(), -1);

    // A circle, a gap, a line of names.
    StepIndicator sized({ "A", "B", "C", "D" });
    NIBBLER_COMPARE(sized.sizeHint().height, 24 + 8 + 20);
    NIBBLER_VERIFY(sized.minimumSizeHint().width >= 4 * 24);
    NIBBLER_VERIFY(sized.sizeHint().width >= sized.minimumSizeHint().width);
}

NIBBLER_TEST_CASE(card_padsItsContent)
{
    Card card;
    NIBBLER_COMPARE(card.cornerRadius(), 8);
    NIBBLER_COMPARE(card.padding(), 16);
    auto* content = new Widget;
    content->setFixedHeight(20);
    card.contentLayout()->addWidget(content);
    card.setGeometry(Rect(0, 0, 200, 100));
    card.activateLayout();
    NIBBLER_COMPARE(content->geometry(), Rect(16, 16, 168, 20));
    NIBBLER_COMPARE(card.sizeHint().height, 16 + 20 + 16);

    card.setPadding(8);
    card.activateLayout();
    NIBBLER_COMPARE(content->geometry(), Rect(8, 8, 184, 20));

    // A layout of its own takes the padding too.
    auto* row = new HBoxLayout;
    card.setContentLayout(row);
    NIBBLER_COMPARE(card.contentLayout(), static_cast<Layout*>(row));
    auto* left = new Widget;
    left->setFixedSize(30, 20);
    row->addWidget(left);
    card.activateLayout();
    NIBBLER_COMPARE(left->geometry().x, 8);
    NIBBLER_COMPARE(card.sizeHint(), Size(8 + 30 + 8, 8 + 20 + 8));
}

NIBBLER_TEST_CASE(infoBar_wrapsItsMessage)
{
    InfoBar bar(InfoBar::Severity::Warning, "No connection",
                "Nibbler could not reach the network. It tries again on its own every minute.");
    NIBBLER_VERIFY(bar.hasHeightForWidth());
    NIBBLER_COMPARE(bar.severity(), InfoBar::Severity::Warning);

    // Wide enough for title and message on one line: WinUI's 48 px.
    const int oneLine = 16 + 16 + 14
                      + FontMetrics(Typography::bodyStrong()).horizontalAdvance(bar.title()) + 12
                      + bodyAdvance(bar.message()) + 16;
    NIBBLER_COMPARE(bar.heightForWidth(oneLine + 2), 48);
    // Narrower, the message wraps below the title.
    const int narrow = bar.heightForWidth(300);
    NIBBLER_VERIFY(narrow > 48);
    NIBBLER_VERIFY(bar.heightForWidth(220) > narrow);
    NIBBLER_COMPARE((narrow - 28) % 20, 0);

    // In a column, it is given that height.
    Widget page;
    auto* column = new VBoxLayout(&page);
    auto* inColumn = new InfoBar(InfoBar::Severity::Error, "Failed", bar.message());
    column->addWidget(inColumn);
    auto* filler = new Widget;
    filler->setSizePolicy(SizePolicy::Preferred, SizePolicy::Expanding);
    column->addWidget(filler);
    page.setGeometry(Rect(0, 0, 300, 500));
    page.activateLayout();
    NIBBLER_COMPARE(inColumn->height(), inColumn->heightForWidth(300));
    NIBBLER_VERIFY(inColumn->height() > 48);
}

NIBBLER_TEST_CASE(infoBar_offersItsAction)
{
    InfoBar bar(InfoBar::Severity::Error, "Download failed", "The server did not answer.");
    bar.resize(500, 48);
    NIBBLER_VERIFY(bar.actionButton()->isHidden());
    const int without = bar.heightForWidth(320);

    int clicks = 0;
    bar.actionClicked.connect([&clicks] { ++clicks; });
    bar.setAction("Retry");
    NIBBLER_COMPARE(bar.action(), std::string("Retry"));
    NIBBLER_VERIFY(!bar.actionButton()->isHidden());
    NIBBLER_COMPARE(bar.actionButton()->text(), std::string("Retry"));
    // At the right, 16 px in, 8 px down.
    const Rect at = bar.actionButton()->geometry();
    NIBBLER_COMPARE(at.x + at.width, 500 - 16);
    NIBBLER_COMPARE(at.y, 8);
    // The button takes room from the text.
    NIBBLER_VERIFY(bar.heightForWidth(320) >= without);

    click(bar.actionButton(), Point(5, 5));
    NIBBLER_COMPARE(clicks, 1);

    bar.setAction("");
    NIBBLER_VERIFY(bar.actionButton()->isHidden());
}

// Given more height than it needs -- the tray flyout's, over its graph --
// a centred bar keeps its content in the middle; its own height is what it
// was, and a long title is cut short on its one line rather than wrapped.
NIBBLER_TEST_CASE(infoBar_centresItsContentWhereAsked)
{
    InfoBar bar(InfoBar::Severity::Error, "Something went wrong", "");
    bar.setAction("Details");
    bar.resize(340, 110);
    NIBBLER_VERIFY(!bar.isCentered());
    NIBBLER_COMPARE(bar.actionButton()->geometry().y, 8);

    bar.setCentered(true);
    NIBBLER_COMPARE(bar.heightForWidth(340), 48);
    NIBBLER_COMPARE(bar.actionButton()->geometry().y, 8 + (110 - 48) / 2);
    bar.resize(340, 120);
    NIBBLER_COMPARE(bar.actionButton()->geometry().y, 8 + (120 - 48) / 2);
    // No room to spare: at the top, as ever.
    bar.resize(340, 30);
    NIBBLER_COMPARE(bar.actionButton()->geometry().y, 8);

    // A message under the title: the button moves up with the content.
    bar.resize(340, 110);
    bar.setMessage("The server stopped.");
    const int content = bar.heightForWidth(340);
    NIBBLER_VERIFY(content > 48 && content < 110);
    NIBBLER_COMPARE(bar.actionButton()->geometry().y, 8 + (110 - content) / 2);
    bar.setMessage("");

    bar.setTitle("The server stopped while it was starting, and its log says a great deal more");
    NIBBLER_COMPARE(bar.heightForWidth(340), 48);
    bar.setCentered(false);
    bar.resize(340, 110);
    NIBBLER_COMPARE(bar.actionButton()->geometry().y, 8);
}

// A cover over the speed chart's plot -- the flyout's error -- puts the
// drawing on it away and takes the plot's clicks, inside the side insets;
// the chart's size stays.
NIBBLER_TEST_CASE(speedChart_coverLiesOverThePlot)
{
    SpeedChart chart;
    chart.setInsets(10, 8, 10);
    auto* drawing = new Widget;
    chart.setPlotWidget(drawing);
    chart.setPlotWidgetShown(true);
    chart.setPlotClickable(true);
    auto* cover = new Widget;
    chart.setPlotCover(cover);
    const Size hint = chart.sizeHint();
    chart.resize(360, hint.height);
    int clicks = 0;
    ScopedConnection connection = chart.plotClicked.connect([&clicks] { ++clicks; });
    const Rect plot = chart.plotRect();
    click(&chart, plot.center());
    NIBBLER_COMPARE(clicks, 1);
    NIBBLER_VERIFY(cover->isHidden());
    NIBBLER_VERIFY(!drawing->isHidden());

    chart.setPlotCoverShown(true);
    NIBBLER_VERIFY(chart.plotCoverShown());
    NIBBLER_VERIFY(!cover->isHidden());
    NIBBLER_VERIFY(drawing->isHidden());
    NIBBLER_VERIFY(chart.plotWidgetShown());
    NIBBLER_COMPARE(chart.sizeHint(), hint);
    const Rect at = cover->geometry();
    NIBBLER_COMPARE(at, chart.plotCoverRect());
    NIBBLER_COMPARE(at.x, 10);
    NIBBLER_COMPARE(at.width, 360 - 20);
    NIBBLER_COMPARE(at.y, plot.y);
    NIBBLER_COMPARE(at.height, plot.height - quickSettingsStyle().chartGap);
    click(&chart, plot.center());
    click(&chart, Point(2, plot.y + 2));
    NIBBLER_COMPARE(clicks, 1);

    chart.setPlotCoverShown(false);
    NIBBLER_VERIFY(cover->isHidden());
    NIBBLER_VERIFY(!drawing->isHidden());
    click(&chart, plot.center());
    NIBBLER_COMPARE(clicks, 2);
}

NIBBLER_TEST_CASE(scrollArea_movesItsContent)
{
    TestRoot root;
    root.resize(300, 200);
    auto* area = new ScrollArea(&root);
    area->setGeometry(Rect(0, 0, 300, 200));
    auto* content = new Widget;
    content->setFixedHeight(1000);
    // Something 600 px down the content, to be brought into view.
    auto* mark = new Widget(content);
    mark->setGeometry(Rect(0, 600, 100, 40));
    area->setContent(content);
    NIBBLER_COMPARE(area->content(), content);
    root.activateLayout();

    // At the area's width, as tall as it asks; the bar over its right edge,
    // shown as there is something to scroll to.
    NIBBLER_COMPARE(content->geometry(), Rect(0, 0, 300, 1000));
    NIBBLER_COMPARE(area->maximumScroll(), 800);
    Widget* bar = area->children().back();
    NIBBLER_VERIFY(bar != content);
    NIBBLER_COMPARE(bar->geometry(), Rect(288, 0, 12, 200));
    NIBBLER_VERIFY(bar->isVisible());

    // A notch of the wheel towards the user scrolls 48 px down; the content
    // moves up.
    WheelEvent down;
    down.pos = Point(10, 10);
    down.deltaY = -1.0f;
    content->dispatchWheel(down);
    NIBBLER_VERIFY(down.accepted);
    NIBBLER_COMPARE(area->scrollPosition(), 48);
    NIBBLER_COMPARE(content->geometry().y, -48);
    // Never past either end.
    WheelEvent up;
    up.pos = Point(10, 10);
    up.deltaY = 5.0f;
    area->dispatchWheel(up);
    NIBBLER_COMPARE(area->scrollPosition(), 0);
    area->setScrollPosition(5000);
    NIBBLER_COMPARE(area->scrollPosition(), 800);
    area->setScrollPosition(-3);
    NIBBLER_COMPARE(area->scrollPosition(), 0);

    // Brought into view with 16 px round it: from above, its foot at the
    // area's foot; from below, its top at the area's top; already in view,
    // left where it is.
    area->ensureVisible(mark);
    NIBBLER_COMPARE(area->scrollPosition(), 600 + 40 + 16 - 200);
    area->setScrollPosition(800);
    area->ensureVisible(mark);
    NIBBLER_COMPARE(area->scrollPosition(), 600 - 16);
    area->setScrollPosition(500);
    area->ensureVisible(mark);
    NIBBLER_COMPARE(area->scrollPosition(), 500);

    // A press on the bar beside the thumb pages towards it: the area's
    // height less 48 px.
    area->setScrollPosition(0);
    click(bar, Point(6, 150));
    NIBBLER_COMPARE(area->scrollPosition(), 152);
    // The thumb dragged moves the content with it, and no further than
    // the ends.
    press(bar, Point(6, 50));
    MouseEvent move;
    move.pos = Point(6, 1050);
    move.buttons = static_cast<int>(MouseButton::Left);
    bar->dispatchMouseMove(move);
    NIBBLER_COMPARE(area->scrollPosition(), 800);
    move.pos = Point(6, 50);
    bar->dispatchMouseMove(move);
    NIBBLER_COMPARE(area->scrollPosition(), 152);
    release(bar, Point(6, 50));

    // Content shorter than the area: nothing to scroll, the wheel goes
    // on to the parent, and the bar goes.
    content->setFixedHeight(100);
    root.activateLayout();
    NIBBLER_COMPARE(area->maximumScroll(), 0);
    NIBBLER_COMPARE(area->scrollPosition(), 0);
    NIBBLER_COMPARE(content->geometry(), Rect(0, 0, 300, 200));
    NIBBLER_VERIFY(!bar->isVisible());
    WheelEvent nothing;
    nothing.deltaY = -1.0f;
    area->dispatchWheel(nothing);
    NIBBLER_VERIFY(!nothing.accepted);
}

NIBBLER_TEST_CASE(separator_isALine)
{
    Separator across;
    NIBBLER_COMPARE(across.sizeHint().height, 1);
    NIBBLER_COMPARE(across.horizontalPolicy(), SizePolicy::Expanding);
    NIBBLER_COMPARE(across.verticalPolicy(), SizePolicy::Fixed);
    Separator down(Separator::Orientation::Vertical);
    NIBBLER_COMPARE(down.sizeHint().width, 1);
    NIBBLER_COMPARE(down.verticalPolicy(), SizePolicy::Expanding);
    NIBBLER_COMPARE(down.horizontalPolicy(), SizePolicy::Fixed);
}

// ---------------------------------------------------------------------
// Icons and painting
// ---------------------------------------------------------------------

namespace {

void checkIcon(const std::string& name)
{
    NIBBLER_DATA_ROW(name);
    const std::string_view svg = Resources::data(":/nibbler/icons/" + name + ".svg");
    NIBBLER_VERIFY(!svg.empty());
    NIBBLER_VERIFY(svg.find("<svg") != std::string_view::npos);
    // Drawn on WinUI's 16 px grid.
    NIBBLER_VERIFY(svg.find("viewBox=\"0 0 16 16\"") != std::string_view::npos);
}

// Every widget, in one column, painted into a draw list of the test's own,
// set up as a frame sets up the window's.
void checkPaints(Widget& root, WindowStyle style)
{
    NIBBLER_DATA_ROW(style == WindowStyle::Dark ? "Dark" : "Light");
    ThemeManager::instance().setWindowStyle(style);
    ImDrawList list(ImGui::GetDrawListSharedData());
    list._ResetForNewFrame();
    list._SetPixelDensity(1.0f);
    list.PushClipRect(ImVec2(0, 0), ImVec2(800, 1400));
    list.PushTexture(ImGui::GetIO().Fonts->TexRef);
    {
        Painter painter(&list, PointF(0, 0), RectF(0, 0, 800, 1400));
        root.render(painter);
    }
    NIBBLER_VERIFY(list.VtxBuffer.Size > 1000);
    NIBBLER_VERIFY(list.IdxBuffer.Size > 1000);
    // Every clip pushed was popped.
    NIBBLER_COMPARE(list._ClipRectStack.Size, 1);
}

} // namespace

NIBBLER_TEST_CASE(icons_areEmbedded)
{
    for (const char* name : { "play", "stop", "check", "dismiss", "info", "warning", "folder",
                              "download", "open", "settings", "eye", "back", "reset" })
        checkIcon(name);
}

NIBBLER_TEST_CASE(everyWidgetPaints_inBothSchemes)
{
    ImDrawListSharedData* shared = ImGui::GetDrawListSharedData();
    shared->SetCircleTessellationMaxError(ImGui::GetStyle().CircleTessellationMaxError);
    shared->CurveTessellationMaxError = ImGui::GetStyle().CurveTessellationMaxError;
    shared->InitialFlags = ImDrawListFlags_AntiAliasedLines | ImDrawListFlags_AntiAliasedFill;

    TestRoot root;
    root.resize(800, 1400);
    auto* column = new VBoxLayout(&root);
    auto* label = new Label("A label that wraps across its width as it has to.");
    label->setWordWrap(true);
    column->addWidget(label);
    auto* steps = new StepIndicator({ "Welcome", "Connection", "Finish" });
    steps->setCurrentIndex(1);
    column->addWidget(steps);
    auto* buttons = new Widget;
    auto* row = new HBoxLayout(buttons);
    for (const PushButton::Kind kind : { PushButton::Kind::Standard, PushButton::Kind::Accent,
                                         PushButton::Kind::Subtle, PushButton::Kind::Hyperlink }) {
        auto* button = new PushButton(kindName(kind), kind);
        button->setIcon(":/nibbler/icons/download.svg");
        row->addWidget(button);
    }
    auto* play = new PushButton;
    play->setKind(PushButton::Kind::Accent);
    play->setIcon(":/nibbler/icons/play.svg");
    play->setRound(true);
    play->setFixedSize(40, 40);
    row->addWidget(play);
    auto* disabled = new PushButton("Disabled", PushButton::Kind::Accent);
    disabled->setEnabled(false);
    row->addWidget(disabled);
    column->addWidget(buttons);
    auto* box = new CheckBox("Checked");
    box->setChecked(true);
    column->addWidget(box);
    column->addWidget(new CheckBox("Clear"));
    RadioGroup group;
    for (const char* text : { "One", "Two" }) {
        auto* radio = new RadioButton(text);
        group.addButton(radio);
        column->addWidget(radio);
    }
    group.setSelectedIndex(0);
    auto* determinate = new ProgressBar;
    determinate->setValue(0.4);
    column->addWidget(determinate);
    auto* running = new ProgressBar;
    running->setIndeterminate(true);
    column->addWidget(running);
    auto* paused = new ProgressBar;
    paused->setIndeterminate(true);
    paused->setState(ProgressBar::State::Error);
    column->addWidget(paused);
    column->addWidget(new ProgressRing(32));
    for (const InfoBar::Severity severity :
         { InfoBar::Severity::Informational, InfoBar::Severity::Success,
           InfoBar::Severity::Warning, InfoBar::Severity::Error }) {
        auto* info = new InfoBar(severity, "Title", "A message that says what happened.");
        info->setAction("Open");
        column->addWidget(info);
    }
    auto* card = new Card;
    card->contentLayout()->addWidget(new Label("On a card"));
    column->addWidget(card);
    auto* tile = new StatTile;
    tile->setCaption("Download");
    tile->setValue("12.4");
    tile->setUnit("Mbit/s");
    tile->setSamples({ 1.0, 3.0, std::nullopt, 2.0, 5.0, 4.0, std::nullopt, 3.5 });
    tile->setFixedSize(160, 100);
    column->addWidget(tile);
    auto* quick = new Readout;
    quick->setCaption("Writing");
    quick->setValue("52.3");
    quick->setUnit("tok/s");
    quick->setSamples({ 1.0, 3.0, std::nullopt, 2.0, 5.0, 4.0 });
    column->addWidget(quick);
    column->addWidget(new Separator);
    // Text boxes and switches side by side, to keep the column in the
    // list's height: one with text, one with its placeholder, a password,
    // one marked invalid, one disabled; a switch on and one off.
    auto* inputs = new Widget;
    auto* inputRow = new HBoxLayout(inputs);
    auto* filled = new TextField;
    filled->setText("8085");
    inputRow->addWidget(filled);
    auto* empty = new TextField;
    empty->setPlaceholder("Placeholder");
    inputRow->addWidget(empty);
    auto* secret = new TextField;
    secret->setPassword(true);
    secret->setText("secret");
    inputRow->addWidget(secret);
    auto* wrong = new TextField;
    wrong->setText("70000");
    wrong->setInvalid(true);
    inputRow->addWidget(wrong);
    auto* off = new TextField;
    off->setText("Disabled");
    off->setEnabled(false);
    inputRow->addWidget(off);
    column->addWidget(inputs);
    auto* switches = new Widget;
    auto* switchRow = new HBoxLayout(switches);
    auto* on = new ToggleSwitch;
    on->setOn(true);
    switchRow->addWidget(on);
    switchRow->addWidget(new ToggleSwitch);
    // Sliders: one part way along, one disabled at its end.
    auto* slider = new Slider;
    slider->setStepCount(10);
    slider->setValue(6);
    switchRow->addWidget(slider);
    auto* stuck = new Slider;
    stuck->setStepCount(10);
    stuck->setValue(9);
    stuck->setEnabled(false);
    switchRow->addWidget(stuck);
    auto* scroll = new ScrollArea;
    auto* scrolled = new Widget;
    scrolled->setFixedHeight(400);
    auto* scrolledLayout = new VBoxLayout(scrolled);
    scrolledLayout->addWidget(new Label("Scrolled"));
    scroll->setContent(scrolled);
    scroll->setFixedSize(200, 60);
    switchRow->addWidget(scroll);
    column->addWidget(switches);
    for (const StatusGlyph::Kind kind :
         { StatusGlyph::Kind::Success, StatusGlyph::Kind::Warning, StatusGlyph::Kind::Error,
           StatusGlyph::Kind::Info, StatusGlyph::Kind::Neutral, StatusGlyph::Kind::Pending })
        column->addWidget(new StatusGlyph(kind));
    root.activateLayout();
    NIBBLER_VERIFY(label->height() > 0);
    NIBBLER_VERIFY(tile->sparkline()->height() > 0);
    NIBBLER_VERIFY(quick->sparkline()->height() > 0);
    NIBBLER_VERIFY(filled->height() == 32 && secret->revealButton()->isVisible());
    NIBBLER_VERIFY(scroll->maximumScroll() > 0);

    for (const WindowStyle style : { WindowStyle::Dark, WindowStyle::Light })
        checkPaints(root, style);
    ThemeManager::instance().setWindowStyle(WindowStyle::Dark);
}

NIBBLER_TEST_CASE(navigationView_hidesAnItemAndKeepsTheIndices)
{
    NavigationView nav;
    nav.addItem("Home", ":/nibbler/icons/home.svg");
    nav.addItem("Model", ":/nibbler/icons/home.svg");
    nav.addItem("W4 side file", ":/nibbler/icons/home.svg");
    nav.addItem("Benchmark", ":/nibbler/icons/home.svg");
    std::vector<int> selections;
    ScopedConnection connection = nav.selectionChanged.connect([&selections](int index) { selections.push_back(index); });

    // Hidden, the others keep their indices; shown again, it is back.
    nav.setItemHidden(2, true);
    NIBBLER_VERIFY(nav.isItemHidden(2));
    NIBBLER_VERIFY(!nav.isItemHidden(1));
    NIBBLER_COMPARE(nav.count(), 4);
    NIBBLER_COMPARE(nav.itemText(3), std::string("Benchmark"));
    nav.setItemHidden(2, false);
    NIBBLER_VERIFY(!nav.isItemHidden(2));

    // The selected item hidden: Home is selected instead, and says so.
    nav.setSelectedIndex(2);
    nav.setItemHidden(2, true);
    NIBBLER_COMPARE(nav.selectedIndex(), 0);
    NIBBLER_COMPARE(selections, (std::vector<int> { 2, 0 }));
    // Out of range: nothing.
    nav.setItemHidden(9, true);
    NIBBLER_VERIFY(!nav.isItemHidden(9));
}
