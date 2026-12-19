// The WinUI drop-down list: the closed box, drawn as a Standard push button
// is, and the list of its items in a popup window of its own that comes up
// under it, never takes the focus and goes away as WinUI's light dismiss
// does.
#include "ComboBox.h"

#include "ControlPainter.h"
#include "core/Timer.h"
#include "icons/IconEngine.h"
#include "theme/PlatformStyle.h"
#include "theme/ThemeManager.h"
#include "theme/Typography.h"
#include "ui/Application.h"
#include "ui/Font.h"
#include "ui/Window.h"

#include <imgui.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#endif

#include <algorithm>
#include <utility>

namespace nibbler {

namespace {

// WinUI's drop-down glyph: 12 px, 14 px in from the right edge, in the
// secondary text colour (ComboBoxDropDownGlyph).
constexpr int kChevronSize = 12;
constexpr int kChevronEnd = 14;
// Between the text and the chevron, at the least.
constexpr int kChevronGap = 8;
// WinUI's least ComboBox width (ComboBoxThemeMinWidth).
constexpr int kMinimumWidth = 64;

// A row of the list: the item's 32 px box (11/5/11/7 padding round a
// 20 px line) and 2 px above and below it (ComboBoxItem's margin), and
// 4 px either side of the box.
constexpr int kRowHeight = 36;
constexpr int kRowInsetX = 4;
constexpr int kRowInsetY = 2;
// Above the first row and below the last, inside the popup's edge.
constexpr int kListPadding = 2;
// Between the box and the list.
constexpr int kListGap = 4;

} // namespace

// The open list: a popup window (Window::Kind::Popup) painting the rows
// itself and taking their clicks. Not a widget a caller ever sees.
class ComboBoxPopup : public Window
{
public:
    explicit ComboBoxPopup(ComboBox* owner)
        : Window(Kind::Popup)
        , m_owner(owner)
    {
        // Plain moves, for the row under the pointer.
        setMouseTracking(true);
    }

    // Shows the list for the owner's items at `geometry` (logical units,
    // on the screen), the current item marked and nothing under the
    // pointer yet.
    void open(const Rect& geometry)
    {
        m_hoverRow = -1;
        m_pressRow = -1;
        m_downRow = -1;
        m_closing = false;
        setScreenGeometry(geometry);
        showWindow();
        update();
    }

    void dismiss()
    {
        m_closing = false;
        if (isWindowVisible())
            hideWindow();
    }

    bool takesFocus() const override { return false; }

