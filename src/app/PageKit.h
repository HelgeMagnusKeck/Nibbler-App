#pragma once

#include "theme/Theme.h"
#include "theme/Typography.h"
#include "ui/Widget.h"
#include "widgets/Label.h"

#include <string>

namespace nibbler {

class Layout;

// The small pieces the application's pages are put together from: room
// that grows, room of a fixed size, a row or a column without margins, a
// label in one call, and the application's mark.
namespace PageKit {

// Between a page's cards.
inline constexpr int kCardGap = 12;

// A widget that takes the room left over in its row or column.
Widget* stretch(Widget* parent);
// A widget that takes `width` x `height` and nothing more.
Widget* space(Widget* parent, int width, int height);

// A widget holding a row (HBoxLayout) or a column (VBoxLayout) without
// margins, `spacing` apart; its layout is the returned widget's layout().
Widget* row(Widget* parent, int spacing);
Widget* column(Widget* parent, int spacing);

// A label in `style` and `role`; wrapping, with height for width, where
// `wrap` says so.
Label* label(Widget* parent, const std::string& text, TextStyle style = TextStyle::Body,
             TextRole role = TextRole::Primary, bool wrap = false);

} // namespace PageKit

// The application's icon, `size` square: the mark the executable carries
// -- a white glyph -- in the theme's text colour.
class AppMark : public Widget
{
public:
    explicit AppMark(int size, Widget* parent = nullptr);

protected:
    void paintEvent(Painter& painter) override;

private:
    int m_size;
};

} // namespace nibbler
