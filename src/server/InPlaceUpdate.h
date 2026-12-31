#pragma once

// A server for one model in the folder this one goes to: it is stopped, its
// settings get another name, from where OldInstallations takes them over,
// and its files without a successor go. The model files stay. The
// installers of the server do the same.

#include "ServerLayout.h"

#include <functional>
#include <string>

namespace nibbler::InPlaceUpdate {

// Whether settings.json is still the earlier server's: it names no model and
// has a setting this server never had. It can be so beside this server's
// program too, where its package was unpacked over the earlier one.
bool hasEarlierSettings(const ServerLayout& layout);

// The settings of the server whose place this one took; empty where it took
// none. `rules`: the text of earlier-settings.json.
std::string keptSettings(const ServerLayout& layout, const std::string& rules);

// Asks the server that runs from the folder to end and waits for that.
// False where it goes on running.
bool stop(const ServerLayout& layout, const std::function<bool()>& cancelled);

// Gives the earlier server's settings.json the name it is kept under. False,
// `error` a phrase, where that failed; then nothing was changed.
bool keepSettings(const ServerLayout& layout, const std::string& rules, std::string* error);

// Makes room for this server. False, `error` a phrase, where the settings
// could not be kept; then nothing was changed.
bool clear(const ServerLayout& layout, const std::string& rules, std::string* error);

} // namespace nibbler::InPlaceUpdate
