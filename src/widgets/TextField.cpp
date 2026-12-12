#include "TextField.h"

#include "ControlPainter.h"
#include "PushButton.h"
#include "theme/PlatformStyle.h"
#include "theme/ThemeManager.h"
#include "theme/Typography.h"
#include "ui/Font.h"
#include "ui/Painter.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <functional>

namespace nibbler {

namespace {

// `text` cut to at most `bytes`, not inside a character.
std::string cutToLength(const std::string& text, int bytes)
{
    if (bytes < 0 || static_cast<int>(text.size()) <= bytes)
        return text;
    size_t end = static_cast<size_t>(bytes);
    while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80)
        --end;
    return text.substr(0, end);
}

// A star for every character of `text`, as the password shows it.
std::string stars(const std::string& text)
{
    size_t count = 0;
    for (const char byte : text)
        if ((static_cast<unsigned char>(byte) & 0xC0) != 0x80)
            ++count;
    return std::string(count, '*');
}

// The text box that has the keyboard, of those on the screen: a press on
// another takes it from it before the frame lays the other's input in, so
// that the press reaches the other whatever order they are painted in.
TextField* g_focused = nullptr;
// Every text box there is, for Tab to find the next one by.
std::vector<TextField*> g_fields;

// Every text box under `root` on show, in the order a page reads them.
void collectFields(Widget* root, std::vector<TextField*>& out)
{
    for (Widget* child : root->children()) {
        if (child->isHidden())
            continue;
        const auto known = std::find(g_fields.begin(), g_fields.end(), child);
        if (known != g_fields.end())
            out.push_back(*known);
        else
            collectFields(child, out);
    }
}

} // namespace

TextField::TextField(Widget* parent)
    : ThemedWidget(parent)
{
    setSizePolicy(SizePolicy::Preferred, SizePolicy::Fixed);
    setCursor(CursorShape::IBeam);
    m_buffer.assign(static_cast<size_t>(m_maxLength) + 1, '\0');
    g_fields.push_back(this);

    m_reveal = new PushButton("", PushButton::Kind::Subtle, this);
    m_reveal->setIcon(":/nibbler/icons/eye.svg");
    m_reveal->setCursor(CursorShape::Arrow);
    m_reveal->hide();
    m_reveal->clicked.connect(this, [this] {
        setRevealed(!m_revealed);
        // The keyboard stays in the box, the caret where it was.
        setFocus(false);
    });

    m_blink.setSingleShot(true);
    m_blink.timeout.connect(this, [this] { update(); });
}

TextField::~TextField()
{
    // A box made later at the same address would have the same name in
    // ImGui, and be handed this one's input.
    releaseInput();
    if (g_focused == this)
        g_focused = nullptr;
    g_fields.erase(std::remove(g_fields.begin(), g_fields.end(), this), g_fields.end());
}

void TextField::setText(const std::string& text)
{
    const std::string cut = cutToLength(text, m_maxLength);
    if (cut == m_text)
        return;
    m_text = cut;
    fillBuffer();
    // An edit in progress takes the new text up as its own.
    if (m_active)
        m_reloadRequested = true;
    update();
}

void TextField::setPlaceholder(const std::string& placeholder)
{
    if (m_placeholder == placeholder)
        return;
    m_placeholder = placeholder;
    update();
}

void TextField::setPassword(bool password)
{
    if (m_password == password)
        return;
    m_password = password;
    m_reveal->setVisible(password);
    placeReveal();
    update();
}

void TextField::setRevealed(bool revealed)
{
    if (m_revealed == revealed)
        return;
    m_revealed = revealed;
    update();
}

void TextField::setMaxLength(int bytes)
{
    bytes = std::max(1, bytes);
    if (m_maxLength == bytes)
        return;
    m_maxLength = bytes;
    m_text = cutToLength(m_text, bytes);
    m_buffer.assign(static_cast<size_t>(bytes) + 1, '\0');
    fillBuffer();
    if (m_active)
        m_reloadRequested = true;
    update();
}

