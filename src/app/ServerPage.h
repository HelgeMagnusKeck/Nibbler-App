#pragma once

// The server's own settings: the network, how models are loaded, thinking,
// pictures, and where conversations are saved.

#include "FormPage.h"
#include "server/ServerSettings.h"

#include <functional>
#include <map>
#include <string>
#include <vector>

namespace nibbler {

class TextField;
class ToggleSwitch;
class Window;

class ServerPage : public FormPage
{
public:
    // `owner`, the dialogs' window, may be null (the tests).
    ServerPage(ServerController* controller, Window* owner, Widget* parent = nullptr);

    bool canSave() const override;
    bool save() override;
    void discard() override;
    void resetToDefaults() override;

    // A row by its key in the settings file ("port", "host" for the
    // network's switch): its value as text, a switch as "on" and "off".
    std::string value(const std::string& key) const;
    void setValue(const std::string& key, const std::string& value);
    std::string problem(const std::string& key) const;
    // Whether the installed server has the setting: it would not start over
    // one it does not know.
    bool isOffered(const std::string& key) const;
    // For the tests.
    std::string rowLine(const std::string& key) const;

protected:
    void showEvent() override;

private:
    struct Row {
        std::string key = {};
        std::string note = {};
        TextField* box = nullptr;
        ToggleSwitch* toggle = nullptr;
        Label* line = nullptr;
    };

    void reload();
    void fill();
    void refresh();
    // The form as settings: those saved, with the rows' values.
    ServerSettings settings() const;
    static std::map<std::string, std::string> valuesOf(const ServerSettings& settings);
    // What is worth a word about a value that is all right.
    std::string caution(const std::string& key) const;

    std::vector<Row> m_rows;
    std::map<std::string, std::string> m_saved;
    std::map<std::string, std::string> m_form;
    bool m_filling = false;
};

} // namespace nibbler
