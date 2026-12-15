#define NIBBLER_TEST_SUITE "TestShellOpen"
#include "NibblerTest.h"

#include "platform/ShellOpen.h"

using namespace nibbler;

// What is handed to the shell to open. Opening a browser or Explorer is
// left out: a test run would put windows on the desktop. What is refused
// is tested, as it never reaches the shell.

NIBBLER_TEST_CASE(webAddressesAreTaken)
{
    NIBBLER_VERIFY(ShellOpen::isWebUrl("http://127.0.0.1:8085/dashboard"));
    NIBBLER_VERIFY(ShellOpen::isWebUrl("https://huggingface.co/some/model"));
    NIBBLER_VERIFY(ShellOpen::isWebUrl("HTTPS://Example.com"));
}

NIBBLER_TEST_CASE(anythingElseIsRefused)
{
    // What the shell would run or open as a file rather than a page.
    NIBBLER_VERIFY(!ShellOpen::isWebUrl(""));
    NIBBLER_VERIFY(!ShellOpen::isWebUrl("http://"));
    NIBBLER_VERIFY(!ShellOpen::isWebUrl("file:///C:/Windows/System32/calc.exe"));
    NIBBLER_VERIFY(!ShellOpen::isWebUrl("C:/Windows/System32/calc.exe"));
    NIBBLER_VERIFY(!ShellOpen::isWebUrl("ms-settings:display"));
    NIBBLER_VERIFY(!ShellOpen::isWebUrl("javascript:alert(1)"));
    // Nothing that splits into more than the one address.
    NIBBLER_VERIFY(!ShellOpen::isWebUrl("http://a b"));
    NIBBLER_VERIFY(!ShellOpen::isWebUrl("http://a\"b"));
    NIBBLER_VERIFY(!ShellOpen::isWebUrl("http://a\nb"));
    NIBBLER_VERIFY(!ShellOpen::openUrl("calc.exe"));
}

NIBBLER_TEST_CASE(onlyAFolderIsOpenedInExplorer)
{
    NIBBLER_VERIFY(!ShellOpen::openFolder(""));
    NIBBLER_VERIFY(!ShellOpen::openFolder("Z:/there/is/no/such/folder/at/all"));
    // A file is not a folder.
    NIBBLER_VERIFY(!ShellOpen::openFolder(NIBBLER_SOURCE_DIR "/CMakeLists.txt"));
}

NIBBLER_TEST_CASE(onlyAFileIsOpenedInNotepad)
{
    // What Home's licence row opens. A real file is not tried: it would
    // open a window.
    NIBBLER_VERIFY(!ShellOpen::openTextFile(""));
    NIBBLER_VERIFY(!ShellOpen::openTextFile("Z:/there/is/no/such/file.md"));
    // A folder is not a file.
    NIBBLER_VERIFY(!ShellOpen::openTextFile(NIBBLER_SOURCE_DIR "/src"));
}
