#define NIBBLER_TEST_SUITE "TestWindowCloak"
#include "NibblerTest.h"

#include "platform/NativeWindowWin.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dwmapi.h>

using namespace nibbler;

// Which cloak keeps the frames a window is given from a screen. The shell
// cloaks a window on a virtual desktop other than the one shown, DWM takes
// up what is presented in it all the same, and the frames are held as for
// a window minimised (Application::frameHoldMs()). The application's own
// cloak, which the main window comes up in until its first frames are on it
// (NativeWindow::setCloaked()), must not hold them: the window would be
// shown that much later.
//
// The shell's cannot be put on a window from here -- it takes a virtual
// desktop to switch away from -- so the window case reads back the
// application's.

NIBBLER_TEST_CASE(onlyTheShellsCloakCounts)
{
    NIBBLER_VERIFY(!NativeWindow::isShellCloak(0));
    NIBBLER_VERIFY(!NativeWindow::isShellCloak(DWM_CLOAKED_APP));
    NIBBLER_VERIFY(NativeWindow::isShellCloak(DWM_CLOAKED_SHELL));
    // Taken from an owner: whose it was decides.
    NIBBLER_VERIFY(NativeWindow::isShellCloak(DWM_CLOAKED_SHELL | DWM_CLOAKED_INHERITED));
    NIBBLER_VERIFY(!NativeWindow::isShellCloak(DWM_CLOAKED_APP | DWM_CLOAKED_INHERITED));
    NIBBLER_VERIFY(NativeWindow::isShellCloak(DWM_CLOAKED_APP | DWM_CLOAKED_SHELL));
}

NIBBLER_TEST_CASE(theApplicationsOwnCloakDoesNotCount)
{
    NIBBLER_VERIFY(!NativeWindow::isCloakedByShell(nullptr));

    WNDCLASSW type = {};
    type.lpfnWndProc = DefWindowProcW;
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpszClassName = L"NibblerTestWindowCloak";
    RegisterClassW(&type);
    // Cloaked before it is shown, as the main window is, so it never comes
    // on screen; a tool window, so it takes no place on the taskbar either.
    HWND hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, type.lpszClassName,
                                L"cloak", WS_POPUP, 0, 0, 32, 32, nullptr, nullptr,
                                type.hInstance, nullptr);
    NIBBLER_VERIFY(hwnd != nullptr);
    const BOOL on = TRUE;
    const bool cloaked =
        SUCCEEDED(DwmSetWindowAttribute(hwnd, DWMWA_CLOAK, &on, sizeof(on)));
    ShowWindow(hwnd, SW_SHOWNOACTIVATE);

    DWORD read = 0;
    const bool readBack =
        SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &read, sizeof(read)));
    const bool shells = NativeWindow::isCloakedByShell(hwnd);

    // Hidden again before the cloak comes off, so it does not show then.
    ShowWindow(hwnd, SW_HIDE);
    const BOOL off = FALSE;
    DwmSetWindowAttribute(hwnd, DWMWA_CLOAK, &off, sizeof(off));
    DWORD after = ~0ul;
    DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &after, sizeof(after));
    DestroyWindow(hwnd);
    UnregisterClassW(type.lpszClassName, type.hInstance);

    if (!cloaked)
        NIBBLER_SKIP("DWM would not cloak a window here (no composition in this session)");
    NIBBLER_VERIFY(readBack);
    NIBBLER_COMPARE(read, static_cast<DWORD>(DWM_CLOAKED_APP));
    NIBBLER_VERIFY(!shells);
    NIBBLER_COMPARE(after, static_cast<DWORD>(0));
}
