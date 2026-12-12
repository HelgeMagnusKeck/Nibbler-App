# Nibbler App: development notes

What the application does in detail, how the repository is laid out, how
to build it and its installer, and where it keeps its data. The
[README](../README.md) is the short introduction for people who use it.

Nibbler is a desktop application for Windows on ARM, written in C++20
with Dear ImGui and drawn through Direct3D 11. It is the front end of the
Nibbler inference server: it installs the server and its model with a
few clicks, loads and unloads the model, and shows how fast it works.

**The setup.** The first start opens the window on a wizard, at a fixed
size: it cannot be resized or maximised until the setup is done.

1. *This PC*: what the server needs, checked: Windows on Arm, the NVIDIA
   GPU (compute capability 12.1) and its driver (616.41 or later), 120 GB
   of memory, 32 GB of it for the GPU, and room on the disk.
2. *Server*: where it goes (`%LOCALAPPDATA%\Nibbler` unless another
   folder is chosen), and the server's latest release, downloaded from
   GitHub, checked against its SHA-256 and installed, with a progress bar.
3. *Model*: the model's files, about 45 GB, downloaded from Hugging Face
   with a progress bar, or taken from a folder the user already has (an
   earlier installation, say): every file is checked by its SHA-256, a
   file on the same drive is hard linked rather than copied, and whatever
   is missing is downloaded. A download that stops resumes where it left
   off.
4. *Done*: whether to load the model now, and whenever Nibbler starts.

