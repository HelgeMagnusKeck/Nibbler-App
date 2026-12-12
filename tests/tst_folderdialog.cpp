#define NIBBLER_TEST_SUITE "TestFolderDialog"
#include "NibblerTest.h"

#include "platform/FolderDialog.h"

using namespace nibbler;

// The folder dialog itself waits for a person; what it hands back is made
// into the application's own form of a path, which is tested here.

NIBBLER_TEST_CASE(backslashesBecomeForwardSlashes)
{
    NIBBLER_COMPARE(FolderDialog::normalise("C:\\Users\\me\\Models"),
                    std::string("C:/Users/me/Models"));
}

NIBBLER_TEST_CASE(noSeparatorAtTheEndButARootsOwn)
{
    NIBBLER_COMPARE(FolderDialog::normalise("D:\\Nibbler\\models\\"),
                    std::string("D:/Nibbler/models"));
    NIBBLER_COMPARE(FolderDialog::normalise("D:\\"), std::string("D:/"));
    NIBBLER_COMPARE(FolderDialog::normalise("\\\\server\\share\\"),
                    std::string("//server/share"));
}

NIBBLER_TEST_CASE(textOutsideAsciiIsKept)
{
    // UTF-8, as the dialog's wide path is converted to.
    NIBBLER_COMPARE(FolderDialog::normalise("E:\\Mod\xc3\xa8les\\\xe6\xa8\xa1\xe5\x9e\x8b"),
                    std::string("E:/Mod\xc3\xa8les/\xe6\xa8\xa1\xe5\x9e\x8b"));
}