    void platformWindowShown() override
    {
        // Never the foreground window, clicked or not: the window the box
        // is in keeps the focus, and with it its active look and its Mica,
        // as WinUI's list -- part of that window -- leaves them. GLFW made
        // the window unfocused and shows it without activating it
        // (GLFW_FOCUS_ON_SHOW); this keeps a click from activating it.
#ifdef _WIN32
        if (auto* hwnd = static_cast<HWND>(platformHandleRaw())) {
            const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
            SetWindowLongPtrW(hwnd, GWL_EXSTYLE, style | WS_EX_NOACTIVATE);
        }
#else
        // On X11 a click still focuses it: the window manager decides, and
        // the box's window takes the focus back once a row is chosen
        // (choose()).
#endif
    }

protected:
    void paintEvent(Painter& painter) override
    {
        watchForDismissal();

        const Theme& t = theme();
        // Square: DWM rounds the window and draws its edge and shadow, as
        // for the tray flyout (NativeWindow::initPopup()). Solid, not
        // acrylic: a window that is never active would show acrylic's
        // inactive fallback, a flat grey.
        painter.fillRect(RectF(rect()), t.flyoutBackground);

        const ControlStyle style = controlStyle();
        const NavigationStyle nav = navigationStyle();
        const Font font = Typography::body();
        const FontMetrics metrics(font);
        const std::vector<std::string>& items = m_owner->items();
        const int current = m_owner->currentIndex();
        for (int i = 0; i < static_cast<int>(items.size()); ++i) {
            const Rect row = rowRect(i);
            if (row.y >= height())
                break;
            const RectF box(static_cast<float>(row.x + kRowInsetX),
                            static_cast<float>(row.y + kRowInsetY),
                            static_cast<float>(row.width - 2 * kRowInsetX),
                            static_cast<float>(row.height - 2 * kRowInsetY));
            const bool selected = i == current;
            const bool pressed = i == m_pressRow && i == m_hoverRow;
            const bool hovered = i == m_hoverRow;

            // WinUI's ComboBoxItem: the subtle fills, the current item
            // resting on the one a hovered item shows, and a shade further
            // under the pointer, as the navigation pane does.
            Color fill;
            if (pressed)
                fill = selected ? t.subtleFillHover : t.subtleFillPressed;
            else if (hovered)
                fill = selected ? t.subtleFillPressed : t.subtleFillHover;
            else if (selected)
                fill = t.subtleFillHover;
            painter.fillRoundedRect(box, static_cast<float>(style.controlCornerRadius), fill);

            if (selected) {
                const float pillHeight = static_cast<float>(nav.pillHeight);
                const float pillWidth = static_cast<float>(nav.pillWidth);
                painter.fillRoundedRect(RectF(box.x, box.y + (box.height - pillHeight) / 2.0f,
                                              pillWidth, pillHeight),
                                        pillWidth / 2.0f, t.accentFill);
            }

            const float left = box.x + static_cast<float>(style.buttonPadding.left);
            const int room = static_cast<int>(box.right() - left)
                           - style.buttonPadding.right;
            const std::string text = metrics.elidedText(items[static_cast<size_t>(i)], room);
            if (!text.empty()) {
                painter.save();
                painter.setFont(font);
                painter.setPen(pressed ? t.secondaryForegroundColor : t.primaryForegroundColor);
                painter.drawText(RectF(left, box.y, static_cast<float>(room) + 1.0f, box.height),
                                 AlignLeft | AlignVCenter, text);
                painter.restore();
            }
        }
    }

    void enterEvent(const Point& pos) override
    {
        setHoverRow(rowAt(pos));
        Window::enterEvent(pos);
    }

    void leaveEvent() override
    {
        setHoverRow(-1);
        Window::leaveEvent();
    }

    void mouseMoveEvent(MouseEvent& e) override
    {
        setHoverRow(rowAt(e.pos));
    }

    void mousePressEvent(MouseEvent& e) override
    {
        if (e.button != MouseButton::Left)
            return;
        m_pressRow = rowAt(e.pos);
        update();
    }

    void mouseReleaseEvent(MouseEvent& e) override
    {
        if (e.button != MouseButton::Left)
            return;
        const int row = m_pressRow;
        m_pressRow = -1;
        update();
        // Only a release on the row pressed counts, as for a button.
        if (row < 0 || rowAt(e.pos) != row)
            return;
        // Not now, inside this window's input pass: what the choice sets
        // off may delete the box, and this window with it.
        m_closing = true;
        ComboBox* owner = m_owner;
        Timer::singleShot(0, owner, [owner, row] { owner->choose(row); });
    }

private:
    Rect rowRect(int index) const
    {
        return Rect(0, kListPadding + index * kRowHeight, width(), kRowHeight);
    }

    int rowAt(const Point& pos) const
    {
        if (pos.x < 0 || pos.x >= width() || pos.y < kListPadding)
            return -1;
        const int index = (pos.y - kListPadding) / kRowHeight;
        return index < static_cast<int>(m_owner->items().size()) ? index : -1;
    }

    void setHoverRow(int row)
    {
        if (row == m_hoverRow)
            return;
        m_hoverRow = row;
        update();
    }

