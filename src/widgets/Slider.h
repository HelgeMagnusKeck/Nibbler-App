#pragma once

#include "ThemedWidget.h"
#include "core/Signal.h"

namespace nibbler {

// A slider as WinUI 3 draws one, of fixed steps: a track 4 high rounded at
// its ends across the whole width, the part left of the thumb in the
// accent, the rest in the strong fill; the thumb, a disc 20 across in the
// solid control fill inside the control's raised edge, an accent dot in it
// that grows under the pointer and shrinks while pressed. The thumb's edge
// meets the track's ends at the first and the last step.
//
// Its value is a step's index, 0 to stepCount() - 1. A press on it takes
// the thumb to the nearest step, and a drag carries it from step to step;
// the steps lie evenly along the track, whatever they stand for. No wheel:
// the slider sits on pages that scroll, and a turn of the wheel over it
// would change the setting under a page being scrolled. No keyboard: the
// toolkit gives the keyboard to text boxes only.
class Slider : public ThemedWidget
{
public:
    explicit Slider(Widget* parent = nullptr);

    // How many steps: two at least.
    int stepCount() const { return m_steps; }
    void setStepCount(int steps);

    int value() const { return m_value; }
    // Takes the step, clamped to the steps there are, and says so
    // (valueChanged) where it changed.
    void setValue(int index);

    // The x of the thumb's centre at a step, and the step nearest an x, in
    // the slider's coordinates.
    float stepPosition(int index) const;
    int stepAt(int x) const;

    bool isHovered() const { return isEnabled() && m_hovered; }
    bool isPressed() const { return m_pressed; }

    Size sizeHint() const override;
    Size minimumSizeHint() const override;

    // The value changed, by a press, a drag or a call.
    Signal<int> valueChanged;
    // The user let go of the thumb, at this step -- also where the press
    // left the value as it was.
    Signal<int> released;

protected:
    void paintEvent(Painter& painter) override;
    void enterEvent(const Point& pos) override;
    void leaveEvent() override;
    void mousePressEvent(MouseEvent& e) override;
    void mouseMoveEvent(MouseEvent& e) override;
    void mouseReleaseEvent(MouseEvent& e) override;
    void enabledChangeEvent() override;

private:
    int m_steps = 2;
    int m_value = 0;
    bool m_hovered = false;
    bool m_pressed = false;
};

} // namespace nibbler
