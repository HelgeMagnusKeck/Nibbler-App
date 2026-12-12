#pragma once

#include "ThemedWidget.h"

namespace nibbler {

class ProgressRing;

// A small mark for the state of something, as WinUI's InfoBar draws its
// severity: a filled circle in the status colour with a glyph in the
// colour that stands on it -- a check for success, an exclamation mark for
// a warning, a cross for an error, an i for information, a dash for
// neutral (on the strong stroke colour) -- or, pending, a progress ring.
// None draws nothing but keeps its room, so a column of marks stays
// aligned while some are still to come.
//
// 16 px unless set otherwise.
class StatusGlyph : public ThemedWidget
{
public:
    enum class Kind { None, Pending, Success, Warning, Error, Info, Neutral };

    explicit StatusGlyph(Widget* parent = nullptr);
    explicit StatusGlyph(Kind kind, Widget* parent = nullptr);

    Kind kind() const { return m_kind; }
    void setKind(Kind kind);

    // The mark's width and height.
    int glyphSize() const { return m_size; }
    void setGlyphSize(int size);

    Size sizeHint() const override;
    Size minimumSizeHint() const override;

    // Draws the mark for `kind` into `box`: the circle as wide as the box
    // is high, centred in it. Pending and None draw nothing -- a ring is a
    // widget of its own.
    static void paintMark(Painter& painter, const RectF& box, Kind kind);

protected:
    void paintEvent(Painter& painter) override;
    void resizeEvent(const Size& oldSize, const Size& newSize) override;

private:
    void placeRing();

    Kind m_kind = Kind::None;
    int m_size = 16;
    ProgressRing* m_ring;
};

} // namespace nibbler
