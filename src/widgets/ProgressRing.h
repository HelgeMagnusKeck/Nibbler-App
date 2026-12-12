#pragma once

#include "AnimationTicker.h"
#include "ThemedWidget.h"

namespace nibbler {

// An indeterminate progress ring as WinUI 3 draws one: an accent arc with
// rounded ends turning round the circle, growing and shrinking as it goes.
// 32 px across unless set otherwise -- 16 and 20 are WinUI's smaller ones
// (ControlStyle) -- with a stroke an eighth of that.
//
// It animates while it is active and on the screen (AnimationTicker);
// inactive, it draws nothing and asks for no frames.
class ProgressRing : public ThemedWidget
{
public:
    explicit ProgressRing(Widget* parent = nullptr);
    explicit ProgressRing(int size, Widget* parent = nullptr);

    // The ring's width and height.
    int ringSize() const { return m_size; }
    void setRingSize(int size);

    bool isActive() const { return m_active; }
    void setActive(bool active);

    // Whether frames are being asked for, for the animation.
    bool isAnimating() const { return m_ticker.isRunning(); }

    Size sizeHint() const override;
    Size minimumSizeHint() const override;

protected:
    void paintEvent(Painter& painter) override;
    void showEvent() override;
    void hideEvent() override;

private:
    int m_size;
    bool m_active = true;
    AnimationTicker m_ticker;
};

} // namespace nibbler
