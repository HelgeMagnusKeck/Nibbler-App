#include "ServerNotice.h"

#include "ServerController.h"

namespace nibbler {

std::optional<ServerNotice> ServerNotice::of(const ServerController& c, Page page)
{
    using S = InfoBar::Severity;
    if (page == Page::Home && c.status().state == ServerState::Failed)
        return ServerNotice { S::Error, "Something went wrong",
                              c.status().error.empty() ? std::string("The server stopped.") : c.status().error,
                              "Try again", Act::Start };
    if (!c.installed().present)
        return ServerNotice { S::Warning, "The server is not installed", "The setup installs it.", "Set up", Act::Setup };
    if (!c.settingsError().empty())
        return ServerNotice { S::Error, "The settings cannot be read", c.settingsError(), "", Act::None };
    if (!c.kernelsError().empty())
        return ServerNotice { S::Error, "The server does not say what it can run", c.kernelsError(), "Repair", Act::Setup };
    if (c.settings().models.empty() && !c.installing() && page == Page::Home)
        return ServerNotice { S::Warning, "No model yet", "Download one, or choose the folder of one.", "Models",
                              Act::Models };
    if (c.restarting())
        return ServerNotice { S::Informational, "Restarting", "The server takes up the new settings.", "", Act::None };
    if (c.restartNeeded())
        return ServerNotice { S::Warning, "Restart needed", "The server goes on with its old settings until then.",
                              "Restart now", Act::Restart };
    if (page == Page::Home && c.updateAvailable() && !c.serverInstallRunning())
        return ServerNotice { S::Informational, "An update is available",
                              "Server " + c.release()->version + " is out."
                                  + (c.serverActive() ? " The update restarts the server." : ""),
                              "Update", Act::Update };
    return std::nullopt;
}

void ServerNotice::show(const std::optional<ServerNotice>& notice, InfoBar* bar)
{
    if (!notice) {
        bar->hide();
        return;
    }
    bar->setSeverity(notice->severity);
    bar->setTitle(notice->title);
    bar->setMessage(notice->message);
    bar->setAction(notice->action);
    bar->show();
}

void ServerNotice::run(ServerController& controller) const
{
    switch (act) {
    case Act::Start: controller.start(); break;
    case Act::Restart: controller.restart(); break;
    case Act::Update: controller.installServer(); break;
    case Act::None:
    case Act::Setup:
    case Act::Models: break;
    }
}

} // namespace nibbler
