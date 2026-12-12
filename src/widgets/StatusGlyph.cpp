#include "StatusGlyph.h"

#include "ProgressRing.h"
#include "icons/IconEngine.h"
#include "theme/ThemeManager.h"

#include <algorithm>
#include <cmath>

namespace nibbler {

namespace {

// The glyph in a mark is drawn at three quarters of the circle: the
// glyphs' artwork keeps its own margin inside its square.
constexpr float kGlyphShare = 0.75f;

} // namespace

StatusGlyph::StatusGlyph(Widget* parent)
    : StatusGlyph(Kind::None, parent)
{
}

StatusGlyph::StatusGlyph(Kind kind, Widget* parent)
    : ThemedWidget(parent)
    , m_ring(new ProgressRing(16, this))
{
    setSizePolicy(SizePolicy::Fixed, SizePolicy::Fixed);
    // The ring is part of the mark; a press goes to what the mark is on.
    setAttributeTransparentForMouse(true);
    m_ring->setAttributeTransparentForMouse(true);
    m_ring->hide();
    setKind(kind);
}

void StatusGlyph::setKind(Kind kind)
{
    m_kind = kind;
    m_ring->setVisible(kind == Kind::Pending);
    update();
}

void StatusGlyph::setGlyphSize(int size)
{
    if (m_size == size)
        return;
    m_size = size;
    m_ring->setRingSize(size);
    placeRing();
    updateGeometry();
    update();
}

Size StatusGlyph::sizeHint() const
{
    return Size(m_size, m_size);
}

Size StatusGlyph::minimumSizeHint() const
{
    return sizeHint();
}

void StatusGlyph::resizeEvent(const Size& oldSize, const Size& newSize)
{
    placeRing();
    ThemedWidget::resizeEvent(oldSize, newSize);
}

void StatusGlyph::placeRing()
{
    m_ring->setGeometry(Rect((width() - m_size) / 2, (height() - m_size) / 2, m_size, m_size));
}

void StatusGlyph::paintMark(Painter& painter, const RectF& box, Kind kind)
{
    if (kind == Kind::None || kind == Kind::Pending)
        return;
    const Theme& t = theme();
    const float diameter = std::min(box.width, box.height);
    const PointF centre = box.center();

    Color fill;
    const char* glyph = nullptr;
    switch (kind) {
    case Kind::Success: fill = t.successColor;        glyph = ":/nibbler/icons/check.svg"; break;
    case Kind::Warning: fill = t.cautionColor;        glyph = ":/nibbler/icons/warning.svg"; break;
    case Kind::Error:   fill = t.criticalColor;       glyph = ":/nibbler/icons/dismiss.svg"; break;
    case Kind::Info:    fill = t.accentFill;          glyph = ":/nibbler/icons/info.svg"; break;
    case Kind::Neutral: fill = t.controlStrongStroke; break;
    default: return;
    }
    painter.fillCircle(centre, diameter / 2.0f, fill);

    if (!glyph) {
        // Neutral: a dash across the middle.
        const float length = std::round(diameter * 0.5f);
        const float thickness = std::max(1.0f, std::round(diameter / 10.0f));
        painter.fillRect(RectF(centre.x - length / 2.0f, centre.y - thickness / 2.0f, length,
                               thickness),
                         t.textOnAccentColor);
        return;
    }
    const int size = static_cast<int>(std::lround(diameter * kGlyphShare));
    const Rect square(static_cast<int>(std::lround(centre.x - size / 2.0f)),
                      static_cast<int>(std::lround(centre.y - size / 2.0f)), size, size);
    IconEngine::paint(painter, square, IconSpec::svgIcon(glyph, size), t.textOnAccentColor);
}

void StatusGlyph::paintEvent(Painter& painter)
{
    const RectF box((width() - m_size) / 2.0f, (height() - m_size) / 2.0f,
                    static_cast<float>(m_size), static_cast<float>(m_size));
    paintMark(painter, box, m_kind);
}

} // namespace nibbler
