// The main window's navigation pane and the room for its pages, after
// WinUI's NavigationView in its Left mode, as Windows 11's Settings app
// shows it.

#include "NavigationView.h"

#include "Button.h"
#include "icons/IconEngine.h"
#include "icons/IconSpec.h"
#include "theme/PlatformStyle.h"
#include "theme/ThemeManager.h"
#include "theme/Typography.h"
#include "ui/Event.h"
#include "ui/Font.h"
#include "ui/Layout.h"
#include "ui/Painter.h"

#include <algorithm>

namespace nibbler {

namespace {
// A step above WinUI's 16, at the user's wish; the title bar's pane
// toggle draws its glyph at the same size (TitleBarStyle::paneToggleGlyph).
constexpr int kIconSize = 20;
// The text's room before the item's right end.
constexpr int kTextEnd = 8;
} // namespace

// An item of the pane: a 20 px icon centred in the first 40, the text
// after it where there is room for it, on a subtle fill
// under the pointer and while selected (WinUI's NavigationViewItem: the
// secondary subtle fill under the pointer and selected, the tertiary one
// pressed and under the pointer while selected).
class NavigationView::Item : public ThemedWidget
{
public:
    Item(const std::string& text, const std::string& icon, Widget* parent)
        : ThemedWidget(parent)
        , m_text(text)
        , m_icon(IconSpec::svgIcon(icon, kIconSize))
    {
        setFixedHeight(navigationStyle().itemHeight);
    }

    Signal<> clicked;

    const std::string& text() const { return m_text; }

    void setSelected(bool selected)
    {
        if (selected == m_selected)
            return;
        m_selected = selected;
        update();
    }

    Size sizeHint() const override
    {
        const NavigationStyle style = navigationStyle();
        const int text = m_text.empty() ? 0
            : FontMetrics(Typography::body()).horizontalAdvance(m_text) + kTextEnd;
        return Size(m_text.empty() ? style.iconColumn : style.textLeft + text, style.itemHeight);
    }

    Size minimumSizeHint() const override
    {
        const NavigationStyle style = navigationStyle();
        return Size(style.iconColumn, style.itemHeight);
    }

protected:
    void paintEvent(Painter& painter) override
    {
        const Theme& t = theme();
        const NavigationStyle style = navigationStyle();
        const RectF box(rect());
        const bool enabled = isEnabled();

        Color fill;
        if (enabled && m_pressed)
            fill = m_selected ? t.subtleFillHover : t.subtleFillPressed;
        else if (enabled && m_hovered)
            fill = m_selected ? t.subtleFillPressed : t.subtleFillHover;
        else if (m_selected)
            fill = t.subtleFillHover;
        // No fill at rest: an invalid colour, which paints nothing.
        painter.fillRoundedRect(box, static_cast<float>(controlStyle().controlCornerRadius), fill);

        if (m_selected) {
            const float pillHeight = static_cast<float>(style.pillHeight);
            const float pillWidth = static_cast<float>(style.pillWidth);
            painter.fillRoundedRect(RectF(0.0f, (box.height - pillHeight) / 2.0f, pillWidth, pillHeight),
                                    pillWidth / 2.0f, enabled ? t.accentFill : t.accentFillDisabled);
        }

        const Color ink = enabled ? t.primaryForegroundColor : t.disabledForegroundColor;
        IconEngine::paint(painter,
                          Rect((style.iconColumn - kIconSize) / 2, (height() - kIconSize) / 2,
                               kIconSize, kIconSize),
                          m_icon, ink);

        const int room = width() - style.textLeft - kTextEnd;
        if (!m_text.empty() && room > 0) {
            const Font font = Typography::body();
            // One screen pixel below centred on its capitals: centred, the
            // text looked high beside these icons to the user's eye (and
            // lifted, as the title is beside the pane toggle, higher still).
            const float down = 1.0f / painter.devicePixelRatio();
            painter.save();
            painter.setFont(font);
            painter.setPen(ink);
            painter.drawText(RectF(static_cast<float>(style.textLeft), down,
                                   static_cast<float>(room), box.height),
                             AlignLeft | AlignVCenter, FontMetrics(font).elidedText(m_text, room));
            painter.restore();
        }
    }

    void enterEvent(const Point& pos) override
    {
        m_hovered = true;
        update();
        ThemedWidget::enterEvent(pos);
    }

    void leaveEvent() override
    {
        m_hovered = false;
        m_pressed = false;
        update();
        ThemedWidget::leaveEvent();
    }

    void mousePressEvent(MouseEvent& e) override
    {
        if (e.button != MouseButton::Left || !isEnabled()) {
            ThemedWidget::mousePressEvent(e);
            return;
        }
        m_pressed = true;
        update();
    }