    // Where the pointer is over the list, from the system itself: the
    // list window's rectangle and the cursor, both in physical pixels.
    // ImGui's idea of the window under the pointer is not to be relied on
    // for a window that never takes the focus: a click on a row read as a
    // click outside put the list away before the row could be taken.
    // Returns the row, -1 over the list but on no row, -2 off the list.
    int rowUnderCursor() const
    {
#ifndef _WIN32
        // The pointer relative to the list's own window, which X11 reports
        // for any window wherever the pointer is; in the window's pixels.
        auto* window = static_cast<GLFWwindow*>(platformHandle());
        if (!window)
            return -2;
        double cx = 0, cy = 0;
        int w = 0, h = 0;
        glfwGetCursorPos(window, &cx, &cy);
        glfwGetWindowSize(window, &w, &h);
        if (cx < 0 || cy < 0 || cx >= w || cy >= h)
            return -2;
        const int y = static_cast<int>(cy * height() / std::max(1, h));
        const int x = static_cast<int>(cx * width() / std::max(1, w));
        return rowAt(Point(x, y));
#else
        auto* hwnd = static_cast<HWND>(platformHandleRaw());
        POINT cursor {};
        RECT area {};
        if (!hwnd || !GetCursorPos(&cursor) || !GetWindowRect(hwnd, &area) || !PtInRect(&area, cursor))
            return -2;
        const int physical = std::max<int>(1, area.bottom - area.top);
        const int y = static_cast<int>((cursor.y - area.top) * static_cast<long long>(height()) / physical);
        const int x = static_cast<int>((cursor.x - area.left) * static_cast<long long>(width())
                                       / std::max<int>(1, area.right - area.left));
        return rowAt(Point(x, y));
#endif
    }

    // Light dismiss, by hand, since the list never has the focus to lose:
    // a press or the wheel anywhere but over the list, or Escape. A row is
    // taken here too, on a release over the row pressed, whether or not
    // the window's own mouse events came. Asked here because the list
    // paints every frame it is up, after every window has had its input --
    // a press on the box itself has put the list away by now. Done on the
    // next turn: this is the middle of the list's own paint.
    void watchForDismissal()
    {
        if (m_closing)
            return;
        const ImGuiIO& io = ImGui::GetIO();
        const int under = rowUnderCursor();
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            m_downRow = under;
        if (ImGui::IsMouseReleased(ImGuiMouseButton_Left) && under >= 0 && under == m_downRow) {
            m_closing = true;
            ComboBox* owner = m_owner;
            const int row = under;
            Timer::singleShot(0, owner, [owner, row] { owner->choose(row); });
            return;
        }
        const bool outside = under == -2;
        const bool pressOutside = outside
            && (ImGui::IsMouseClicked(ImGuiMouseButton_Left)
                || ImGui::IsMouseClicked(ImGuiMouseButton_Right)
                || ImGui::IsMouseClicked(ImGuiMouseButton_Middle));
        const bool wheelOutside = outside && (io.MouseWheel != 0.0f || io.MouseWheelH != 0.0f);
        if (!pressOutside && !wheelOutside && !ImGui::IsKeyPressed(ImGuiKey_Escape, false))
            return;
        m_closing = true;
        Timer::singleShot(0, this, [this] { dismiss(); });
    }

