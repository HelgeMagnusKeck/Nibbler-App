#pragma once

#include "Card.h"

#include <optional>
#include <string>
#include <vector>

namespace nibbler {

class Sparkline;

// A figure on a card, for a glance: a caption in Caption and the secondary
// colour, the value under it in Subtitle and the primary colour with its
// unit after it in Caption, on the same baseline, and a Sparkline of its
// recent history filling the rest. Made to sit two to a row in a 360 px
// flyout, at about 160 x 100; the card's padding is 12 px rather than 16.
//
//     auto* down = new StatTile(this);
//     down->setCaption("Download");
//     down->setValue("12.4");
//     down->setUnit("Mbit/s");
//     down->setSamples(history);
class StatTile : public Card
{
public:
    explicit StatTile(Widget* parent = nullptr);
    ~StatTile() override;

    const std::string& caption() const;
    void setCaption(const std::string& caption);

    const std::string& value() const;
    void setValue(const std::string& value);

    const std::string& unit() const;
    void setUnit(const std::string& unit);

    // The sparkline's series and its scale's floor (Sparkline).
    void setSamples(std::vector<std::optional<double>> samples);
    void setFloor(double floor);
    Sparkline* sparkline() const { return m_sparkline; }

private:
    class Header;
    Header* m_header;
    Sparkline* m_sparkline;
};

} // namespace nibbler
