#pragma once

// Cards as Windows 11 Settings' Home and pages draw them: parts on the
// card's fill, 2 px apart, the page's ground between them; a card may open
// and close under a header of its own.

#include "core/Signal.h"
#include "ui/Layout.h"
#include "widgets/ThemedWidget.h"

#include <memory>
#include <vector>

namespace nibbler {

class ExpanderHeader;
class Label;

// A part of a card: the card's fill, the card's outer corners rounded.
class CardPart : public ThemedWidget
{
public:
    explicit CardPart(Widget* parent);

    // RoundCorners flags; none for a part between two others.
    int corners() const { return m_corners; }
    void setCorners(int corners);

    // How far the work it stands for is, 0 to 1, as a progress bar shows
    // it: a second ground, a light, see-through accent over the card's
    // fill, from the left across that share of the part, its whole height.
    // Below zero for none.
    double progress() const { return m_progress; }
    void setProgress(double progress);

    // The expander header whose body it is, where it is one's: shown only
    // while that header -- and any it is in itself -- is open.
    ExpanderHeader* owner() const { return m_owner; }
    void setOwner(ExpanderHeader* owner) { m_owner = owner; }

protected:
    void paintEvent(Painter& painter) override;

private:
    int m_corners = 0;
    double m_progress = -1.0;
    ExpanderHeader* m_owner = nullptr;
};

// A card's header that opens and closes the card, as WinUI's Expander
// does: the whole header answers to the pointer -- lit under it, more held
// down -- and a click on it opens or closes the parts under it. A click on
// a control in it (addControl()) is the control's, even on one disabled.
// Its chevron, at the right, points where the card goes. It is the card's
// top part: closed, it is the whole card and rounds every corner.
class ExpanderHeader : public CardPart
{
public:
    // The room the chevron takes at the right, inside the layout's margin:
    // a 32 px square for it, as WinUI's expander has, and 8 more apart from
    // a control before it.
    static constexpr int kChevronRoom = 40;

    // `edge`: the room right of the chevron's, the content's right margin.
    ExpanderHeader(int edge, Widget* parent);

    bool isOpen() const { return m_open; }
    // Shows or hides the parts under the header.
    void setOpen(bool open);
    void addBody(CardPart* part);
    // Leaves a part of the body out, or takes it in again: one left out
    // stays hidden while the card is open, and the last one shown rounds
    // the card's bottom corners.
    void setPartShown(CardPart* part, bool shown);
    void addControl(Widget* control);
    // Every part of its card, top to bottom (CardBuilder's): what an open
    // or a close lays out again -- which parts show, and the corners of
    // the first and the last shown -- for headers in headers too.
    void setCardParts(std::shared_ptr<std::vector<CardPart*>> parts) { m_cardParts = std::move(parts); }
    // Lays the card out again as the headers' states say.
    void arrangeCard() { arrange(); }
    // Open, and every header it is in open too.
    bool isShownOpen() const;
    // Whether `part` is left out by its header (setPartShown()).
    bool leavesOut(const CardPart* part) const;

    // A click opened (true) or closed it.
    Signal<bool> toggled;

protected:
    void paintEvent(Painter& painter) override;
    void enterEvent(const Point& pos) override;
    void leaveEvent() override;
    void mousePressEvent(MouseEvent& e) override;
    void mouseReleaseEvent(MouseEvent& e) override;

private:
    bool overControl(const Point& pos) const;
    // The body's visibility and every part's corners, after a change.
    void arrange();

    std::vector<CardPart*> m_body;
    std::vector<CardPart*> m_left;
    std::vector<Widget*> m_controls;
    std::shared_ptr<std::vector<CardPart*>> m_cardParts;
    int m_edge;
    bool m_open = true;
    bool m_hovered = false;
    bool m_pressed = false;
};

// A card put together part by part, top to bottom; finish() rounds its
// outer corners.
class CardBuilder
{
public:
    // A part's room at the sides, and a header's above and below its title.
    static constexpr int kSide = 16;
    static constexpr int kHeaderPad = 12;
    // A row's least height: one line, and a name with a line under it.
    static constexpr int kRowHeight = 48;
    static constexpr int kTallRowHeight = 62;

    explicit CardBuilder(Widget* parent);

    // A part laid out as a row or a column, with its margins and its least
    // height.
    CardPart* add(bool row, const Margins& margins, int minHeight);
    // The header that opens and closes the card, laid out as a row (or a
    // column): the first part. Its margins are the content's; the chevron's
    // room is added at the right. The parts added after it are its body.
    ExpanderHeader* expander(const Margins& margins, bool row = true);
    // Headers made from here on open and close the card (ExpanderHeader),
    // their trailing widgets taking their own clicks; the parts after one
    // are its body.
    void setCollapsible(bool collapsible) { m_collapsible = collapsible; }
    // The card's title on a part of its own.
    void header(const char* title);
    // A header that carries a state and actions, as Windows 11 Settings'
    // card headers do: the title at the left, the state right after it on
    // the same line in secondary text (`status`, for the caller to fill;
    // none where `withStatus` is false), and the `trailing` widgets --
    // buttons, a switch -- at the right edge, each centred on the line.
    // The state takes the room between and is cut short with an ellipsis
    // where it runs out, so it never pushes the actions off. As tall as a
    // header with a title alone, unless a trailing widget is taller than
    // the title and its padding together. Its part shows the progress of
    // what the card stands for as any part does (CardPart::setProgress()).
    struct Header {
        CardPart* part = nullptr;
        Label* title = nullptr;
        Label* status = nullptr;
    };
    Header header(const char* title, const std::vector<Widget*>& trailing, bool withStatus = true);
    // A row: the name at the left, a value at the right.
    Label* valueRow(const char* name);
    // A row: the name with a line under it -- returned, for the caller to
    // fill -- and a control at the right.
    Label* detailRow(const char* name, Widget* control, bool wrap = false);
    // The same row, its line wrapped, as a header that opens and closes the
    // rows added after it, closed at first. The control works either way.
    ExpanderHeader* detailExpander(const char* name, Widget* control, Label** line);
    // The part added last.
    CardPart* lastPart() const { return m_parts.back(); }
    Widget* finish();

private:
    CardPart* place(CardPart* part, bool row, const Margins& margins, int minHeight);
    // A detail row's name, line (returned) and control, into its part.
    static Label* fillDetail(CardPart* part, const char* name, Widget* control, bool wrap);

    Widget* m_card;
    std::vector<CardPart*> m_parts;
    std::shared_ptr<std::vector<CardPart*>> m_shared = std::make_shared<std::vector<CardPart*>>();
    ExpanderHeader* m_expander = nullptr;
    // The first expander of the card, which lays the whole card out.
    ExpanderHeader* m_firstExpander = nullptr;
    bool m_collapsible = false;
};

} // namespace nibbler
