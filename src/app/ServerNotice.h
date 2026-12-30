#pragma once

// What is to be said about the server above everything else -- it failed,
// something is missing, a restart or an update waits -- and what can be
// done about it: for Home's, the Models page's and the flyout's info bars.

#include "widgets/InfoBar.h"

#include <optional>
#include <string>

namespace nibbler {

class ServerController;

struct ServerNotice {
    enum class Page { Home, Models };
    enum class Act { None, Start, Restart, Setup, Models, Update };

    InfoBar::Severity severity = InfoBar::Severity::Informational;
    std::string title;
    std::string message;
    // The button's text; empty for none.
    std::string action;
    Act act = Act::None;

    // The most pressing one; none where all is well.
    static std::optional<ServerNotice> of(const ServerController& controller, Page page);
    // Into the bar, which hides without one.
    static void show(const std::optional<ServerNotice>& notice, InfoBar* bar);
    // Does what the controller can do itself: Start, Restart, Update. The
    // others lead to a page, for the caller to show.
    void run(ServerController& controller) const;
};

} // namespace nibbler
