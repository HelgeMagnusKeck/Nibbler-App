#pragma once

#include "ThemedWidget.h"

#include <string>
#include <vector>

namespace nibbler {

// Where a wizard is: its steps across the width, each a 24 px circle with
// its name under it, the circles joined by 1 px lines. A step done shows a
// check in an accent circle, the current one its number in an accent
// circle, one still to come its number in a circle outlined in the strong
// stroke colour. The names are in Caption and the secondary colour, the
// current one's in Body Strong and the primary colour; the lines up to the
// current step are in the accent, the rest in the strong stroke colour.
//
// Each step has an equal share of the width, its circle in the middle of
// it and its name cut short with an ellipsis where it would run over.
class StepIndicator : public ThemedWidget
{
public:
    enum class StepState { Done, Current, Upcoming };

    explicit StepIndicator(Widget* parent = nullptr);
    explicit StepIndicator(std::vector<std::string> steps, Widget* parent = nullptr);

    const std::vector<std::string>& steps() const { return m_steps; }
    // The current step stays where it was, within the new steps.
    void setSteps(std::vector<std::string> steps);
    int count() const { return static_cast<int>(m_steps.size()); }

    // The current step: 0 to count() - 1, anything outside taken to the
    // nearer end; -1 with no steps.
    int currentIndex() const { return m_current; }
    void setCurrentIndex(int index);

    // Before the current step, the current one, or after it; Upcoming for
    // an index out of range.
    StepState stateOf(int index) const;

    Size sizeHint() const override;
    Size minimumSizeHint() const override;

protected:
    void paintEvent(Painter& painter) override;

private:
    std::vector<std::string> m_steps;
    int m_current = -1;
};

} // namespace nibbler