    ComboBox* m_owner;
    int m_hoverRow = -1;
    int m_pressRow = -1;
    // The row the left button went down on, as watchForDismissal() saw it.
    int m_downRow = -1;
    // Put away already, on the next turn: nothing more to ask.
    bool m_closing = false;
};

// ---------------------------------------------------------------------
// ComboBox
// ---------------------------------------------------------------------

ComboBox::ComboBox(Widget* parent)
    : ThemedWidget(parent)
{
    setSizePolicy(SizePolicy::Fixed, SizePolicy::Fixed);
}

ComboBox::~ComboBox()
{
    m_windowActive.disconnect();
    m_windowMoved.disconnect();
    // A window of its own, with no parent to delete it.
    if (m_popup)
        m_popup->dismiss();
    delete m_popup;
}

void ComboBox::setItems(const std::vector<std::string>& items)
{
    closePopup();
    m_items = items;
    if (m_current >= static_cast<int>(m_items.size()))
        m_current = -1;
    updateGeometry();
    update();
}

void ComboBox::setCurrentIndex(int index)
{
    if (index < -1 || index >= static_cast<int>(m_items.size()))
        index = -1;
    if (index == m_current)
        return;
    m_current = index;
    update();
    if (m_popup)
        m_popup->update();
}

std::string ComboBox::currentText() const
{
    return m_current >= 0 ? m_items[static_cast<size_t>(m_current)] : std::string();
}

bool ComboBox::isPopupVisible() const
{
    return m_popup && m_popup->isWindowVisible();
}

int ComboBox::contentWidth() const
{
    const FontMetrics metrics(Typography::body());
    int widest = 0;
    for (const std::string& item : m_items)
        widest = std::max(widest, metrics.horizontalAdvance(item));
    return widest + kChevronGap + kChevronSize + kChevronEnd;
}

Size ComboBox::sizeHint() const
{
    const ControlStyle style = controlStyle();
    const int width = 2 * style.controlBorderWidth + style.buttonPadding.left + contentWidth();
    return Size(std::max(width, kMinimumWidth), style.controlHeight);
}

Size ComboBox::minimumSizeHint() const
{
    return Size(kMinimumWidth, controlStyle().controlHeight);
}

void ComboBox::paintEvent(Painter& painter)
{
    const Theme& t = theme();
    const ControlStyle style = controlStyle();
    const bool enabled = isEnabled();
    const bool pressed = enabled && m_pressed;
    const bool hovered = enabled && m_hovered;

    // A Standard push button's box (PushButton::look()): lying flat --
    // one edge colour all round -- pressed or disabled.
    const Color fill = !enabled ? t.controlFillDisabled
                     : pressed  ? t.controlFillPressed
                     : hovered  ? t.controlFillHover
                                : t.controlFill;
    const Color bottom = enabled && !pressed ? t.controlStrokeBottom : t.controlStroke;
    ControlPainter::paintBox(painter, RectF(rect()), static_cast<float>(style.controlCornerRadius),
                             fill, t.controlStroke, bottom);

    const int chevronX = width() - kChevronEnd - kChevronSize;
    const IconSpec chevron = IconSpec::svgIcon(":/nibbler/icons/chevron-down.svg", kChevronSize);
    IconEngine::paint(painter, Rect(chevronX, (height() - kChevronSize) / 2, kChevronSize, kChevronSize),
                      chevron, enabled ? t.secondaryForegroundColor : t.disabledForegroundColor);

    const int left = style.controlBorderWidth + style.buttonPadding.left;
    const int room = chevronX - kChevronGap - left;
    const std::string current = currentText();
    if (current.empty() || room <= 0)
        return;
    const Font font = Typography::body();
    const std::string text = FontMetrics(font).elidedText(current, room);
    painter.save();
    painter.setFont(font);
    painter.setPen(!enabled ? t.disabledForegroundColor
                   : pressed ? t.secondaryForegroundColor
                             : t.primaryForegroundColor);
    painter.drawText(RectF(static_cast<float>(left), 0.0f, static_cast<float>(room) + 1.0f,
                           static_cast<float>(height())),
                     AlignLeft | AlignVCenter, text);
    painter.restore();
}

void ComboBox::enterEvent(const Point& pos)
{
    m_hovered = true;
    update();
    ThemedWidget::enterEvent(pos);
}

void ComboBox::leaveEvent()
{
    m_hovered = false;
    m_pressed = false;
    update();
    ThemedWidget::leaveEvent();
}

void ComboBox::mousePressEvent(MouseEvent& e)
{
    if (e.button != MouseButton::Left) {
        ThemedWidget::mousePressEvent(e);
        return;
    }
    // A press on the box while the list is up puts it away, as in WinUI;
    // the release that follows leaves it so.
    m_pressClosed = isPopupVisible();
    if (m_pressClosed)
        closePopup();
    m_pressed = true;
    update();
}

void ComboBox::mouseReleaseEvent(MouseEvent& e)
{
    if (e.button != MouseButton::Left) {
        ThemedWidget::mouseReleaseEvent(e);
        return;
    }
    const bool wasPressed = m_pressed;
    m_pressed = false;
    update();
    const bool closedByPress = std::exchange(m_pressClosed, false);
    if (wasPressed && !closedByPress && rect().contains(e.pos))
        openPopup();
}

void ComboBox::enabledChangeEvent()
{
    if (!isEnabled()) {
        m_pressed = false;
        closePopup();
    }
    update();
    ThemedWidget::enabledChangeEvent();
}

void ComboBox::hideEvent()
{
    // Hidden itself, or with its page or its window: no list left behind.
    m_pressed = false;
    m_hovered = false;
    closePopup();
    ThemedWidget::hideEvent();
}

void ComboBox::openPopup()
{
    Window* host = window();
    if (m_items.empty() || !host || !Application::instanceOrNull())
        return;
    if (!m_popup)
        m_popup = new ComboBoxPopup(this);

    // Everything in logical units on the desktop, which is what a popup is
    // placed in (platform/DisplayScale.h): the box's corner through its
    // window's place, and the work area of the screen it is on.
    const Point corner = mapToGlobal(Point(0, 0));
    const Rect work = Application::instance().screenAt(corner).availableGeometry;
    const ControlStyle style = controlStyle();
    const int listWidth = std::max(width(), 2 * kRowInsetX + style.buttonPadding.left
                                                + contentWidth() - kChevronGap - kChevronSize
                                                - kChevronEnd + style.buttonPadding.right);
    const int wanted = 2 * kListPadding + static_cast<int>(m_items.size()) * kRowHeight;

    // Below the box; above it where the screen has no room below, and on
    // the roomier side, cut to it, where neither has room for all.
    const int workBottom = work.y + work.height;
    const int roomBelow = workBottom - (corner.y + height() + kListGap);
    const int roomAbove = corner.y - kListGap - work.y;
    const bool below = roomBelow >= wanted || roomBelow >= roomAbove;
    const int listHeight = std::max(kRowHeight, std::min(wanted, below ? roomBelow : roomAbove));
    const int y = below ? corner.y + height() + kListGap : corner.y - kListGap - listHeight;
    // Kept on the screen sideways too.
    const int workRight = work.x + work.width;
    const int x = std::max(work.x, std::min(corner.x, workRight - listWidth));

    m_popup->open(Rect(x, y, listWidth, listHeight));

    // The list goes as the window it belongs to loses the focus or moves.
    m_windowActive.disconnect();
    m_windowMoved.disconnect();
    m_windowActive = host->activeChanged.connect(this, [this](bool active) {
        // Not when the list itself took the focus after all: a click on a
        // row is on its way.
#ifdef _WIN32
        const void* list = m_popup ? m_popup->platformHandleRaw() : nullptr;
        if (!active && !(list && GetForegroundWindow() == static_cast<HWND>(const_cast<void*>(list))))
            closePopup();
#else
        auto* list = m_popup ? static_cast<GLFWwindow*>(m_popup->platformHandle()) : nullptr;
        if (!active && !(list && glfwGetWindowAttrib(list, GLFW_FOCUSED)))
            closePopup();
#endif
    });
    m_windowMoved = host->windowMoved.connect(this, [this] { closePopup(); });
}

void ComboBox::closePopup()
{
    m_windowActive.disconnect();
    m_windowMoved.disconnect();
    if (m_popup)
        m_popup->dismiss();
}

void ComboBox::choose(int index)
{
    closePopup();
    // The window the box is in active again, should the list have taken
    // the focus from it.
    if (Window* host = window(); host && !host->isActiveWindow())
        host->activateWindow();
    if (index < 0 || index >= static_cast<int>(m_items.size()))
        return;
    setCurrentIndex(index);
    activated.emit(index);
}

} // namespace nibbler
