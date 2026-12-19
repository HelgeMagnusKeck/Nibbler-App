// Linux only: where the application and the server keep their files (the
// XDG base folders, the overrides the tests use), and the UTF-8 strings
// that stand in for Windows' wide ones.
#define NIBBLER_TEST_SUITE "TestPathsLinux"
#include "NibblerTest.h"
#include "TempDir.h"

#include "core/utils/Paths.h"
#include "core/utils/WideString.h"
#include "server/ServerLayout.h"

#include <cstdlib>
#include <optional>
#include <string>

using namespace nibbler;
using nibbler::test::TempDir;

namespace {

// Sets an environment variable for one scope, and puts back what was there.
class EnvironmentScope
{
public:
    EnvironmentScope(const char* name, const char* value) : m_name(name)
    {
        if (const char* old = std::getenv(name))
            m_old = old;
        if (value)
            ::setenv(name, value, 1);
        else
            ::unsetenv(name);
    }
    ~EnvironmentScope()
    {
        if (m_old)
            ::setenv(m_name, m_old->c_str(), 1);
        else
            ::unsetenv(m_name);
    }
    EnvironmentScope(const EnvironmentScope&) = delete;
    EnvironmentScope& operator=(const EnvironmentScope&) = delete;

private:
    const char* m_name;
    std::optional<std::string> m_old;
};

} // namespace

// The base folders: XDG's where set to an absolute path, the defaults under
// $HOME otherwise; a relative one is ignored, as the specification says.
NIBBLER_TEST_CASE(xdgFoldersAndTheirDefaults)
{
    const EnvironmentScope home("HOME", "/home/someone");
    {
        const EnvironmentScope config("XDG_CONFIG_HOME", nullptr);
        const EnvironmentScope data("XDG_DATA_HOME", nullptr);
        NIBBLER_COMPARE(Paths::home(), std::string("/home/someone"));
        NIBBLER_COMPARE(Paths::configHome(), std::string("/home/someone/.config"));
        NIBBLER_COMPARE(Paths::dataHome(), std::string("/home/someone/.local/share"));
    }
    {
        const EnvironmentScope config("XDG_CONFIG_HOME", "/srv/conf/");
        const EnvironmentScope data("XDG_DATA_HOME", "/srv/./data");
        NIBBLER_COMPARE(Paths::configHome(), std::string("/srv/conf"));
        NIBBLER_COMPARE(Paths::dataHome(), std::string("/srv/data"));
    }
    {
        const EnvironmentScope config("XDG_CONFIG_HOME", "relative/conf");
        const EnvironmentScope data("XDG_DATA_HOME", "");
        NIBBLER_COMPARE(Paths::configHome(), std::string("/home/someone/.config"));
        NIBBLER_COMPARE(Paths::dataHome(), std::string("/home/someone/.local/share"));
    }
}

// Without $HOME the account's own entry gives the home.
NIBBLER_TEST_CASE(homeWithoutTheVariable)
{
    const EnvironmentScope home("HOME", nullptr);
    const std::string found = Paths::home();
    NIBBLER_VERIFY(!found.empty());
    NIBBLER_COMPARE(found.front(), '/');
}

// The application's own folder: NIBBLER_APP_DATA where the tests set it,
// else nibbler in the configuration folder -- apart from the server's
// installation in the data folder, so the two never share a folder.
NIBBLER_TEST_CASE(theApplicationsFolder)
{
    const EnvironmentScope home("HOME", "/home/someone");
    const EnvironmentScope config("XDG_CONFIG_HOME", nullptr);
    {
        const EnvironmentScope own("NIBBLER_APP_DATA", nullptr);
        NIBBLER_COMPARE(Paths::appData(), std::string("/home/someone/.config/nibbler"));
    }
    {
        const EnvironmentScope own("NIBBLER_APP_DATA", "/tmp/nibbler-app-test");
        NIBBLER_COMPARE(Paths::appData(), std::string("/tmp/nibbler-app-test"));
    }
    {
        const EnvironmentScope own("NIBBLER_APP_DATA", "not/absolute");
        NIBBLER_COMPARE(Paths::appData(), std::string("/home/someone/.config/nibbler"));
    }
}