void TextField::setInvalid(bool invalid)
{
    if (m_invalid == invalid)
        return;
    m_invalid = invalid;
    update();
}

void TextField::setFocus(bool selectAll)
{
    if (!isEnabled())
        return;
    m_focusRequested = true;
    m_focusSelectAll = selectAll;
    update();
}

void TextField::clearFocus()
{
    m_focusRequested = false;
    if (!m_active)
        return;
    releaseInput();
    setActive(false);
}

void TextField::releaseInput()
{
    ImGuiContext* g = ImGui::GetCurrentContext();
    if (!g || m_id == 0)
        return;
    if (g->ActiveId == m_id)
        ImGui::ClearActiveID();
    // Let go between frames, ImGui keeps the text the input had, to write
    // it into the buffer as the next frame lays the input in -- over
    // whatever setText() has put there since. The box has that text
    // already: every edit reached it in the frame it was made.
    if (g->InputTextDeactivatedState.ID == m_id)
        g->InputTextDeactivatedState.ID = 0;
}

Size TextField::sizeHint() const
{
    const ControlStyle style = controlStyle();
    return Size(std::max(style.textBoxMinWidth, 160), style.controlHeight);
}

Size TextField::minimumSizeHint() const
{
    const ControlStyle style = controlStyle();
    return Size(style.textBoxMinWidth, style.controlHeight);
}

void TextField::fillBuffer()
{
    std::fill(m_buffer.begin(), m_buffer.end(), '\0');
    std::copy(m_text.begin(), m_text.end(), m_buffer.begin());
}

RectF TextField::textArea() const
{
    const ControlStyle style = controlStyle();
    const float left = static_cast<float>(style.textBoxPadding.left);
    const float right = m_password
        ? static_cast<float>(width() - style.textBoxButtonWidth - style.textBoxButtonMargin)
        : static_cast<float>(width() - style.textBoxPadding.right);
    return RectF(left, 0.0f, std::max(0.0f, right - left), static_cast<float>(height()));
}

void TextField::placeReveal()
{
    const ControlStyle style = controlStyle();
    const int margin = style.textBoxButtonMargin;
    const int buttonHeight = std::max(0, height() - 2 * margin);
    m_reveal->setGeometry(Rect(width() - style.textBoxButtonWidth - margin, margin,
                               style.textBoxButtonWidth, buttonHeight));
}

void TextField::resizeEvent(const Size& oldSize, const Size& newSize)
{
    ThemedWidget::resizeEvent(oldSize, newSize);
    placeReveal();
}

void TextField::paintEvent(Painter& painter)
{
    const Theme& t = theme();
    const ControlStyle style = controlStyle();
    const bool enabled = isEnabled();
    const RectF box(rect());
    const float radius = static_cast<float>(style.controlCornerRadius);

    const Color fill = !enabled  ? t.controlFillDisabled
                     : m_active  ? t.controlFillInputActive
                     : m_hovered ? t.controlFillHover
                                 : t.controlFill;
    ControlPainter::paintBox(painter, box, radius, fill, t.controlStroke,
                             enabled ? t.controlStrongStroke : t.controlStroke);
    // The foot, two pixels: the accent while it is typed in, the critical
    // colour over that while the text will not do.
    if (enabled && (m_active || m_invalid)) {
        const float stroke = static_cast<float>(style.textBoxFocusStroke);
        painter.save();
        painter.setClipRect(RectF(0.0f, box.height - stroke, box.width, stroke));
        painter.fillRoundedRect(box, radius, m_invalid ? t.criticalColor : t.accentFill, RoundBottom);
        painter.restore();
    }

    const RectF area = textArea();
    if (!enabled || !paintInput(painter, area))
        paintText(painter, area);
}

