# CLAUDE.md

Guidance for Claude Code in this repository. docs/DEVELOPMENT.md describes
the layout, the build and the deployment; read it first. README.md is the
short, non-technical introduction for people who use the app.

## What this is

Nibbler: a C++20 / Dear ImGui desktop application for Windows 11 on ARM
(ARM64) and on x64, drawn through Direct3D 11, and for Linux on arm64
(DGX OS / Ubuntu 24.04, the DGX Spark), drawn through OpenGL, on its own
widget toolkit (`src/ui`, `src/widgets`). The x64 build is for laptops with
an RTX 4070 and has one server, Nemotron Cascade-3's (docs/DEVELOPMENT.md,
"The x64 build"). It is the front end of the Nibbler inference server: it
installs the server and its model, loads and unloads the model, and shows
how fast the server works.

- **The setup** (`src/app/SetupPage.*`), a wizard in the frameless main
  window, at a fixed size while it shows (`MainWindow::setFixedWindowSize`:
  no resizing, maximising or Snap), comes up on the first start: This PC (the server's requirements,
  `src/server/PcCheck.*`, with the memory the GPU's share leaves Windows,
  `src/server/ServerMemory.*`), Server (its latest release from GitHub,
  `ServerPackageInstaller`), Model (the checkpoint, where `models.json`
  offers a choice -- docs/DEVELOPMENT.md -- and its files from Hugging
  Face, or from a folder the user already has, `ModelInstaller`), Done
  (whether the model fits this PC's memory: the server's dry run,
  `nibbler.exe --plan`, where it has one).
- **The navigation** follows it, laid out as Windows 11's Settings app
  (`src/widgets/NavigationView.*`, `NavigationStyle`): a pane at the left
  with the items, its hamburger in the title bar as WinUI puts it there
  (`WindowTitleBar::paneToggle()`, `NavigationView::setPaneToggle()`; the
  title bar shows no icon and no title, and no hamburger over the setup) -- Home
  (`src/app/HomePage.*`: an info bar when something needs doing, then
  the App card -- the application's version and build
  (`src/app/BuildInfo.h`), its own update (`AppUpdater`, below), where it
  and its settings and logs are, its code and licence -- above the
  Server card, whose header holds the server's state and Load/Unload and
  fills as the model loads, with the server's version, address and
  folder under it, and the setup again) and the
  sections of the server's settings (`src/app/SettingsPage.*`: Network,
  Model and memory, Pictures, Thinking, Compatibility, one form with one
  Save), Benchmark (`src/app/BenchmarkPage.*`) and Model view
  (`src/app/ModelViewPage.*`: the routed experts each token goes through,
  live, a 40 x 256 grid, `src/widgets/ExpertGrid.*`, from the server's
  `GET /api/routes`, which servers from 0.3.0 have; its per-layer column
  order is learned, `src/server/ExpertOrder.*`, and kept in
  `expert-order.bin` in the data folder).
- **The tray** (`src/platform/TrayIcon.*`): the application lives there.
  A click on the icon shows the flyout (`src/app/TrayFlyout.*`,
  `FlyoutView.*`: a popup window over the taskbar framed as Quick
  Settings, `QuickSettingsStyle`: the Writing/Reading tok/s figures and
  graphs (`SpeedChart`) -- a click on the graph switches it to the Model
  view's expert grid and back, remembered (`flyoutGraph`); the page and
  the flyout share one `RoutesFeed` -- above a footer with the play/stop glyph, the model's
  state and address, and a gear that opens the window); a double
  click shows the window (`MainWindow::present()`), and closing the window
  puts it away again. The icon's menu's Quit ends it, as does Windows
  asking it to close (an installer's Restart Manager, `taskkill`, signing
  out), which the tray icon takes as Quit, whichever of the application's
  windows Windows asks: `taskkill` posts WM_CLOSE to the one in front,
  and only the user's own close (Alt+F4, the title bar) puts the window
  away. Its first start
  says once, in a notification, where the icon is.
- **The server** (`src/server/`): `ServerController` (`src/app/`) holds it
  all together; `ServerProcess` starts and stops `nibbler.exe` (starting
  it loads the model, ending it frees the GPU), `ServerMonitor` polls its
  `/metrics` and `/slots`, `RoutesMonitor` its `/api/routes`. Quitting leaves the server running, the one
  the application started as well as one it found: the next start takes
  it on again, and only Unload ends it.

The server is a separate program with its own repository and installer
(`install.ps1`); this application installs it the same way, into the
same layout (`ServerLayout`), so either can update or repair what the
other installed.

