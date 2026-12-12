#pragma once

#include "ThemedWidget.h"

namespace nibbler {

// A line between parts of a page: 1 px in the divider colour
// (Theme::dividerStroke), across its width when horizontal, down its height
// when vertical, in the middle of whatever room the layout gives it. It
// asks for a pixel's room across the line and stretches along it.
class Separator : public ThemedWidget
{
public:
    enum class Orientation { Horizontal, Vertical };

    explicit Separator(Widget* parent = nullptr);
    explicit Separator(Orientation orientation, Widget* parent = nullptr);

    Orientation orientation() const { return m_orientation; }
    void setOrientation(Orientation orientation);

    Size sizeHint() const override;
    Size minimumSizeHint() const override;

protected:
    void paintEvent(Painter& painter) override;

private:
    Orientation m_orientation = Orientation::Horizontal;
};

} // namespace nibbler
