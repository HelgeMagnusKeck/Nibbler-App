#pragma once

// The pieces the setup's cards of the servers beside Qwen's are made of
// (MistralSetupCards, CascadeSetupCards): a card's head, a folder choice's
// row, and a size as the cards write it.

#include "PageKit.h"
#include "core/utils/StringUtils.h"
#include "ui/Layout.h"
#include "widgets/Label.h"
#include "widgets/PushButton.h"
#include "widgets/StatusGlyph.h"

#include <cstdint>
#include <string>

namespace nibbler::SetupCardParts {

inline std::string gib(int64_t bytes)
{
    return format("%.1f GB", static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0));
}

// A card's head, as the Qwen server's card has it: the glyph, the title
// over a line, a button at the right.
struct Head {
    Widget* row;
    StatusGlyph* glyph;
    Label* title;
    Label* detail;
    PushButton* button;
};

inline Head head(Widget* parent)
{
    Head h;
    h.row = PageKit::row(parent, 12);
    h.glyph = new StatusGlyph(h.row);
    h.row->layout()->addWidget(h.glyph, 0, AlignVCenter);
    Widget* text = PageKit::column(h.row, 2);
    h.title = PageKit::label(text, "", TextStyle::BodyStrong);
    h.detail = PageKit::label(text, "", TextStyle::Caption, TextRole::Secondary, true);
    text->layout()->addWidget(h.title);
    text->layout()->addWidget(h.detail);
    h.row->layout()->addWidget(text, 1, AlignVCenter);
    h.button = new PushButton("Change", PushButton::Kind::Standard, h.row);
    h.row->layout()->addWidget(h.button, 0, AlignVCenter);
    return h;
}

// A folder choice's row, under its radio button: the picker's button, then
// the folder and what it holds, with a glyph.
struct FolderRow {
    Widget* body;
    PushButton* pick;
    StatusGlyph* glyph;
    Label* line;
};

inline FolderRow folderRow(Widget* parent, int indent)
{
    FolderRow f;
    f.body = PageKit::column(parent, 0);
    f.body->layout()->setContentsMargins(indent, 0, 0, 0);
    Widget* row = PageKit::row(f.body, 12);
    f.pick = new PushButton("Choose folder", PushButton::Kind::Standard, row);
    f.pick->setIcon(":/nibbler/icons/folder.svg");
    row->layout()->addWidget(f.pick, 0, AlignVCenter);
    f.glyph = new StatusGlyph(row);
    row->layout()->addWidget(f.glyph, 0, AlignVCenter);
    f.line = PageKit::label(row, "", TextStyle::Caption, TextRole::Secondary, true);
    row->layout()->addWidget(f.line, 1, AlignVCenter);
    f.body->layout()->addWidget(row);
    return f;
}

} // namespace nibbler::SetupCardParts
