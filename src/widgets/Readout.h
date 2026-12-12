#pragma once

#include "ThemedWidget.h"
#include "theme/Typography.h"

#include <optional>
#include <string>
#include <vector>

namespace nibbler {

class Sparkline;

// A figure as the tray flyout shows a speed (QuickSettingsStyle), without
// a frame, on the flyout's own ground: its name in the secondary colour;
// the figure large, Title Large, with its unit beside it in the secondary
// colour on the same baseline; and under them its last minute as a
// sparkline, the widget's full width, over a hairline baseline.
//
//   Writing
//   52.3 tok/s
//   ____/\__/\___
//
// The figure takes a size down -- Title, then Subtitle -- where it and its
// unit do not fit the width at Title Large; its baseline stays where it
// is, so the widget's height never changes with its value.
class Readout : public ThemedWidget
{
public:
    explicit Readout(Widget* parent = nullptr);
    ~Readout() override;

    const std::string& caption() const { return m_caption; }
    void setCaption(const std::string& caption);

    const std::string& value() const { return m_value; }
    void setValue(const std::string& value);

    const std::string& unit() const { return m_unit; }
    void setUnit(const std::string& unit);

    // The sparkline's series and its scale's floor (Sparkline).
    void setSamples(std::vector<std::optional<double>> samples);
    void setFloor(double floor);
    Sparkline* sparkline() const { return m_sparkline; }

    // The figure's style at the widget's width.
    TextStyle figureStyle() const;
    // Where the figure's baseline lies, and the graph under it.
    float baseline() const;
    Rect graphRect() const;

    Size sizeHint() const override;
    Size minimumSizeHint() const override;

protected:
    void paintEvent(Painter& painter) override;
    void resizeEvent(const Size& oldSize, const Size& newSize) override;

private:
    void changed();
    int availableWidth() const;

    std::string m_caption;
    std::string m_value;
    std::string m_unit;
    Sparkline* m_sparkline;
};

} // namespace nibbler
