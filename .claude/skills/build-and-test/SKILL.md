---
name: build-and-test
description: Build Nibbler on this Windows on ARM machine (for Linux in WSL, and on an x64 PC), run its unit tests (all, one executable or one case) and the app, regenerate the icon, and make the release build and the installer. Use whenever Nibbler has to be compiled, tested, run or packaged; cmake is not on PATH here, so everything goes through tools\build.cmd.
---

# Build and test Nibbler

## The machine

- Windows 11 on ARM64. `tools\build.cmd` builds for the machine it runs
  on: ARM64 here, x64 on an x64 PC (see "x64" below).
- Visual Studio (Build Tools) with the ARM64 C++ tools. CMake and Ninja
  come with it and are **not on PATH**, and neither is `cl`: do not call
  `cmake` directly from a plain shell. `tools\build.cmd` finds Visual
  Studio with vswhere and sets up `vcvarsarm64.bat` (native ARM64 host and
  target) itself.
- Git Bash runs under x64 emulation and reports `PROCESSOR_ARCHITECTURE=AMD64`;
  `build.cmd` reads the real processor from the registry, so that is fine.
- Python is on PATH, without Pillow; nothing here needs it.

## Build

From PowerShell or cmd, at the repository root:

```bat
tools\build.cmd debug --test
```

From Git Bash (note `//c` and the doubled backslashes):

```sh
cmd //c "tools\\build.cmd debug --test"
```

`tools\build.cmd [debug|release] [--target T] [--test] [--clean]`:

- `debug` (default) builds `build-debug\`, `release` builds `build-release\`.
- `--target T` builds one target: `Nibbler`, `tst_theme`, `nibblerCore`, ...
- `--test` runs ctest after the build.
- `--clean` deletes the tree first. Use it when a tree was configured with
  another compiler, or when `build-release\` has the tests switched off
  (see Release below).

It prints `BUILD OK: <tree>` or `BUILD FAILED` and exits 0 or 1.

Ninja takes every core. When the machine is busy with something else (a
running Nibbler server, say), set `CMAKE_BUILD_PARALLEL_LEVEL=4` first:
`tools\build.cmd` builds through `cmake --build`, which honours it.

Don't pipe `build.cmd` into something that stops reading early, such as
PowerShell's `Select-Object -First N`: the pipeline ends, but ninja and
its compilers run on, and the next build fails at once with `ninja:
error: failed recompaction: Permission denied`. Write the output to a
file and search that, or wait for the orphaned `cmake --build` to end.

Now and then one test executable fails to link with `nibblerCore.lib :
fatal error LNK1235` (a corrupt COFF symbol table), a different one each
time, with no other build running and the library unchanged (seen
2026-12-11). It is not the code: build that target again
(`--target tst_...`) and run it. In a whole build it can strike once a
round, so build again until a round ends without `ninja: build stopped`
(four rounds once); a real error shows as `error C` or `error LNK2`.

Editing a file from Git Bash through a Python heredoc halves its
backslashes (`\\n` arrives as `\n`, a newline): use the Edit tool, or
write the script to a file first and run it with `python -I script.py`.
A quoted `cat <<'EOF'` heredoc halves them as well (`"D:\\Models"`
arrives as `"D:\Models"`); a single `\"` or `\n` comes through.

## Tests

