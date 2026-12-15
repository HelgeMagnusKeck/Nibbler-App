#include "WindowTitleBar.h"

#include "Button.h"
#include "WindowBackdrop.h"
#include "platform/NativeWindow.h"
#include "theme/ThemeManager.h"
#include "theme/Typography.h"
#include "ui/Window.h"

#include <algorithm>
#include <map>

namespace nibbler {

namespace {
// The least room a title keeps from whatever stands beside it.
constexpr int kTitleClearance = 8;
constexpr int kStartDragDistance = 4;

// The bar of each window, for forWindow(). One per window.
std::map<const Window*, WindowTitleBar*>& registry()
{
    static std::map<const Window*, WindowTitleBar*> bars;
    return bars;
}
} // namespace

WindowTitleBar::WindowTitleBar(Window* window, Widget* parent)
    : ThemedWidget(parent)
    , m_window(window)
    , m_layout(new HBoxLayout(this))
    , m_paneToggle(new Button(&ButtonStyle::windowButton, this))
    , m_minimizeButton(new Button(&ButtonStyle::windowButton, this))
    , m_maximizeButton(new Button(&ButtonStyle::windowButton, this))
    , m_closeButton(new Button(&ButtonStyle::windowCloseButton, this))
    , m_dragRegion(new Widget(this))
    , m_style(titleBarStyle())
{
    registry()[m_window] = this;

    setFixedHeight(m_style.height);
    setMouseTracking(true);

    m_layout->setContentsMargins(0, 0, 0, 0);
    m_layout->setSpacing(0);

    // First, the pane toggle, a caption button: the drag region starts
    // after it, so the hit test leaves it the window's client area and it
    // keeps its clicks. Hidden until a navigation pane asks for it.
    m_paneToggle->setFixedSize(m_style.paneToggleWidth, m_style.height);
    m_paneToggle->hide();
    m_layout->addWidget(m_paneToggle, 0, AlignTop);

    // The title is painted over the drag region rather than laid out.
    m_dragRegion->setSizePolicy(SizePolicy::Expanding, SizePolicy::Expanding);
    m_dragRegion->setAttributeTransparentForMouse(true);
    m_layout->addWidget(m_dragRegion, 1);

    // Against the window's top edge, filling the bar.
    for (Button* button : { m_minimizeButton, m_maximizeButton, m_closeButton }) {
        m_layout->addWidget(button, 0, AlignTop);
        button->setFixedSize(m_style.buttonWidth, m_style.height);
    }

    m_minimizeButton->clicked.connect(this, [this] { NativeWindow::showMinimized(m_window); });
    m_maximizeButton->clicked.connect(this, [this] { toggleMaximized(); });
    m_closeButton->clicked.connect(this, [this] { m_window->close(); });

    // Focus changes the bar's colours; a new size may mean the window was
    // maximised or restored, which changes the maximise glyph.
    m_window->activeChanged.connect(this, [this](bool) { applyForegroundColors(); });
    m_window->windowResized.connect(this, [this] { applyForegroundColors(); });

    applyForegroundColors();
}

WindowTitleBar::~WindowTitleBar()
{
    const auto it = registry().find(m_window);
    if (it != registry().end() && it->second == this)
        registry().erase(it);
}

WindowTitleBar* WindowTitleBar::forWindow(const Window* window)
{
    const auto it = registry().find(window);
    return it != registry().end() ? it->second : nullptr;
}

void WindowTitleBar::setTitle(const std::string& title)
{
    if (m_title == title)
        return;
    m_title = title;
    update();
}

void WindowTitleBar::setMaximizable(bool maximizable)
{
    if (m_maximizable == maximizable)
        return;
    m_maximizable = maximizable;
    m_maximizeButton->setVisible(maximizable);
    if (!maximizable)
        m_maximizeButton->setExtraHovered(false);
    updateGeometry();
    update();
}

void WindowTitleBar::applyForegroundColors()
{
    // The glyphs in the title's colour, quieter while the window is not
    // taking input, as Windows dims its own; on the red close, white.
    const Theme& t = theme();
    const Color glyph = m_window->isActiveWindow() ? t.titleForeground : t.titleInactiveForeground;

    const auto tint = [&](Button* button, int size, const char* svg, const Color& lit) {
        IconSpec spec = IconSpec::svgIcon(svg, size);
        spec.tinted(glyph, lit, lit);
        button->setIcon(spec);
    };

    tint(m_paneToggle, m_style.paneToggleGlyph, ":/nibbler/icons/menu.svg", t.titleForeground);
    tint(m_minimizeButton, m_style.minimizeGlyph, ":/nibbler/icons/minimize.svg",
         t.titleForeground);
    tint(m_maximizeButton, m_style.maximizeGlyph,
         NativeWindow::isMaximized(m_window) ? ":/nibbler/icons/restore.svg"
                                             : ":/nibbler/icons/maximize.svg",
         t.titleForeground);
    tint(m_closeButton, m_style.closeGlyph, ":/nibbler/icons/close.svg", Color::white());

    update();
}

void WindowTitleBar::onThemeChanged()
{
    applyForegroundColors();
    ThemedWidget::onThemeChanged();
}

void WindowTitleBar::toggleMaximized()
{
    if (NativeWindow::isMaximized(m_window))
        NativeWindow::restoreWithAnimation(m_window);
    else
        NativeWindow::maximizeWithAnimation(m_window);
    applyForegroundColors();
}

Rect WindowTitleBar::dragRegion() const
{
    return m_dragRegion->geometry();
}

bool WindowTitleBar::isDragArea(const Point& position) const
{
    return isVisible() && dragRegion().contains(position);
}

Rect WindowTitleBar::maximizeButtonRect() const
{
    if (!m_maximizeButton->isVisible())
        return {};
    return m_maximizeButton->geometry();
}

Rect WindowTitleBar::windowButtonsRect() const
{
    Rect around;
    bool any = false;
    for (const Button* button : { m_minimizeButton, m_maximizeButton, m_closeButton }) {
        if (!button->isVisible())
            continue;
        const Rect at = button->geometry();
        if (!any) {
            around = at;
            any = true;
            continue;
        }
        const int left = std::min(around.x, at.x);
        const int top = std::min(around.y, at.y);
        const int right = std::max(around.x + around.width, at.x + at.width);
        const int bottom = std::max(around.y + around.height, at.y + at.height);
        around = Rect(left, top, right - left, bottom - top);
    }
    return around;
}

Rect WindowTitleBar::paneToggleRect() const
{
    return m_paneToggle->isHidden() ? Rect() : m_paneToggle->geometry();
}

void WindowTitleBar::setMaximizeButtonHovered(bool hovered)
{
    m_maximizeButton->setExtraHovered(hovered);
}

Size WindowTitleBar::sizeHint() const
{
    return Size(0, m_style.height);
}

Size WindowTitleBar::minimumSizeHint() const
{
    int width = m_paneToggle->isHidden()
        ? m_style.titleInset
        : m_style.paneToggleWidth + m_style.paneToggleTitleGap;
    for (const Button* button : { m_minimizeButton, m_maximizeButton, m_closeButton }) {
        if (!button->isHidden())
            width += button->effectiveSizeHint().width;
    }
    return Size(width, m_style.height);
}

WindowTitleBar::TitlePlacement WindowTitleBar::titlePlacement() const
{
    TitlePlacement placement;
    if (m_title.empty())
        return placement;

    // The room the title has: after the pane toggle, or the style's inset
    // where there is none; up to the bar's own buttons.
    int left = m_style.titleInset;
    const Rect toggle = paneToggleRect();
    if (!toggle.isEmpty())
        left = toggle.x + toggle.width + m_style.paneToggleTitleGap;
    const Rect buttons = windowButtonsRect();
    const int right = buttons.isEmpty() ? width() - kTitleClearance : buttons.x - kTitleClearance;
    const int room = std::max(0, right - left);

    const FontMetrics metrics(Typography::windowTitle());
    placement.text = metrics.elidedText(m_title, room);
    const int textWidth = std::min(room, metrics.horizontalAdvance(placement.text));
    placement.rect = Rect(left, 0, textWidth, height());
    return placement;
}

void WindowTitleBar::paintEvent(Painter& painter)
{
    const Theme& t = theme();
    const bool active = m_window->isActiveWindow();

    // The title bar's colour, the inactive one while the window is not
    // taking input -- or the background effect, where there is one. Square:
    // Windows rounds the window's corners itself.
    const Color background = WindowBackdrop::behind(this) ? WindowBackdrop::pageColor(this)
                             : active ? t.titleBarBackground
                                      : t.titleBarInactiveBackground;
    painter.fillRect(RectF(rect()), background);

    const TitlePlacement title = titlePlacement();
    if (title.text.empty())
        return;
    // Level with the pane toggle's glyph to the eye (FontMetrics::opticalLift).
    const float lift = FontMetrics(Typography::windowTitle()).opticalLift();
    painter.setFont(Typography::windowTitle());
    painter.setPen(active ? t.titleForeground : t.titleInactiveForeground);
    painter.drawText(RectF(title.rect).translated(0.0f, -lift), AlignVCenter | AlignLeft, title.text);
}

void WindowTitleBar::mousePressEvent(MouseEvent& e)
{
    if (e.button == MouseButton::Left && isDragArea(e.pos)) {
        m_dragArmed = true;
        m_pressPosition = e.pos;
        // The moves have to come here, and only a grab guarantees that.
        grabMouse();
        e.accept();
        return;
    }
    ThemedWidget::mousePressEvent(e);
}

void WindowTitleBar::mouseMoveEvent(MouseEvent& e)
{
    if (!m_dragArmed) {
        ThemedWidget::mouseMoveEvent(e);
        return;
    }

    // Only once the pointer has travelled far enough to mean it.
    if ((e.pos - m_pressPosition).manhattanLength() < kStartDragDistance)
        return;
    m_dragArmed = false;
    // Windows runs the move from here, in its own loop.
    NativeWindow::startSystemMove(m_window);
}

void WindowTitleBar::mouseReleaseEvent(MouseEvent& e)
{
    m_dragArmed = false;
    releaseMouse();
    ThemedWidget::mouseReleaseEvent(e);
}

void WindowTitleBar::mouseDoubleClickEvent(MouseEvent& e)
{
    if (e.button == MouseButton::Left && isDragArea(e.pos)) {
        if (m_maximizable)
            toggleMaximized();
        return;
    }
    ThemedWidget::mouseDoubleClickEvent(e);
}

} // namespace nibbler
