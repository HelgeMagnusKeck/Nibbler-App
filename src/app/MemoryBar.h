#pragma once

// A bar of memory, as the settings page shows what the server takes: its
// name and "41.5 of 64.0 GB" on a line, the parts side by side along a
// rounded bar whose whole is the memory there is, and under it a legend of
// the parts with their sizes. Compact, as the page's header keeps it in
// sight: the name and the figure in small print, a thinner bar, no legend.

#include "widgets/ThemedWidget.h"
#include "MemoryPreview.h"
#include "theme/Color.h"

#include <string>
#include <vector>

namespace nibbler {

class MemoryBar : public ThemedWidget
{
public:
    explicit MemoryBar(Widget* parent = nullptr);

    const MemoryBarModel& model() const { return m_model; }
    void setModel(const MemoryBarModel& model);

    // Where the bar ended before (others and parts, bytes): a tick there,
    // for a preview against the settings saved. Below zero for none.
    double marker() const { return m_marker; }
    void setMarker(double bytes);

    bool compact() const { return m_compact; }
    void setCompact(bool compact);

    // The line over the bar: "41.5 of 64.0 GB", with the free rest, or
    // what is missing.
    std::string figure() const;
    // The legend's entries as they read: "Model 21.7 GB".
    std::vector<std::string> legend() const;

    Size sizeHint() const override;
    Size minimumSizeHint() const override;
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override;

protected:
    void paintEvent(Painter& painter) override;

private:
    // The legend's rows at `width`: entries, each with its colour.
    struct Entry {
        std::string text;
        Color colour;
        float x = 0;
        int row = 0;
    };
    std::vector<Entry> layoutLegend(int width) const;
    Color colourOf(MemoryColour colour) const;

    MemoryBarModel m_model;
    double m_marker = -1.0;
    bool m_compact = false;
};

} // namespace nibbler