Three download sources are named in the code, and no other: the server's
GitHub releases, Hugging Face (the model), and the application's own
GitHub releases (`src/app/AppUpdater.*`), from which Home's App card
checks for a newer version -- at the start where the user leaves
"Check for updates when Nibbler starts" on, quietly -- and, on a click,
downloads its installer, checks its size and SHA-256 (the asset's digest,
else the release's SHA256SUMS; nothing unverified runs) and starts it.
On Linux it does not update itself: Update opens the release's page, and
the user installs the new archive (`publish/Linux/`).
The installer closes the application through the Restart Manager and
starts the new version (`publish/Windows/setup.iss`, /RESTARTAPP=1); the
server is untouched and runs on. GitHub's API code (`src/net/GitHubRelease.*`)
and the checked download (`src/net/VerifiedDownload.*`) are shared by the
server's update and the application's.

The repository is standalone. Nothing builds from outside it, and nothing
in it names where code came from: no other product, company or repository.

Keep it minimal: no menus besides the tray icon's (Open, Quit), no
dialogs but Windows' folder and file pickers, and no permissions such
as location until a feature needs them. There are two themes, Dark
(the default) and Light. The main window shows Mica behind its pages by
default, as Settings does; the tray flyout acrylic, as Quick Settings.
On Linux both stand on flat colours and text is greyscale; the tray icon
is a StatusNotifierItem (`TrayIconLinux.cpp`) in GNOME's top bar through
the AppIndicator extension, and where no panel takes it the window is the
application and closing it quits. The folder picker there is the desktop
portal's, else zenity's or kdialog's. The application and its installer are English only for now:
no translations, and no installer language besides English.

Never start the real `nibbler.exe` from a test: it takes the GPU's memory.
The tests use `tests/fake_nibbler`, a stand-in that answers as the server
does.

## Rules

- **Native Windows 11.** Look, type and metrics follow Windows 11's own
  design system (WinUI 3 / Fluent). The values live in
  `src/theme/PlatformStyle.*` (metrics) and the table in
  `src/theme/Theme.cpp` (colours); fonts are the system's own
  (`src/ui/Font.cpp`).
- **Accessible.** Colours meet WCAG 2.2 AA: 4.5:1 for all text, 3:1 for
  glyphs that identify a control and for accents (`tests/tst_theme.cpp`).
  Where a Windows colour falls short, darken or lighten it to the
  threshold, keep the hue, and say so in `Theme.cpp`.
- **Windows 11 on ARM64 and x64, and Linux on arm64, nothing else.** Windows
  is built with the MSVC toolset, each architecture natively on a machine of
  its own, and draws through Direct3D 11; Linux (DGX OS / Ubuntu 24.04,
  GNOME through XWayland) with GCC 13 or newer, and draws through OpenGL on
  GLFW's X11 window. CMake refuses every other target. No Linux on x64, no
  ARM64EC, no macOS builds.
- **One place knows the processor.** `src/core/Machine.h` says what the
  build is for, and `ServerKinds::kAll` (`src/server/MistralServer.h`) which
  servers it has; the pages, the setup, the PC check, the updates and the
  tests go by these two. No `_M_X64` elsewhere, but where the code itself is
  the processor's (cpuid in `PcCheck.cpp`).
- **Platform code comes in pairs.** `#ifdef _WIN32` with the Windows code
  unchanged, `#else` with the Linux code calling Linux directly (X11,
  D-Bus, Fontconfig, POSIX), no emulation of Win32; or a `<Name>Linux.cpp`
  beside the Windows file, each listed under its platform in
  `cmake/NibblerSources.cmake`. Windows must not lose anything by it.
- **Every build and test run, for every change.** `tools\build.cmd
  debug --test` on Windows and `tools/build.sh debug --test` on Linux (in
  WSL here: docs/DEVELOPMENT.md); a change is done when both pass, and
  before a release `tools\build.cmd debug --test` on an x64 PC too. Linux
  builds with `-Wall -Wextra -Werror`.
- **Every change comes with tests** under `tests/` (one `tst_*.cpp` per area,
  listed in `tests/CMakeLists.txt`, on `tests/NibblerTest.h`).
- **New sources go in `cmake/NibblerSources.cmake`.** It lists every file
  explicitly.
- **The version lives only in `project(Nibbler VERSION ...)`.** The publish
  scripts, the Windows resource and the installer read it from there.
- **Git:** no commit, push or other change to history unless the user asks
  in the message at hand.

## Skills

`.claude/skills/` holds the project's skills. Update a skill in the same
change when you learn something it should have said.

- `build-and-test`: building on this machine (cmake is not on PATH), running
  the tests and the app, and the Windows installer.