**The tray.** Nibbler lives in the notification area. A click on its icon
shows a flyout over the taskbar, framed as Windows' Quick Settings: how
many tokens a second the server writes and reads, each a large figure
over a graph of the last minute, and a footer on a darker ground with a
play/stop glyph that loads and unloads the model (a progress bar along
the footer's edge while it does), the model's state, the server's
address, and a gear that opens the window on its settings. A double click (or Enter on the icon, from the keyboard) brings the
window up, with the same and the server's version, address and folder.
Closing the window puts it back in the tray; the icon's right-click menu
has Open and Quit. Quitting leaves the server running, whether Nibbler
started it or found it: the next start takes it on again, and Unload ends
it. Starting Nibbler again brings the running one's
window up. Where the taskbar takes no icon, as when Explorer is not
running, it starts as its window and closing it quits; should the icon be
lost later, the window comes up the same way.

**Settings.** The window's Settings page (the gear in the flyout, or
Settings on the home page) holds every setting the server takes, in
Windows 11 Settings' cards: *Network* (port, the local network or this PC
only, the API key with an eye that shows it, allowed host names, trusted
web pages), *Model and memory* (context length, requests at once, the
conversation cache, automatic or in GiB, the W4 file with Windows' file
picker, the 8-bit prompt path: default, on or off), *Pictures* (on or off,
pictures from web links, the largest picture, the picture cache), *Thinking* (the thinking loop,
the answer room) and *Compatibility* (the model's name in the API, the
build information, late system messages as the user's). Each field is
checked as it is typed against the server's own ranges and says what is
wrong under it; Save waits until nothing is, and writes `settings.json`.
An arrow beside a field puts it back to its default, "Reset to defaults"
all of them, "Discard changes" goes back to what is saved; leaving the
page throws away what was not saved. A server that is up goes on with
the settings it was started with: the page says so and offers "Restart
now". Settings the installed server does not take are switched off and
say so (see "Where Nibbler keeps its data").

The server installs the same way, and into the same layout, as its own
installer (`install.ps1`) does, so either can update or repair what the
other installed.

An installer or `taskkill` (without `/F`) asking Nibbler to close ends
it, saved as for Quit, and so does signing out.

The window is frameless and draws its own Windows 11 title bar, with
minimise, maximise and close. Windows rounds its corners (DWM), it has
resize edges, and it remembers its position and size.

Windows 11 puts a new tray icon among the hidden ones, under the arrow
beside the clock; drag it onto the taskbar, or turn it on in Settings >
Personalization > Taskbar > Other system tray icons, to keep it in view.
The first start says so in a notification, once; clicking it opens the
window.

It looks native: Windows 11's title bar, colours and Segoe UI Variable.
All colours meet WCAG 2.2 AA contrast. There are two themes, Dark (the
default) and Light. Mica and acrylic backgrounds are supported, and off
by default.

## Requirements

- Windows 11 on ARM64. Nibbler is built natively there and nowhere else:
  the build runs a tool it has just built, and the tests, so the machine
  has to run what it builds. CMake refuses x64, x86 and ARM64EC.
- Visual Studio 2022 or later, or its Build Tools, with "Desktop
  development with C++" and the ARM64 build tools
  (`Microsoft.VisualStudio.Component.VC.Tools.ARM64`).
- CMake 3.21 or later and Ninja. Visual Studio's "C++ CMake tools for
  Windows" ship both; `tools\build.cmd` finds them there.

Everything else is vendored.

## Layout

| Path | What |
| --- | --- |
| `src/main.cpp` | Entry point: single instance, services, application, window |
| `src/app/` | `NibblerApp` (the pieces put together), `ServerController` (the server, its installation and the setup's jobs), the pages (`SetupPage`, `HomePage`, `SettingsPage` and its `SettingsForm`), the tray flyout (`TrayFlyout`, `FlyoutView`, `FlyoutPlacement`), `DisplayText`, `MainWindow`, `Services`, `WindowGeometry` |
| `src/server/` | The Nibbler server: its folder's layout and settings, its command line and the options it takes (`ServerCommand`), its release and package (`ServerRelease`, `ServerPackageInstaller`), the model's files (`ModelManifest`, `ModelInstaller`, `VerifiedCache`), the PC's check (`PcCheck`), the running server (`ServerProcess`, `ServerMonitor`, `SpeedMeter`) |
| `src/net/` | `HttpClient`: requests and resumable downloads through WinHTTP |
| `src/ui/` | The widget toolkit on ImGui: `Application`, `Window` (the main window and popups), `Widget`, `Layout`, `Painter`, fonts |
| `src/widgets/` | WinUI 3's controls: `Label`, `PushButton`, `CheckBox`, `RadioButton`, `ProgressBar`, `ProgressRing`, `InfoBar`, `Card`, `StatTile`, `Readout`, `Sparkline`, `StatusGlyph`, `StepIndicator`, `Separator`, `TextField` (ImGui's text input in a WinUI text box), `ToggleSwitch`, `ScrollArea`; `WindowTitleBar`, window backdrop, corners and resizing |
| `src/platform/` | The Direct3D 11 renderer and the Windows window layer: frameless window, DWM, display scale, the executable's icon, the tray icon, the folder and file pickers, opening a page or a folder |
| `src/theme/` | The Dark and Light themes (`Theme.cpp`), title bar metrics (`PlatformStyle`), typography, backdrop |
| `src/icons/` | `IconEngine`: icons rasterised, cached and drawn tinted; the application icon |
| `src/core/` | Signals, objects, timers, background tasks, logging, settings (SQLite), paths, SHA-256 |
| `resources/assets/` | Embedded in the binary: the icons |
| `third_party/` | Vendored: ImGui (docking), GLFW, FreeType, SQLite, nanosvg, nlohmann/json; their licenses in `THIRD-PARTY-NOTICES.md` (update it when one of them is updated) |
| `packaging/windows/` | The application icon, the resource script and the manifest |
| `cmake/` | The source list (`NibblerSources.cmake`) and the resource embedding |
| `tools/` | `build.cmd`; `make-icons.py`, which draws the application icon; `embed/`, the build's resource embedder |
| `publish/Windows/` | The release build and the installer |
| `tests/` | Unit tests, one executable per `tst_*.cpp`, on `tests/NibblerTest.h` |

## Building

```bat
tools\build.cmd [debug|release] [--target T] [--test] [--clean]
```

It finds Visual Studio itself (vswhere) and sets up its ARM64 tools
(`vcvarsarm64.bat`), so it runs from any shell: `debug` (the default)
builds `build-debug\`, `release` builds `build-release\`, `--test` runs
the tests after the build. From Git Bash:
`cmd //c "tools\\build.cmd debug --test"`.

By hand, from a developer prompt for ARM64 (`vcvarsarm64.bat`, or "ARM64
Native Tools Command Prompt"):

```bat
cmake -S . -B build-debug -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build-debug
ctest --test-dir build-debug --output-on-failure
```

## Deployment

| Build | Package | Install |
| --- | --- | --- |
| `publish\Windows\Build.cmd` | `publish\Windows\Installer.cmd` (Inno Setup 6) produces `publish\Windows\Output\Nibbler-<version>-arm64.exe` | the installer |

Both build `build-release\` at the repository root, the application
alone with the tests switched off; a Release build puts the ARM64 C++
runtime next to `Nibbler.exe`, and the installer ships it from there. The
installer runs on Windows on ARM only. The version comes from
`project(Nibbler VERSION ...)` in `CMakeLists.txt` and nowhere else.

## Application icon

`python tools\make-icons.py` draws the icon: the nibbler, a solid white
disc with its mouth open to the right and an eye cut out above it, one
colour as the glyphs on Windows 11's dark taskbar are, at every size
Windows 11 asks for (16 to 256 px). It writes
`packaging\windows\Nibbler.ico` and needs nothing beyond Python's
standard library. Run it after changing the mark and commit what it
writes; `tests/tst_appicon.cpp` checks every size and the mark's shape.

The shell shows the icon as it is, white: on the taskbar button, in
Alt+Tab, Explorer and the Start menu. Where Nibbler draws it itself it
takes the theme's colours: the title bar's text colour, the pages' text
colour, and in the notification area the taskbar's own glyph colour,
white on a dark taskbar and black on a light one. Windows keeps icons
in a cache by the program's path; the installer has Explorer refresh it,
so an update that changes the icon shows the new one.

## Where Nibbler keeps its data

In `%APPDATA%\Nibbler`:

- `settings.db`, the settings: the window's geometry, the theme
  (`windowStyle`: 0 Dark, 1 Light), the background effect
  (`backgroundEffect`: 0 none, 1 Mica, 2 acrylic), and the server's:
  `Settings/Server/installFolder` (empty for the default),
  `setupDone`, `startOnLaunch`, `loadMilliseconds` (what the last
  load took, for the next one's progress bar), and `serverOptions` and
  `serverOptionsOf`: the options the installed `nibbler.exe` takes, and
  which program said so (its version, size and time);
- `logs\nibbler.log`, the log;
- `log-level`, the lowest level the log writes (0 debug, 1 info, 2
  warning, 3 error).

The server, in `%LOCALAPPDATA%\Nibbler` unless the setup was given
another folder, laid out as its own installer lays it out:
`bin\` (`nibbler.exe` and the libraries it needs, which `package.json`'s
`bin` lists), `models\` (the model's files, and `.verified.json`,
the hashes already checked), `models.json` (the files the version needs),
`package.json` (its version), `settings.json` (below) and
`logs\nibbler-<port>.log`.

`settings.json` is the server's own: its installer writes the first five
keys, and the app reads it as the server's start script does. A key left
out is the server's default, and its option is not passed. The app
writes the keys it knows where they were, and keeps every other key and
the file's order.

| Key | Passed as | What |
| --- | --- | --- |
| `port` | `--port` | 1 to 65535; 8085 |
| `ctx` | `--ctx` | tokens, 256 to 1048576; 196608 |
| `slots` | `--slots` | requests at once, 1 to 32; 8 |
| `listen` | `--host` | `127.0.0.1`; `0.0.0.0` for the local network |
| `apiKey` | `--api-key` | empty: none |
| `kvGib` | `--kv-gib` | the conversation cache, 0.5 to 64 GiB; 0: the server sizes it |
| `w4File` | `--w4-file` | the full path of a W4 side file to use instead of the models folder's; left out, with a warning in the log, while the file is missing |
| `alias` | `--alias` | the model's name in the API |
| `images` | `--no-vision` when `false` | pictures and video; `true` |
| `imageFetch` | `--no-image-fetch` when `false` | pictures fetched from the http and https links of image parts, and fetched again where a web-fetch tool could return one only as text; `true`. Servers after 0.2.1 |
| `imageMaxPixels` | `--image-max-pixels` | 65536 to 4194304 |
| `imageCacheMib` | `--image-cache-mib` | 16 to 65536 |
| `thinkingLoop` | `--thinking-loop` | 0 to 65536; 0 never ends the thinking |
| `answerRoom` | `--answer-room` | -1 to 1048576; -1 the server's own rule, 0 none |
| `lateSystemAsUser` | `--late-system-as-user` when `true` | system messages after the first become the user's |
| `allowedHosts` | `--allowed-host`, once each | a list of host names; `"*"` any |
| `trustedOrigins` | `--trusted-origin`, once each | a list of web page origins; `"*"` any |
| `buildInfo` | `--build-info` | what `/props` says the server is |
| `promptK8` | `NIBBLER_PROMPT_K8=1` or `0` in the server's environment | `"on"` or `"off"`; left out: the build's own choice |

An option is passed only where the installed server takes it: a server
ends at an option it does not know. The app asks it once per version and
build, running `bin\nibbler.exe --help` (which prints its options and
ends at once, without the GPU or the model) and reading its
`  --option` lines; the answer is kept in `settings.db` until the
program changes. Until it has answered, only the options every server
takes are passed (`--port`, `--ctx`, `--slots`, `--host`, `--api-key`,
`--kv-gib`, `--models`, `--w4-file`), and the settings page switches the
others off.

What it reaches on the network: `api.github.com` for the server's latest
release and GitHub's download of it; `huggingface.co` for the model's
files; and the server itself on `127.0.0.1`.

Environment variables:

- `NIBBLER_APP_DATA`: an absolute path, used instead of
  `%APPDATA%\Nibbler`. The tests use it to keep out of your profile.
- `NIBBLER_SERVER_ROOT`: an absolute path, used instead of
  `%LOCALAPPDATA%\Nibbler` as the server's default folder.
- `NIBBLER_D3D11_DEBUG=1`: asks for Direct3D 11's debug layer, which needs
  Windows' optional Graphics Tools feature.
