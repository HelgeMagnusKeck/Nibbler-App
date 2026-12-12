#pragma once

#include "AnimationTicker.h"
#include "ThemedWidget.h"

namespace nibbler {

// A progress bar as WinUI 3 draws one: a 1 px track across the width in
// the strong stroke colour, and over it a 3 px indicator with rounded
// ends, from the left edge to the value -- in the accent while running, in
// the caution colour paused, in the critical colour on an error.
//
// Indeterminate, two segments chase across it as WinUI's do -- while it
// runs. Paused or failed, an indeterminate bar is a full bar in its
// state's colour, standing still.
//
// It animates only while it is indeterminate, running and on the screen
// (AnimationTicker): a bar at rest, or hidden, asks for no frames.
//
// It stretches across the width it is given and is 3 px tall.
class ProgressBar : public ThemedWidget
{
public:
    enum class State { Running, Paused, Error };

    explicit ProgressBar(Widget* parent = nullptr);

    // How far along, 0 to 1; anything outside is taken to the nearer end,
    // and a value that is no number to 0.
    double value() const { return m_value; }
    void setValue(double value);

    bool isIndeterminate() const { return m_indeterminate; }
    void setIndeterminate(bool indeterminate);

    State state() const { return m_state; }
    void setState(State state);

    // Whether frames are being asked for, for the animation.
    bool isAnimating() const { return m_ticker.isRunning(); }

    Size sizeHint() const override;
    Size minimumSizeHint() const override;

protected:
    void paintEvent(Painter& painter) override;
    void showEvent() override;
    void hideEvent() override;

private:
    bool wantsAnimation() const;

    double m_value = 0.0;
    bool m_indeterminate = false;
    State m_state = State::Running;
    AnimationTicker m_ticker;
};

} // namespace nibbler