void TextField::paintText(Painter& painter, const RectF& area)
{
    const Theme& t = theme();
    const bool empty = m_text.empty();
    const std::string shown = empty ? m_placeholder : (m_password && !m_revealed) ? stars(m_text) : m_text;
    if (shown.empty())
        return;
    painter.save();
    painter.setClipRect(area);
    painter.setFont(Typography::body());
    painter.setPen(!isEnabled() ? t.disabledForegroundColor
                   : empty      ? t.secondaryForegroundColor
                                : t.primaryForegroundColor);
    painter.drawText(RectF(area.x, area.y, 1.0e6f, area.height), AlignLeft | AlignVCenter, shown);
    painter.restore();
}

bool TextField::inFrame(const Painter& painter)
{
    const ImGuiContext* g = ImGui::GetCurrentContext();
    return g && g->WithinFrameScope && g->CurrentWindow
        && g->CurrentWindow->DrawList == painter.drawList();
}

bool TextField::paintInput(Painter& painter, const RectF& area)
{
    if (!inFrame(painter))
        return false;

    const Theme& t = theme();
    const FontMetrics metrics(Typography::body());
    ImFont* font = metrics.imFont();
    if (!font)
        return false;

    // Named after the widget, so each box is an input of its own.
    ImGui::PushID(this);
    const ImGuiID id = ImGui::GetID("##text");
    m_id = id;
    ImGuiContext& g = *GImGui;

    if (m_focusRequested) {
        m_focusRequested = false;
        // Taken up as the next frame starts.
        ImGui::ActivateItemByID(id);
        g.NavNextActivateFlags = m_focusSelectAll ? ImGuiActivateFlags_None
                                                  : ImGuiActivateFlags_TryToPreserveState;
        update();
    }
    if (m_reloadRequested) {
        m_reloadRequested = false;
        if (ImGuiInputTextState* state = ImGui::GetInputTextState(id))
            state->ReloadUserBufAndMoveToEnd();
    }

    // The frame ImGui hit-tests and clips the text to: the box from its
    // left edge to the eye, or to its right edge. The text in it starts
    // where the box's padding says and sits where drawText() would put it,
    // on the middle of its capitals.
    const float frameRight = m_password ? area.right() : static_cast<float>(width());
    const float capCenter = metrics.capCenter();
    const float textTop = capCenter > 0.0f
        ? std::floor(area.height / 2.0f - capCenter)
        : std::floor((area.height - metrics.renderHeight()) / 2.0f);
    const PointF at = painter.mapToList(PointF(0.0f, area.y));
    const RectF& clip = painter.clipRect();

    // Hit-tested only where the box is on show: a box scrolled half out of
    // its page takes no click on its hidden half.
    ImGui::PushClipRect(ImVec2(clip.x, clip.y), ImVec2(clip.right(), clip.bottom()), true);
    ImGui::SetCursorScreenPos(ImVec2(at.x, at.y));

    // Drawn at the size the rest of the text is: PushFont() rounds the
    // size to a whole pixel, and the page's text is drawn at the font's
    // own (FontMetrics::imSize()).
    ImGui::PushFont(font, metrics.imSize());
    g.FontSize = metrics.imSize();
    g.DrawListSharedData.FontSize = g.FontSize;
    if (g.FontBaked && g.FontBaked->Size > 0.0f)
        g.FontBakedScale = g.FontSize / g.FontBaked->Size;

    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(area.x, textTop));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0.0f);
    // The box is drawn above; ImGui draws the text, the selection and the
    // caret into it, and nothing of its own round them.
    ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_NavCursor, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Text, t.primaryForegroundColor.toImU32());
    ImGui::PushStyleColor(ImGuiCol_TextDisabled, t.secondaryForegroundColor.toImU32());
    ImGui::PushStyleColor(ImGuiCol_TextSelectedBg, t.textSelectionBackground.toImU32());
    ImGui::PushStyleColor(ImGuiCol_InputTextCursor, t.primaryForegroundColor.toImU32());

    ImGuiInputTextFlags flags = ImGuiInputTextFlags_None;
    if (m_password && !m_revealed)
        flags |= ImGuiInputTextFlags_Password;

    const int run = painter.beginTextRun(RectF(area.x, area.y, frameRight - area.x, area.height));
    const bool edited = ImGui::InputTextEx(
        "##text", m_placeholder.empty() ? nullptr : m_placeholder.c_str(), m_buffer.data(),
        static_cast<int>(m_buffer.size()), ImVec2(frameRight, area.height), flags);
    painter.endTextRun(run);

    ImGui::PopStyleColor(7);
    ImGui::PopStyleVar(3);
    ImGui::PopFont();
    ImGui::PopClipRect();
    ImGui::PopID();

    const bool active = g.ActiveId == id;
    const bool tab = active && ImGui::IsKeyPressed(ImGuiKey_Tab, false) && !g.IO.KeyCtrl
                  && !g.IO.KeyAlt;

    if (edited) {
        m_text.assign(m_buffer.data());
        postSelf([this, text = m_text] { textEdited.emit(text); });
    }
    setActive(active);

    if (active) {
        // A frame as the caret next turns on or off: ImGui shows it for
        // 0.8 s of every 1.2, and solid for a moment after each key.
        if (const ImGuiInputTextState* state = ImGui::GetInputTextState(id); state
            && g.IO.ConfigInputTextCursorBlink) {
            const float anim = state->CursorAnim;
            float next = 0.0f;
            if (anim <= 0.0f) {
                next = -anim + 0.8f;
            } else {
                const float phase = std::fmod(anim, 1.2f);
                next = phase <= 0.8f ? 0.8f - phase : 1.2f - phase;
            }
            m_blink.start(std::max(1, static_cast<int>(std::ceil(next * 1000.0f))));
        }
    }
    if (tab)
        focusNeighbour(g.IO.KeyShift ? -1 : 1);
    return true;
}

