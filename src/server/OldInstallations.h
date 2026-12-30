#pragma once

// The installations of a server for each model, from before one server held
// them all: their settings become entries of this server's. They stay as
// they are, and their model files are used where they lie. What became of
// each setting is said by a file of the server's installation.

#include "Kernels.h"
#include "ServerSettings.h"
#include "core/settings/ServerAppSettings.h"

#include <string>
#include <vector>

namespace nibbler {

struct TakenOver {
    // The settings given, with what was found in them.
    ServerSettings settings;
    // The models added, by their names in the settings.
    std::vector<std::string> models;
    // What was not taken over, a sentence each.
    std::vector<std::string> notes;
};

namespace OldInstallations {

// Whether there is one, beside the folder of `layout` or where the
// application kept it.
bool any(const ServerLayout& layout, const EarlierServerSettings& kept);

// The kernels their models need, by name.
std::vector<std::string> kernels(const ServerLayout& layout, const EarlierServerSettings& kept);

// Every model found that `settings` has not got yet, added to them, each
// option under the name of the kernel's own; an option its kernel has not
// got becomes a note. Where `settings` had no model, the port, the network
// and the key are those of the installation used last, whose model becomes
// the default one. Reads small files and looks for the model's.
TakenOver takeOver(const ServerLayout& layout, const EarlierServerSettings& kept, const std::vector<Kernel>& kernels,
                   const std::vector<ModelCard>& cards, const std::vector<std::string>& pcGpus,
                   ServerSettings settings);

} // namespace OldInstallations
} // namespace nibbler