One executable per `tests\tst_*.cpp`, built into `build-debug\tests\`.

- All of them: `tools\build.cmd debug --test`.
- One executable: build it, then run it.

  ```bat
  tools\build.cmd debug --target tst_theme
  build-debug\tests\tst_theme.exe
  ```

  From Git Bash: `./build-debug/tests/tst_theme.exe`.
- One case: pass its name, `build-debug\tests\tst_theme.exe someCase`.
- Through ctest, by name: `ctest --test-dir build-debug -R tst_theme
  --output-on-failure`. ctest is not on PATH either; it is in
  `<Visual Studio>\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin`,
  or on PATH in a prompt that ran `vcvarsarm64.bat`.

The test harness (`tests\NibblerTest.h`) points `NIBBLER_APP_DATA` at a
temporary folder of the run's own, so tests never touch the real
`%APPDATA%\Nibbler`.

`NIBBLER_COMPARE` holds its arguments by `const auto&`. A member reached
through a temporary -- `parse(...)->field`, `makeList().back()` -- dangles
before it is compared, which shows as a wrong value or an abort (exit
code 3). Put such a value in a local first; `f().field` and `f()`
themselves are safe.

Typing into a `TextField` takes ImGui frames: `tst_textfield` builds
them in a second ImGui context on the Application's font atlas
(`ImGui::CreateContext(ImGui::GetIO().Fonts)`, `RendererHasTextures`
set), a window over it as `Window::frame()` makes one, and feeds it
`AddMousePosEvent`, `AddMouseButtonEvent`, `AddInputCharactersUTF8` and
`AddKeyEvent` a frame apart (the trickle queue takes one change a
frame), pressing the widget itself as well (the window's part). What
the box says is posted: `MainThread::drain()` after each frame delivers
it. Leave 0.3 s of frames between two clicks, or they make a double
click.

A test executable that aborts leaves its `TempDir`s and
`nibbler-profile-<suite>-*` folders in `%TEMP%`; remove them after.

### The server's tests

- **Never start the real server** (`%LOCALAPPDATA%\Nibbler\bin\nibbler.exe`)
  from a test or a trial: it loads a 45 GB model and takes the GPU's
  memory. `tst_serverprocess` starts `fake_nibbler` instead
  (`tests\fake_nibbler\main.cpp`, built with the tests, not a ctest
  case): it answers `/health`, `/metrics`, `/slots` and `/props` as the
  server does, reads a file to stand for the model (`FAKE_NIBBLER_UNBUFFERED=1`
  reads it unbuffered, as the real loader does), and can be told to fail.
  The test process puts itself in a kill-on-close job, so a fake never
  outlives it.
- The app asks the installed server which options it takes by running
  `bin\nibbler.exe --help` (it prints them and ends at once: no GPU, no
  model), once per program, and passes no other. The fake answers
  `--help` as the real one does and ends with 2 at an option it does not
  know, or at a `--prompt-chunk` value the real one refuses. Unset, it is
  the newest server, with `--prompt-chunk`, `--kv8`, `--prompt-r16`,
  `--prompt-gdnc` and `--prompt-k8-min`; `FAKE_NIBBLER_HELP=0.3.0` makes
  it the 0.3.0 server, without any of these five;
  `FAKE_NIBBLER_HELP=0.2.1` the 0.2.1 one, without `--no-image-fetch`
  either; and
  `FAKE_NIBBLER_HELP=old` one from before 0.2, without any picture
  option (`--no-vision`, `--image-*`, `--no-image-fetch`).
  `FAKE_NIBBLER_HELP=0.4.6` is a server from 0.4.3 to 0.4.6, without
  `--prompt-slice-ms` (unreleased, in the newest stage) and without the
  conversation cache's counters (`engine.cache`) in `/metrics`;
  `FAKE_NIBBLER_HELP=0.4.2` is the released 0.4.2, without `--snapshots`,
  `--tables-gpu`, `--prompt-hc2` and `--plan` either, and `0.4.1` one
  without `--no-prompt-k4x2` either; `FAKE_NIBBLER_HELP=0.4.8` is a
  server 0.4.7 or 0.4.8, without `--no-w4`, `--ngram-ssd` and
  `--ngram-cache-mib`; and
  `FAKE_NIBBLER_HELP=newdefaults` is the server's master with the newer
  defaults (kv8, the prompt options, wide rounds, snapshot stride and the
  index copy on), which also takes `--no-kv8`, `--no-prompt-r16`,
  `--no-prompt-hc2`, `--no-prompt-gdnc`, `--no-prompt-a16` and
  `--no-qsa-key16` and names them in passing, as the real one does (the
  unset newest stage keeps the older defaults the tests assume); the
  list at the top of `tests\fake_nibbler\main.cpp` has them all. An
  option of a server not yet released goes in the fake's newest stage
  (`kAfter048` today), so the tests can start the released one without it.
  The server's masters after 0.4.11 have stages of their own, each with
  all of the one before: `FAKE_NIBBLER_HELP=kernelforms` (2026-12-21's
  ways back to the older kernels), `ultra` (`--ultra`, `--gdn16`,
  `--block-verify`), `corpus` (`--copy-corpus N`, `--no-sc5`), `agents`
  (`--agent-slice-ms N`, `--unknown-calls-as-text`,
  `--image-fetch-private`) and `kvdisk` (`--kv-disk-dir DIR`,
  `--kv-disk-gib G`, `--kv-on-demand`, and the clean stop: the event
  `Local\nibbler-stop-<pid>` on Windows, SIGTERM on Linux, has it print
  `fake: clean stop` and end; `FAKE_NIBBLER_STOP=ignore` has it ignore
  that, so only a kill ends it; the Mistral stand-in's stage
  `nano-kvdisk` has the same options and stop); a test of "passed only where `--help`
  names it" starts the stage before too.
  The fake prints `fake: arguments: ...` and the `NIBBLER_PROMPT_K8` it
  was given, for the tests to read. `tst_servercommand` and
  `tst_settingspage` probe it too (`FAKE_NIBBLER_EXE`).
- The newest fake also takes `--plan`, the server's dry run of its memory
  (servers after 0.4.2): it prints one line of JSON and ends before it
  reads or listens, a plan that fits unless `FAKE_NIBBLER_PLAN=<json>`
  gives the answer (exit code 1 where that has no `"ok":true`). Its parts
  follow the memory options; with `--ngram-ssd` the tables lose the
  n-gram table's 19.07 GiB and `hostNgramCache` names the page cache
  (`--ngram-cache-mib`, 1024 MiB unless given; outside 64..65536 it ends
  with 2, as the real one does).
- `FAKE_NIBBLER_ROOM=<tokens>` has the fake take less context than
  `--ctx`, as the Mistral server takes what fits: the room over `--slots`,
  in steps of 4096, in `/props`'s `default_generation_settings.n_ctx` and the
  Nano plan's `context` (`tst_benchmark`, `tst_mistralpages`).
- A controller with no folder chosen probes the default one, so the
  harness's scratch profile points `NIBBLER_SERVER_ROOT` away from
  `%LOCALAPPDATA%\Nibbler` as well: no test runs the real `nibbler.exe`.
- Build `--target fake_nibbler` before copying the fake into a scratch
  installation: an old build of it ignored `--help` and served on 8085
  for its 10 s when the app asked it.
- On Windows a refused connection to 127.0.0.1 takes about 2 s, so the
  process tests ask `/health` only once the fake listens.
- The downloads run against `tests\LoopbackHttpServer.h`, a server on
  127.0.0.1 inside the test; nothing reaches GitHub or Hugging Face.
  `tst_pccheck` runs the real check once (`nvidia-smi`, DXGI, the disk),
  which passes on this machine: ARM64, the N1X GPU with compute
  capability 12.1, 128 GB of memory, 64 GB of it for the GPU.
- The server's default folder is `%LOCALAPPDATA%\Nibbler`;
  `NIBBLER_SERVER_ROOT` points it elsewhere, as for a trial of the setup:

  ```powershell
  $env:NIBBLER_APP_DATA = "$env:TEMP\nibbler-try"
  $env:NIBBLER_SERVER_ROOT = "$env:TEMP\nibbler-try-server"
  build-debug\Nibbler.exe
  ```

## Run the app

```bat
build-debug\Nibbler.exe
```

A first start (no `Settings/Server/setupDone`) opens the window on the
setup. After that it starts in the notification area with no window:
click its tray icon for the flyout, double-click it to bring the window up
(Windows 11 may put it among the hidden icons, under the arrow beside the
clock). The first start on a profile
shows a notification saying so, once (`Settings/UiInterface/trayNoticeShown`).
Closing the window puts it back in the tray and the process keeps
running; quit it from the icon's right-click menu, or end it with
`taskkill /PID <its PID>` (no `/F` needed), once, whatever is on
screen; never `/IM Nibbler.exe`: image names ignore case, so it also ends the
server's `nibbler.exe`. taskkill posts WM_CLOSE to the application's window in front --
the main window or the flyout when one is shown, the tray icon's hidden
window otherwise -- and `TrayIcon` takes a WM_CLOSE *posted* to any of
them as Quit (a WH_GETMESSAGE hook); Alt+F4 and the taskbar's Close
window come as SC_CLOSE, a WM_CLOSE *sent*, and only put the window
away. Restart Manager's WM_QUERYENDSESSION/WM_ENDSESSION are Quit too, so
the installer closes a running copy cleanly. `taskkill` ending the app
logs `shutting down` as its last line.

To drive the tray from a script, send the icon's window (class
`NibblerTrayIcon`) the callback message `WM_APP+1` with the event in the
lParam's low word and 1 in its high word: `0x10203` is a double click,
`0x10400` a single click (NIN_SELECT, the flyout).
In PowerShell, pass `[NullString]::Value`, not `$null`, as FindWindowW's
title: `$null` arrives as an empty string, which matches no window.
A flyout opened this way never becomes active -- only a real click on
the icon lets the process take the foreground -- so it does not hide when
something else is clicked; a click inside it, or quitting, ends that.

### A trial of the home page and the flyout

They need a server that runs, and the real one must not: put
`fake_nibbler` in its place, in a scratch installation of its own.

- `<root>\bin\nibbler.exe`: `build-debug\tests\fake_nibbler.exe`, copied.
- `<root>\package.json` from a real installation; `<root>\settings.json`
  with a port of its own (`"port": 18085`), so a real server on 8085 is
  never touched.
- `<root>\models.json` (`"format": 1`) listing a few files of your own
  under `<root>\models\<dir>\`, with their size and sha256; one of a few
  hundred MB makes the load slow enough to watch, with
  `FAKE_NIBBLER_READ=15` (ms per MB) in the app's environment.
- `<root>\models\.verified.json`, so the files count as checked without a
  hash: `{"<dir>/<name>": {"size": "<bytes>", "mtime": "<ticks>",
  "sha256": "<hex>"}}`, ticks as PowerShell's
  `(Get-Item f).LastWriteTimeUtc.Ticks`.
- In the data folder's `settings.db` (table `settings`: key, value,
  category `Settings`, type): `Settings/Server/setupDone` = `true`
  (`bool`) to skip the setup; `Settings/Personalization/windowStyle` =
  `1` (`int`) for Light.

For the settings page alone, the models do not matter: `bin\nibbler.exe`
(the fake, built fresh), `package.json` and `settings.json` are enough,
with `setupDone` = `true`, `Settings/Server/startOnLaunch` = `false` and
`Settings/UiInterface/trayNoticeShown` = `true` in the scratch
`settings.db`. Started that way the app sits in the tray; a second start
of the same build brings its window up, and Settings at the foot of the
home page opens the page. The app asks the fake `--help` as it starts, so
the page shows every row on; Save writes the scratch `settings.json`.

Even then, don't press play or Load, or stop anything, unless the user
has agreed in the message at hand: the stand-in is a `nibbler.exe` too,
the user may need the machine's memory for other work, and "do not start
or stop the server" covers it. Check the stopped state on screen and the
loaded one in the unit tests. The installed copy holds the single-instance
guard, so a trial means quitting it first: say so, and start it again
afterwards. A tray click posted just after the flyout has closed may be
taken as the click that closed it, and opens nothing: list the windows
and post it again.

Then start it with `NIBBLER_SERVER_ROOT` at the root. Its stand-in is
named `nibbler.exe` too, and process names ignore case: tell the two
apart by path (`Get-Process Nibbler | Where-Object Path -like
'*build-debug*'`). To capture a window, take its
`DWMWA_EXTENDED_FRAME_BOUNDS` and copy the screen from a thread made
per-monitor DPI aware (`SetThreadDpiAwarenessContext(-4)`): the
coordinates are then physical pixels, as the window's are.

The tests cover these messages, but not Restart Manager closing the real
app: a test executable is a console program, which Restart Manager closes
through its console instead. Check that by hand against the Release
build, which has no console: start it, register `Nibbler.exe` with
`RmStartSession`/`RmRegisterResources`, and `RmShutdown` should return 0
within a second, with `shutting down` as the log's last line.

The Debug build is a console program: every log line also goes to
stderr, in the console it was started from. Release is a GUI program
without a console. Only one instance runs per user: a second start asks
the running one to bring its window up and exits, so quit the running one
before trying a new build.

To keep a trial run out of your own profile, give it a data folder:

```powershell
$env:NIBBLER_APP_DATA = "$env:TEMP\nibbler-try"; build-debug\Nibbler.exe
```

`NIBBLER_D3D11_DEBUG=1` turns on Direct3D 11's debug layer (needs the
Windows Graphics Tools optional feature).

## Icon

`python tools\make-icons.py` regenerates `packaging\windows\Nibbler.ico`
(standard library only): the nibble grid in white, four rounded squares
with the bottom-right one hollow, which the pages and the tray icon tint
to the theme (the title bar shows none). `tst_appicon` checks its sizes
and the mark's shape (white, centred, two cells across and down with
their sides on whole pixels, the bottom-right one a ring round an open
hole at every size); rebuild after
regenerating, since the icon is compiled into `Nibbler.exe` (and the
installer and the shortcuts take it from there). It also writes
`packaging/linux/nibbler-app-<size>.png`, the Linux desktop's icon: the
mark on a dark rounded backplate, which `publish/Linux/package.sh` packs.
Re-running it rewrites the .ico with the same pixels but other bytes
(zlib differs between Python builds): keep the old file unless the mark
changed.

Windows caches icons by the program's path: after reinstalling with a
new icon, a copy of Nibbler started before still shows the old one on
its taskbar button, and the build tree's `Nibbler.exe` may too. The
installer refreshes the cache (`ChangesAssociations=yes`); for the build
tree, `ie4uinit.exe -show` does.

## Release and installer

- `tools\build.cmd release` builds `build-release\`, tests included.
- `publish\Windows\Build.cmd` builds the same tree as it is published:
  `Nibbler` alone, `-DNIBBLER_BUILD_TESTS=OFF`, and the C++ runtime
  copied next to `Nibbler.exe`. CMake keeps that option in the tree's
  cache, so a later `tools\build.cmd release --test` finds no tests;
  add `--clean` to get them back.
- `publish\Windows\Installer.cmd` builds, then compiles `setup.iss` with
  Inno Setup 6 into `publish\Windows\Output\Nibbler-<version>-arm64.exe`
  (`-x64.exe` on an x64 PC).
  Inno Setup is installed on this machine for the user, in
  `%LOCALAPPDATA%\Programs\Inno Setup 6`, where the script looks too.
- Both scripts pause at the end for a double-click. From a shell, set
  `NIBBLER_NO_PAUSE=1` first, and `--clean` rebuilds from scratch:

  ```sh
  NIBBLER_NO_PAUSE=1 cmd //c "publish\\Windows\\Build.cmd"
  ```

The version is `project(Nibbler VERSION ...)` in `CMakeLists.txt`; the
resource, the scripts, the installer and Home's App card all read it
from there. The App card's commit and build day (`BuildInfo.cpp`, from
`cmake/BuildInfo.cpp.in`) are written when CMake configures, which both
build scripts do on every run; a bare `cmake --build` keeps the last ones.

## The application's own update

`tst_appupdater` covers it against a loopback GitHub (fake release JSON,
fake installer, digest and size mismatches, SHA256SUMS, cancel, the
updater destroyed mid-download and mid-install) with a stand-in launcher
that starts `cmd.exe /c exit N` in the installer's place, and checks that
`setup.iss` carries the `/RESTARTAPP=1` `[Run]` entry. Never let a test
start the real launcher on a downloaded file: `configFor()` there gives
every updater a launcher that refuses. What no test shows: Inno Setup
elevating, its Restart Manager closing the real app, and the new version
starting with `--updated`. That needs a release on GitHub newer than the
installed version, which is the owner's to publish; then install the
older version, click Update on Home, and check `%TEMP%\nibbler-update\setup.log`
and that the server (Task Manager, `nibbler.exe`) kept running.

## x64

The x64 application is built on an x64 PC with the same scripts
(`tools\build.cmd debug --test`, `publish\Windows\Installer.cmd`), which
read the processor from the registry. It has the Nemotron Cascade-3 server
alone, so the cases about the others are skipped there
(docs/DEVELOPMENT.md, "The x64 build").

## Linux (in WSL here)

The Linux build runs in WSL 2 (`Ubuntu-24.04`, arm64), from this work
tree, and builds out of it, under `~/nibbler-app-build/<the work tree's
folder name>/<debug|release>`. From Git Bash, `MSYS_NO_PATHCONV=1` keeps
the `/mnt/c/...` path whole:

```sh
MSYS_NO_PATHCONV=1 wsl.exe -d Ubuntu-24.04 -- bash /mnt/c/<work tree>/tools/build.sh debug --test
```

`tools/build.sh [debug|release] [--target T] [--test] [--clean]` works as
`build.cmd` does and prints `BUILD OK` or `BUILD FAILED`. Inline shell in
a `wsl.exe -- bash -c '...'` loses its `$variables` to Git Bash: put
anything longer than one command into a script file and run that.

Run the app under WSLg with a scratch profile, never the real one:

```sh
export HOME=/tmp/nibbler-scratch XDG_CONFIG_HOME=/tmp/nibbler-scratch/.config \
       XDG_DATA_HOME=/tmp/nibbler-scratch/.local/share DISPLAY=:0
unset WAYLAND_DISPLAY
~/nibbler-app-build/<work tree folder>/debug/Nibbler
```

WSLg has no tray host, no notification server and no folder portal: the
log says "no panel takes a tray icon", the window is the application and
closing it quits. A screenshot: `xwd -name Nibbler -silent > shot.xwd`
(x11-apps). WSLg's window manager puts every window at +32+32, whatever
the application asks.

The Linux package: `publish/Linux/package.sh` builds the release and
writes `Nibbler-<version>-linux-arm64.tar.gz` beside the build (in
`.../package/`); its `install.sh` and `uninstall.sh` can be tried in WSL
with `HOME` set to a scratch folder.