void TextField::setActive(bool active)
{
    if (active == m_active)
        return;
    m_active = active;
    if (active) {
        g_focused = this;
    } else {
        if (g_focused == this)
            g_focused = nullptr;
        m_blink.stop();
    }
    update();
    postSelf([this, active] {
        focusChanged.emit(active);
        if (!active)
            editingFinished.emit();
    });
}

void TextField::focusNeighbour(int step)
{
    Widget* root = this;
    while (root->parentWidget() && !root->isWindow())
        root = root->parentWidget();
    std::vector<TextField*> fields;
    collectFields(root, fields);
    fields.erase(std::remove_if(fields.begin(), fields.end(),
                                [this](TextField* f) { return f != this && !f->isEnabled(); }),
                 fields.end());
    const auto here = std::find(fields.begin(), fields.end(), this);
    if (fields.size() < 2 || here == fields.end())
        return;
    const int count = static_cast<int>(fields.size());
    const int index = static_cast<int>(here - fields.begin());
    TextField* next = fields[static_cast<size_t>(((index + step) % count + count) % count)];
    next->setFocus(true);
}

void TextField::enterEvent(const Point& pos)
{
    m_hovered = true;
    update();
    ThemedWidget::enterEvent(pos);
}

void TextField::leaveEvent()
{
    m_hovered = false;
    update();
    ThemedWidget::leaveEvent();
}

void TextField::mousePressEvent(MouseEvent& e)
{
    if (e.button != MouseButton::Left) {
        ThemedWidget::mousePressEvent(e);
        return;
    }
    // ImGui hands a press to the input under it only while no other
    // input has the keyboard; the other lets go of it as it sees the
    // press, which, painted after this one, would be too late.
    if (g_focused && g_focused != this)
        g_focused->clearFocus();
    // The input covers the box but for the eye, which is a button of its
    // own: ImGui places the caret itself.
}

void TextField::mouseReleaseEvent(MouseEvent& e)
{
    if (e.button != MouseButton::Left)
        ThemedWidget::mouseReleaseEvent(e);
}

void TextField::enabledChangeEvent()
{
    if (!isEnabled())
        clearFocus();
    update();
    ThemedWidget::enabledChangeEvent();
}

void TextField::hideEvent()
{
    clearFocus();
    m_hovered = false;
    ThemedWidget::hideEvent();
}

} // namespace nibbler