// The server's installation, where install.sh puts it: nibbler in the data
// folder, or NIBBLER_SERVER_ROOT; its program is bin/nibbler.
NIBBLER_TEST_CASE(theServersFolder)
{
    const EnvironmentScope home("HOME", "/home/someone");
    {
        const EnvironmentScope data("XDG_DATA_HOME", nullptr);
        const EnvironmentScope root("NIBBLER_SERVER_ROOT", nullptr);
        NIBBLER_COMPARE(ServerLayout::defaultRoot(), std::string("/home/someone/.local/share/nibbler"));
    }
    {
        const EnvironmentScope data("XDG_DATA_HOME", "/data/xdg");
        const EnvironmentScope root("NIBBLER_SERVER_ROOT", nullptr);
        NIBBLER_COMPARE(ServerLayout::defaultRoot(), std::string("/data/xdg/nibbler"));
    }
    {
        const EnvironmentScope root("NIBBLER_SERVER_ROOT", "/opt/test-nibbler");
        NIBBLER_COMPARE(ServerLayout::defaultRoot(), std::string("/opt/test-nibbler"));
    }
    const ServerLayout layout("/opt/test-nibbler");
    NIBBLER_COMPARE(layout.exe(), std::string("/opt/test-nibbler/bin/nibbler"));
    NIBBLER_COMPARE(layout.settingsFile(), std::string("/opt/test-nibbler/settings.json"));
}

// The folder this test runs from, by /proc/self/exe.
NIBBLER_TEST_CASE(executableDir)
{
    const std::string folder = Paths::executableDir();
    NIBBLER_VERIFY(!folder.empty());
    NIBBLER_COMPARE(folder.front(), '/');
    NIBBLER_VERIFY(Paths::isFile(folder + "/tst_pathslinux"));
}

// Names past ASCII and with spaces are bytes on Linux, passed through as
// they are; what is not UTF-8 is made so for display.
NIBBLER_TEST_CASE(namesAreBytes)
{
    TempDir dir("nibbler-paths");
    NIBBLER_VERIFY(dir.isValid());
    const std::string folder = Paths::fromFsPath(dir.path()) + "/J\xc3\xb6rg \xe6\x97\xa5\xe6\x9c\xac";
    NIBBLER_COMPARE(Paths::toNative(folder), folder);
    NIBBLER_VERIFY(Paths::makePath(folder + "/a/b"));
    NIBBLER_VERIFY(Paths::writeFileAtomically(folder + "/a/b/file.txt", "text"));
    std::string text;
    NIBBLER_VERIFY(Paths::readFile(folder + "/a/b/file.txt", &text));
    NIBBLER_COMPARE(text, std::string("text"));
    NIBBLER_COMPARE(Paths::fileName(folder + "/a/b/file.txt"), std::string("file.txt"));
    NIBBLER_COMPARE(Paths::fromFsPath(Paths::toFsPath(folder)), folder);

    // Latin-1 "M\xfcnchen" is no UTF-8: replaced, not lost.
    const std::string shown = Paths::asUtf8("M\xfc" "nchen");
    NIBBLER_COMPARE(shown, std::string("M\xef\xbf\xbdnchen"));
}

// The wide strings Windows' API needs are UTF-32 here, and come back as the
// same UTF-8; a broken sequence becomes U+FFFD.
NIBBLER_TEST_CASE(wideStringsRoundTrip)
{
    const std::string text = "Gr\xc3\xbc\xc3\x9f" "e \xe6\x97\xa5\xe6\x9c\xac \xf0\x9f\x98\x80";
    const std::wstring wide = toWide(text);
    NIBBLER_COMPARE(wide.size(), size_t(10));
    NIBBLER_COMPARE(static_cast<unsigned long>(wide.back()), 0x1F600ul);
    NIBBLER_COMPARE(fromWide(wide), text);
    NIBBLER_COMPARE(toWide("a\xff" "b"), std::wstring(L"a\uFFFDb"));
}
