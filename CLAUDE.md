# CLAUDE.md

Guidance for Claude Code in this repository. docs/DEVELOPMENT.md describes
the layout, the build and the deployment; read it first. README.md is the
short, non-technical introduction for people who use the app.

## What this is

Nibbler: a C++20 / Dear ImGui desktop application for Windows 11 on ARM
(ARM64), drawn through Direct3D 11, on its own widget toolkit (`src/ui`,
`src/widgets`). It is the front end of the Nibbler inference server: it
installs the server and its model, loads and unloads the model, and shows
how fast the server works.

- **The setup** (`src/app/SetupPage.*`), a wizard in the frameless main
  window, at a fixed size while it shows (`MainWindow::setFixedWindowSize`:
  no resizing, maximising or Snap), comes up on the first start: This PC (the server's requirements,
  `src/server/PcCheck.*`), Server (its latest release from GitHub,
  `ServerPackageInstaller`), Model (its files from Hugging Face, or from a
  folder the user already has, `ModelInstaller`), Done.
- **The navigation** follows it, laid out as Windows 11's Settings app
  (`src/widgets/NavigationView.*`, `NavigationStyle`): a pane at the left
  with a hamburger and the items -- Home
  (`src/app/HomePage.*`: the server's state, Load/Unload, the speed chart,
  the requests, its version, address and folder, the setup again) and the
  sections of the server's settings (`src/app/SettingsPage.*`: Network,
  Model and memory, Pictures, Thinking, Compatibility, one form with one
  Save).
- **The tray** (`src/platform/TrayIcon.*`): the application lives there.
  A click on the icon shows the flyout (`src/app/TrayFlyout.*`,
  `FlyoutView.*`: a popup window over the taskbar framed as Quick
  Settings, `QuickSettingsStyle`: the Writing/Reading tok/s figures and
  graphs (`Readout`) above a footer with the play/stop glyph, the model's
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
  `/metrics` and `/slots`. Quitting leaves the server running, the one
  the application started as well as one it found: the next start takes
  it on again, and only Unload ends it.

The server is a separate program with its own repository and installer
(`install.ps1`); this application installs it the same way, into the
same layout (`ServerLayout`), so either can update or repair what the
other installed. Its two download sources, the server's GitHub releases
and Hugging Face, are the only places named in the code.

The repository is standalone. Nothing builds from outside it, and nothing
in it names where code came from: no other product, company or repository.

Keep it minimal: no menus besides the tray icon's (Open, Quit), no
dialogs but Windows' folder and file pickers, and no permissions such
as location until a feature needs them. There are two themes, Dark
(the default) and Light. The main window shows Mica behind its pages by
default, as Settings does; the tray flyout acrylic, as Quick Settings. The application and its installer are English only for now:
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
- **Windows on ARM only.** Nibbler is built for Windows 11 on ARM64 with
  the MSVC ARM64 toolset, natively on an ARM64 machine, and draws through
  Direct3D 11. CMake refuses every other target. No x64 or ARM64EC
  builds, and no macOS or Linux code.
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