    void mouseReleaseEvent(MouseEvent& e) override
    {
        if (e.button != MouseButton::Left) {
            ThemedWidget::mouseReleaseEvent(e);
            return;
        }
        const bool wasPressed = m_pressed;
        m_pressed = false;
        update();
        // Only a release over the item counts.
        if (wasPressed && isEnabled() && rect().contains(e.pos))
            clicked.emit();
    }

private:
    std::string m_text;
    IconSpec m_icon;
    bool m_selected = false;
    bool m_hovered = false;
    bool m_pressed = false;
};

// The pane: as wide as it is open or closed, as high as the view; what
// does not fit under the items is cut off rather than holding the window
// up.
class NavigationView::Pane : public Widget
{
public:
    explicit Pane(Widget* parent)
        : Widget(parent)
    {
        setSizePolicy(SizePolicy::Fixed, SizePolicy::Preferred);
    }

    void setPaneWidth(int width)
    {
        if (width == m_width)
            return;
        m_width = width;
        updateGeometry();
    }

    Size sizeHint() const override { return Size(m_width, Widget::sizeHint().height); }
    Size minimumSizeHint() const override { return Size(m_width, 0); }

private:
    int m_width = navigationStyle().paneWidth;
};

NavigationView::NavigationView(Widget* parent)
    : Widget(parent)
{
    const NavigationStyle style = navigationStyle();

    auto* layout = new HBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_pane = new Pane(this);
    auto* column = new VBoxLayout(m_pane);
    column->setContentsMargins(style.inset, style.inset, style.inset, style.inset);
    column->setSpacing(style.itemSpacing);
    // The room under the items.
    auto* rest = new Widget(m_pane);
    rest->setSizePolicy(SizePolicy::Preferred, SizePolicy::Expanding);
    column->addWidget(rest, 1);
    layout->addWidget(m_pane);

    m_content = new Widget(this);
    auto* pages = new VBoxLayout(m_content);
    pages->setContentsMargins(0, 0, 0, 0);
    pages->setSpacing(0);
    layout->addWidget(m_content, 1);
}

NavigationView::~NavigationView() = default;

int NavigationView::addItem(const std::string& text, const std::string& icon)
{
    const int index = count();
    auto* item = new Item(text, icon, m_pane);
    // After the items before it, before the room under them.
    m_pane->layout()->insertWidget(index, item);
    m_items.push_back(item);
    item->clicked.connect(this, [this, index] { setSelectedIndex(index); });
    return index;
}

std::string NavigationView::itemText(int index) const
{
    return index >= 0 && index < count() ? m_items[static_cast<size_t>(index)]->text()
                                         : std::string();
}

void NavigationView::setItemHidden(int index, bool hidden)
{
    if (index < 0 || index >= count())
        return;
    m_items[static_cast<size_t>(index)]->setVisible(!hidden);
    m_pane->updateGeometry();
    if (hidden && index == m_selected)
        setSelectedIndex(index == 0 ? -1 : 0);
}

bool NavigationView::isItemHidden(int index) const
{
    return index >= 0 && index < count() && m_items[static_cast<size_t>(index)]->isHidden();
}

void NavigationView::setSelectedIndex(int index)
{
    if (index < -1 || index >= count() || index == m_selected)
        return;
    m_selected = index;
    for (int i = 0; i < count(); ++i)
        m_items[static_cast<size_t>(i)]->setSelected(i == index);
    selectionChanged.emit(index);
}

void NavigationView::setPaneOpen(bool open)
{
    m_open = open;
    const NavigationStyle style = navigationStyle();
    m_pane->setPaneWidth(open ? style.paneWidth : style.compactWidth);
    updateGeometry();
}

void NavigationView::setPaneToggle(Button* toggle)
{
    m_toggle = toggle;
    m_toggleAlive = toggle ? toggle->lifetime() : nullptr;
    if (!toggle)
        return;
    toggle->clicked.connect(this, [this] { setPaneOpen(!m_open); });
    showToggle();
}

void NavigationView::showEvent()
{
    Widget::showEvent();
    showToggle();
}

void NavigationView::hideEvent()
{
    Widget::hideEvent();
    showToggle();
}

void NavigationView::showToggle()
{
    if (m_toggle && m_toggleAlive && *m_toggleAlive)
        m_toggle->setVisible(!isHidden());
}

void NavigationView::resizeEvent(const Size& oldSize, const Size& newSize)
{
    Widget::resizeEvent(oldSize, newSize);
    // Open past the threshold and closed under it, as the view crosses it;
    // in between, what the hamburger made of it.
    const int wide = newSize.width >= navigationStyle().openThreshold ? 1 : 0;
    if (wide != m_wide) {
        m_wide = wide;
        setPaneOpen(wide == 1);
    }
}

} // namespace nibbler
