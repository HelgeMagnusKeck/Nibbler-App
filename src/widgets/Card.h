#pragma once

#include "ThemedWidget.h"

namespace nibbler {

class Layout;

// A card, as WinUI lays content out on one: the card fill inside a 1 px
// edge (Theme::cardBackground, cardStroke), its corners rounded by 8 px
// (the overlay radius) unless set otherwise.
//
// Its content goes in its layout as usual: the card makes a VBoxLayout of
// its own, contentLayout(), with the card's padding -- 16 px on every side
// unless set otherwise -- as the layout's margins and 8 px between its
// widgets:
//
//     auto* card = new Card(this);
//     card->contentLayout()->addWidget(new Label("Title", TextStyle::BodyStrong));
//
// For another arrangement, hand it a layout of your own through
// setContentLayout(), which applies the padding to it; Widget::setLayout()
// would leave the padding out.
class Card : public ThemedWidget
{
public:
    explicit Card(Widget* parent = nullptr);

    // The layout the content goes in.
    Layout* contentLayout() const { return layout(); }
    // Replaces it, taking ownership, with the padding applied.
    void setContentLayout(Layout* layout);

    int cornerRadius() const { return m_cornerRadius; }
    void setCornerRadius(int radius);

    // The room between the edge and the content, on every side.
    int padding() const { return m_padding; }
    void setPadding(int padding);

protected:
    void paintEvent(Painter& painter) override;

private:
    int m_cornerRadius;
    int m_padding;
};

} // namespace nibbler
