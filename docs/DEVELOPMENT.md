# Nibbler App: development notes

What the application does in detail, how the repository is laid out, how
to build it and its installer, and where it keeps its data. The
[README](../README.md) is the short introduction for people who use it.

Nibbler is a desktop application for Windows on Arm and on x64, drawn
through Direct3D 11, and for Linux on Arm (DGX OS, the DGX Spark) and on
x64 (Ubuntu 24.04 or newer, a PC with a graphics card), drawn through
OpenGL, written in C++20 with Dear ImGui. It is
the front end of the Nibbler server: it installs the server and the
models, loads and unloads them, holds every setting, and shows how fast
they work.

## The server, as the application sees it

One program, `nibbler`, with one `settings.json` that lists the models.
Each model is run by a *kernel*, a file of its own in the server's
folder. The server is a separate project with installers of its own; both
sides keep to the same layout and the same files, so either can update or
repair what the other installed. The application knows no model and no
kernel by name. What it shows of them it asks for:

| What | From | Read by |
| --- | --- | --- |
| The installed kernels and their options | `nibbler --describe`: a table of names, kinds, defaults, choices, help and whether an option changes the replies | `Kernels` |
| The model a kernel is for, its licence, its files with their sizes and SHA-256, its needs | `model.json` beside the kernel | `Kernels` (`ModelCard`) |
| The kernels there are to install, their releases, and each one's `model.json` | the list of kernels, `kernels.json` in the server's repository | `KernelList` |
| The memory a model takes with given settings | `nibbler --settings <file> --plan`, which touches no GPU | `ServerMemory` |
| The models, loaded or not, and why one cannot be loaded | `GET /api/models` | `ServerApi`, `ServerMonitor` |
| Loading and unloading | `POST /models/load`, `/models/unload` | `ServerApi` |
| Speeds, requests, the conversation cache | `/metrics`, `/slots` | `ServerMonitor` |
| The experts each token goes through | `GET /api/routes`, for a model with the ability `routes` | `RoutesMonitor` |

Two options are known by name, `context` and `slots`: they come first and
have sliders. Every other one is a row made from the table, so a new
kernel, or a new option of one, needs no change here.

`ServerController` (`src/app/`) holds it all together: what is installed,
the settings, the jobs that change either, and the server itself.
Everything in it lives on the main thread; what waits runs on threads of
its own and reports through signals. One job that writes files runs at a
time.

**Starting.** `ServerProcess` runs `bin/nibbler --settings settings.json`
without a window, its output in `logs/server.log`. It answers a moment
later; the models are loaded over HTTP from then on. A server of this
installation that already answers on the configured port is taken on
instead, and a port that another program holds is refused with that
program's name. *Load* on a stopped server starts it with
`--no-load-at-start` and then loads the one model asked for.

**Stopping.** It asks for a clean stop -- the event
`Local\nibbler-stop-<pid>` on Windows, SIGTERM on Linux -- which saves the
conversations, and ends the process where that takes longer than
`kCleanStopSeconds`. It stops only a process that listens on its own port
and whose program is this installation's, or the one it started. Quitting
the application leaves the server running; the next start takes it on.

**Failing.** The reason shown is the server's own: the last `error: ...`
line of its log, or the error an answer carries (`asSentence()` gives it
a capital and a full stop). `ServerNotice` decides what is the most
pressing thing to say, with its button, for the info bars of Home, the
Models page and the flyout.

**Settings that need a restart.** The server reads its settings as it
starts. After a save that differs from what it was started with
(`restartNeeded()`), an info bar says so, and its button restarts the
server and loads the models again that it had loaded. A model added while
the server runs is restarted for as it is loaded.

## Kernels from the list

The server's package brings its default kernel, or none; the others come
one by one, as archives of their own. The *list of kernels*
(`docs/kernels.md` in the server's repository has its form) says which
there are: for each kernel its releases, newest first, each with the
interface of the server it is made for, an archive for each kind of PC,
and the whole `model.json`, so a model that is not installed has the same
card as one that is.

- **Reading.** `ServerController::refreshKernelList()` reads it on a
  thread of its own as the setup, or the Models page, is shown, at most
  every few minutes. The installed models are there at once, the others
  come with the list. `KernelList::read()` takes the address in the code,
  waits a few seconds at most, and falls back to the `kernels.json` of the
  installation; the card *More models* then says so, with *Try again*.
- **Untrusted.** The list is data from the network. A kernel, a release or
  a package whose name could leave a folder, whose address is not `https`
  (`http` only on this PC) or whose checksum is no SHA-256 is left out and
  logged; the rest is used.
- **What is offered.** The first release for the installed server's
  interface with a package for this PC, where the model can run on one of
  its GPUs (`ServerController::offers()`). Where that leaves nothing, and
  no model is installed, a card says that none runs on this PC's GPU.
- **Installing** (`KernelInstaller`). The archive's size and SHA-256 are
  compared, it is unpacked in a temporary folder, its names and its
  `package.json` are checked, and the server loads the kernel once, alone
  (`nibbler --kernels <folder> --describe`). Then the server is stopped,
  the kernel's folder is put in place as a whole, and the server is
  started again. *Download* on a model's card does this first and goes on
  with the model's files, as one job.
- **Updating.** A newer release for the installed server is offered on
  the model's card. A new server brings the installed kernels of the list
  along (`ServerPackageInstaller`): each gets the newest release that
  fits it. Where there is none, or it cannot be had, the kernel stays, and
  its card says that it needs an update. A kernel is never replaced by an
  older version, and never touched where it is not on the list.
- **Removing.** *Remove* on a card takes the model out of the settings,
  and with a kernel's last model the kernel too, but for the server's
  default one. The model's files are deleted only where that is ticked,
  and only those in the installation's own `models` folder that no other
  model uses.
- **Not from the list.** A kernel is a program with full access to the
  PC. One that is neither on the list nor from the server's package is
  used, and its card carries a warning. The application does not install
  such a kernel; the server's installer does (`-AddKernel`).

## The GPUs

A kernel is for the GPUs of one maker. `Gpus` names one by a text, its
maker and its architecture, as `model.json` does in `gpus` and
`memory_on`: `nvidia:12.1`, `amd:gfx1151`. A model without `gpus` runs on
every PC. The PC's GPUs are a list (`PcFacts::gpus`), and a model goes by
the first of them that it names (`ModelCard::gpuOf()`): its parts, its
memory and what is said against it. A part with `gpus` is offered for that
GPU alone; where no GPU is known at all, every part is.

NVIDIA's come first and are read from `nvidia-smi`. AMD's are read from the
display class in the registry, the architecture by the device's id from the
table in `Gpus.cpp`, and on Linux from kfd's topology in `/sys`. Where
`nvidia-smi` names no GPU, NVIDIA's are looked for in the display class and
on the PCI bus: the driver does not answer, and the setup and the cards say
so. One whose architecture is not known (`nvidia:`, `amd:`) speaks against
no model for that maker's GPUs: such a model is offered with every part,
and its card says that it is not known whether it runs here
(`ModelCard::unsureOf()`). Other makers' are left out.

The kernels for AMD's GPUs load Vulkan. Where Linux knows no Vulkan
library, or has no driver for AMD's GPUs in it, the check warns and the
model's card says what to install, before its files are downloaded
(`PcFacts::vulkanFound`).

On Linux the processor tells whose memory the GPU works in: Arm's share
the system's (`MemoryFacts::unified`), a card in an x64 PC has its own.

## The pages

**The setup** (`SetupPage`), a wizard in the main window at a fixed size,
comes up on the first start and from Home's *Run the setup again*:

1. *This PC* (`PcCheck`): the system and processor, the GPU, the CUDA
   version its driver supports, the memory, the GPU's share of it and the
   disk. What is asked for comes from the installed kernels' `model.json`,
   so before a server is installed only what every kernel needs is
   checked. A failed check stops here, a warning does not. NVIDIA's driver
   and libraries are asked for only where a model is for its GPUs.
2. *Server*: where it goes, and its package: the latest release from
   GitHub (`ServerRelease::kRepository` names the repository, the only
   place that does), or a package file from the disk. Without a release
   the step says so and offers the file; one older than
   `ServerRelease::kFirstVersion` is of a server for one model and counts
   as none.
3. *Models*: the cards of the Models page: what an earlier installation
   has, to take over; what the installed kernels and those of the list can
   run, to download; or a folder that has the files.
4. *Done*: the model that loads first, whether it fits this PC's memory,
   and whether to load it now.

**Home**: the App card (version, updates, folders, licence), the Model
card (its state, *Load* and *Unload*, the list to switch with, the
conversation cache's counters), the Server card (state, version, address,
dashboard, folder, log) and the setup again. A card's header fills from
the left as a model loads or an update installs.

**Models** (`ModelsPage`, `ModelCards`): a card for each model in the
settings -- its state, *Load*, *Unload*, *Options*, whether it is the
default one, its folder, its files and optional parts, *Remove* -- and one
for each kernel, installed or on the list, whose model is not there: what
it is, its licence, what it needs, what speaks against it on this PC,
*Download* or a folder. A model's options open over the page.

- A folder of the user's is used where it is. The job deletes nothing in
  it and writes only what is missing; a file there that is not the one
  `model.json` names is left as it is, and named, until the user presses
  *Replace it*. Or the folder is used unchecked, for another version of
  the model; the server says whether it can load it.
- A download goes to `<name>.part`, is hashed as it comes and gets its
  name once its SHA-256 is right. It resumes where it stopped.
- A part's `with` and `without` options are set as the part comes and
  goes.
- Several parts may share an option, a drafter for each GPU say. Which of
  them a model uses is what the option's folder holds
  (`ServerController::partsInUse()`), also where this PC is offered
  another: that one is checked and repaired, and the other offered in its
  place. A folder with none of them is the user's own and is not checked.

**A model's options** (`ModelOptionsPage`): *Memory* on top, then the
model's name and folder, the context and the slots, the other options, and
closed at the foot those that change the replies. A flag is a switch, a
choice a list, everything else a field; a row says the option's help and
its default, and one that changes the replies carries a mark. Only values
that differ from the default are written.

The memory card is the server's own dry run of the form as it stands
(`MemoryPreview`): the settings are written to a temporary file, and
`--plan` is run on it in the background, one at a time, the latest change
last. `MemoryView` makes the bars from the answer: one for the GPU's
memory and one for the system's, or a single one where the two share all
of it.

**Server** (`ServerPage`): the network, how models are loaded, thinking,
pictures, saved conversations. `keepDisplayOn` is offered on Windows alone,
and only where the installed server is newer than 1.0.1: an older one does
not start over a setting it does not know.

**Benchmark** (`BenchmarkPage`): below.

**Live view** (`ModelViewPage`): which of the model's experts each token
goes through, live, for a model whose kernel tells it. A grid of its
layers by its experts, the size from the server's answer (`ExpertGrid`):
the latest token's experts light up and fade over about a second, a bar
beside each row shows how many of the layer's experts the last 32 tokens
used, and the last 60 tokens run along under it. Over the grid lie the
tokens' paths, each through the expert the router weighted highest in
each layer. A token's experts all work on it and their outputs are
summed, so the line shows the router's choices in turn, not a wire. A
click on a token keeps its path.

The columns are in an order learned for each layer (`ExpertOrder`), since
an expert's number means nothing from one layer to the next: experts that
follow one another often are placed near each other, by the barycentre
method of layered graphs, from counts that fade with a half-life of
100,000 tokens. Every 2 s the layout is done again, and taken only where
it lays the last 512 tokens' paths out at least 5 % straighter, so the
columns settle. *By number* shows them as they are numbered, *Reset order*
forgets what was learned. The order is kept in `expert-order.bin`, for one
size of grid. The page and the flyout share one `RoutesFeed`: one poller,
about twenty times a second while either is on show, one order, one
writer of the file.

**The tray.** The application lives in the notification area. A click on
the icon shows the flyout over the taskbar (`TrayFlyout`, `FlyoutView`),
framed as Windows' Quick Settings: the tokens a second written and read
over a graph of the last minute, and a footer with a play/stop glyph, the
model's state, the server's address and a gear that opens the window. A
click on the graph changes it for the Live view's grid and back, which is
remembered. Where something is wrong an info bar takes the graph's place;
its button opens the page that says more. The icon carries an orange dot
while an update is out and a red square while the server has failed
(`IconBadge.h`). A double click opens the window; closing the window puts
it away again; the menu's Quit ends the application. Where the desktop
takes no icon, the window is the application and closing it quits.

Windows 11 puts a new icon among the hidden ones, under the arrow beside
the clock; the first start says so once, in a notification.

**The look.** Windows 11's own: title bar, type, colours, metrics, in two
themes, Dark (the default) and Light. The main window shows Mica behind
its pages, the flyout acrylic, on Windows 11 22H2 and later. Charts draw
writing in blue (`#338ced` on Dark, `#257de0` on Light) and reading in
orange (`#e76624`, `#f47230`), the colours of the README and the server's
dashboard (`Theme::chartWriting`, `Theme::chartReading`); buttons,
switches and focus keep the Windows accent. All colours meet WCAG 2.2 AA
but one: Light's reading orange is 2.6:1 to 2.8:1 on its grounds, under
the 3:1 a graph asks for; the figure beside each line carries its value.

## Models of earlier installations

A server for each model was installed before in a folder of its own, with
settings in a form of its own. Where such an installation is found and the
server has no model yet, the setup and the Models page offer to take its
models over (`OldInstallations`): each becomes an entry of
`settings.json`, its options under the kernel's names, its files used
where they lie. What becomes of each setting is written in
`installer/earlier-settings.json` of the server's installation, which the
server's installer goes by too. What could not be taken over is listed.
The earlier installations are not changed.

The server for Qwen4 had the folder this one has. It is known by its
`package.json` or `models.json`, and where these are missing by its
`settings.json`: one that names no model and has a setting only that
server had (`InPlaceUpdate::hasEarlierSettings`). Where this server's
package was unpacked over it, such a file is still there; none of it is
read as this server's, its models are offered as above, and it becomes
`settings.earlier.json` when settings are saved.

## The application's own update

`AppUpdater` asks GitHub for the application's latest release
(`api.github.com/repos/HelgeMagnusKeck/Nibbler-App/releases/latest`): at
the start, quietly, where *Look for updates* is on, and on a click. Only a
tag newer than `project(Nibbler VERSION ...)`, compared part by part as
numbers, offers *Update*. That downloads the asset `Nibbler-*-arm64.exe`
(the x64 build `-x64.exe`) into `%TEMP%\nibbler-update`, checks it against
the asset's size and its SHA-256 (GitHub's `digest`, else the release's
`SHA256SUMS`; without either nothing is downloaded), holds it open against
writes, hashes it once more through that handle, and starts it with
`/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /CLOSEAPPLICATIONS
/NORESTARTAPPLICATIONS /RESTARTAPP=1 /LOG="%TEMP%\nibbler-update\setup.log"`.

1. The installer asks Windows for an administrator itself. Started without
   elevation, it knows the user who clicked, which `runasoriginaluser`
   rests on.
2. Its Restart Manager closes `Nibbler.exe`, which takes that as Quit. The
   server runs from its own folder, holds none of the installed files and
   is not touched: a loaded model stays loaded.
3. `setup.iss`'s `[Run]` entry for `/RESTARTAPP=1` starts
   `Nibbler.exe --updated` as the original user, which opens the window on
   Home and takes on the running server.

Where the installer ends while the application still runs -- Windows'
prompt declined, cancelled, failed -- the row says so, and *Update* can be
tried again. On Linux the button opens the release's page.

## The benchmark

The page measures one model, chosen at its top, which is loaded first where
it is not. Each has its own results while the application runs
(`BenchmarkPage`). It can also measure another engine that answers on the
port.

`BenchmarkPage` shows a card for each `BenchmarkGroup` (`src/server/Benchmark.h`):
Writing code (the C++ / C# / JS tasks), **Writing prose**, **Files with line
numbers**, Prefill, **Time to first token**, **Agent turns** and Several
requests at once. Prose has the six tasks of the Nibbler server's
`tools/prosebench.py`, with its texts and token limits (the paragraph in
`BenchmarkSamples::proseSource()`): short story, essay, explain, letter,
rewrite prose (present tense) and translate (into German). They are sent as the
coding tasks are (same body, thinking off, one at a time) and judged by the
writing speed, so they also work against another server, whose tokens are
counted from the stream and the usage chunk. The group's average and peak are
its own: the prose average does not join the writing (code) average, so
earlier coding averages stay comparable. A test's peak is its fastest second of
writing; one that is over sooner counts with its speed, so that a group's peak
is never below its average.

**Files with line numbers** has the cases of the server's
`tools/numbered_replay.py` on the C++ sample: the header as agents' read
tools show a file -- numbered as `cat -n` numbers it (`"     1\t"`), behind
an arrow (`"     1→"`), a colon (`"1: "`) or a bar (`"   1 | "`), and as it is
-- asked back whole with one name changed (a rewrite) and with only two
functions changed (an edit). The answer has no numbers, so the server copies
the file past them; judged by the writing speed, with the share of drafts
taken. **Time to first token** times the request from sent to its first text
(thinking, answer or tool call; else the first timings of a written token):
a one-line prompt and a ~31K-token one read cold, the next turn of a
~16K-token conversation with the cache on for both turns (the next turn's
first token is the figure, the cached tokens beside it), and four prompts of
1K / 4K / 8K / 16K tokens sent at once (their median, each beside it). Its
card has no chart and no header figures.

**Agent turns** replays a coding agent's session, one request a step, the
way agents talk to a server: a system prompt of about 12,000 tokens
(`BenchmarkAgent.cpp`: rules, project notes, three files open in the
editor), five tools (`read_file`, `edit_file`, `write_file`,
`search_files`, `run_command`), the user's task about the C++ sample, then
each step the one before with the next tool call and its result added --
the file with `cat -n` numbers, an edit of the whole function, a build that
fails on a missing include, the fix and a passing test run. The tool calls
are scripted (`benchmarkAgentBody()`), not the model's own, so every run
sends the same requests; one session mark per run, the cache on, seed 42,
thinking off, 256 to 1,024 tokens a step. Each row shows the step's first
token, its writing speed, the tokens read and those the cache gave, and its
time; the header the mean first token of steps 2-5 and the session's time.
A step picked alone reads the session so far cold.

Every request of a test sent at the same moment has a seed of its own: 42,
43, 44, ... in the order sent (one seed would have them all write the same
text in step). **Several requests at once** sends, for each count, the C#
new code request n times and right after it n different coding requests
("n at once, different requests": request i the i-th line of
`BenchmarkSamples::atOnceTasks()`, 32 tasks in ten languages): one prompt
shares its experts and drafts among the requests and flatters the batch,
so both are measured and shown; the card's average stays the same
request's, comparable with runs before. The server's `tools/appbench.py` sends the same tests from a
script, with the samples and the agent's texts read from
`BenchmarkSamples.cpp` and `BenchmarkAgent.cpp`; `--list` checks its test
names against `Benchmark.cpp`.

The page offers a read, a first token test or an agent step only where
its prompt leaves room to answer in the context (`benchmarkShown()`): the
one set, or once the model is loaded the smaller of that and the one the
server reports (`GET /props`, `default_generation_settings.n_ctx`), since
a kernel may take only what fits the memory. A run reads the same from `/props`
and does not send a picked test that does not fit: its row says
"Skipped" and why, and it is in no average.

A new group goes in the enum, the tests in `makeTests()` in the order the
cards should show, and in the page's switches on the group.

## Layout

| Path | What |
| --- | --- |
| `src/main.cpp` | Entry point: single instance, services, application, window |
| `src/app/` | `NibblerApp` (the pieces put together), `ServerController` (the server, its installation, its settings and the jobs), the pages (`SetupPage`, `HomePage`, `ModelsPage` with `ModelCards`, `ModelOptionsPage` and `ServerPage` on `FormPage`, `BenchmarkPage`, `ModelViewPage`, built with `CardBuilder` and `PageKit`), `ServerNotice` (the info bars), `MemoryPreview` and `MemoryBar`, `RoutesFeed`, the tray flyout (`TrayFlyout`, `FlyoutView`, `FlyoutPlacement`), `AppUpdater`, `BuildInfo`, `DisplayText`, `MainWindow`, `Services`, `WindowGeometry` |
| `src/server/` | The server: its folder's layout (`ServerLayout`), what is installed (`InstalledServer`), its settings (`ServerSettings`), its kernels and their models (`Kernels`), the PC's GPUs (`Gpus`), those there are to install (`KernelList`, `KernelInstaller`), its release and package (`ServerRelease`, `ServerPackageInstaller`; `PackageFiles`: unpacking and putting folders in place), a model's files (`ModelInstaller`, `VerifiedCache`), the PC's check (`PcCheck`) and its memory (`ServerMemory`), the running server (`ServerProcess`, `ServerApi`, `ServerMonitor`, `SpeedMeter`), the expert routes (`ExpertRoutes`, `RoutesMonitor`, `ExpertOrder`), the benchmark, `OldInstallations` |
| `src/net/` | `HttpClient`: requests and resumable downloads (WinHTTP, libcurl on Linux); `GitHubRelease`; `VerifiedDownload`: a download checked against its size and SHA-256 |
| `src/ui/` | The widget toolkit on ImGui: `Application`, `Window` (the main window and popups), `Widget`, `Layout`, `Painter`, fonts |
| `src/widgets/` | WinUI 3's controls, the navigation, the charts, the expert grid, the title bar, window backdrop, corners and resizing |
| `src/platform/` | The Direct3D 11 renderer and the Windows window layer, the tray icon, the file pickers, opening a page or a folder; beside them their Linux pairs (`*Linux.cpp`, `GlRenderer`) |
| `src/theme/` | The Dark and Light themes (`Theme.cpp`), title bar metrics (`PlatformStyle`), typography, backdrop |
| `src/icons/` | `IconEngine`: icons rasterised, cached and drawn tinted; the application icon |
| `src/core/` | Signals, objects, timers, background tasks, logging, settings (SQLite), paths, SHA-256; `Machine.h`, the one place that asks which processor the build is for |
| `resources/assets/` | Embedded in the binary: the icons |
| `third_party/` | Vendored: ImGui (docking), GLFW, FreeType, SQLite, nanosvg, nlohmann/json; their licenses in `THIRD-PARTY-NOTICES.md` (update it when one of them is updated) |
| `packaging/` | The application icon, the resource script and the manifest; the Linux desktop's icons |
| `cmake/` | The source list (`NibblerSources.cmake`), the resource embedding, and `BuildInfo.cpp.in` (the commit and build day) |
| `tools/` | `build.cmd`, and `build.sh` for Linux; `make-icons.py`, which draws the application icon; `embed/`, the build's resource embedder |
| `publish/Windows/` | The release build and the installer |
| `publish/Linux/` | The Linux archive (`package.sh`), its `install.sh`, `uninstall.sh` and desktop entry |
| `tests/` | One executable per `tst_*.cpp`, on `tests/NibblerTest.h`; `fake_nibbler`, the stand-in for the server; `FakeInstallation.h` and `PageFixture.h`, an installation and pages around it; `FakeKernelList.h`, a list of kernels with its archives on a server of the test's own |

## Requirements

- Windows 11 on ARM64 or on x64. Nibbler is built natively on each, for the
  machine it is built on: the build runs a tool it has just built, and the
  tests, so the machine has to run what it builds. CMake refuses x86 and
  ARM64EC.
- Visual Studio 2022 or later, or its Build Tools, with "Desktop
  development with C++" and, on ARM64, the ARM64 build tools
  (`Microsoft.VisualStudio.Component.VC.Tools.ARM64`).
- CMake 3.21 or later and Ninja. Visual Studio's "C++ CMake tools for
  Windows" ship both; `tools\build.cmd` finds them there.

On Linux:

- arm64 (aarch64) or x64 (x86_64): DGX OS, Ubuntu 24.04 or newer. As on
  Windows, the build runs what it builds, so each is built on a machine of
  its own kind (or in WSL 2 on one). A container of Ubuntu 24.04 with the
  packages below does as well; the tests that draw want an X server there
  (`xvfb-run`).
- GCC 13 or later, CMake 3.21 or later, Ninja and pkg-config, and the
  headers of the system's libraries Nibbler and GLFW use:

  ```sh
  sudo apt install g++-14 cmake ninja-build pkg-config \
      libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libxext-dev \
      libgl-dev libfontconfig-dev libdbus-1-dev libcurl4-openssl-dev
  ```

  Running needs only their libraries (`libx11-6`, `libgl1`,
  `libfontconfig1`, `libdbus-1-3`, `libcurl4t64`), which a desktop
  installation has.

Everything else is vendored.

## Building

```bat
tools\build.cmd [debug|release] [--target T] [--test] [--clean]
```

It finds Visual Studio itself (vswhere) and sets up its tools for the
machine (`vcvarsarm64.bat` or `vcvars64.bat`), so it runs from any shell:
`debug` (the default) builds `build-debug\`, `release` builds `build-release\`, `--test` runs
the tests after the build. From Git Bash:
`cmd //c "tools\\build.cmd debug --test"`.

By hand, from a developer prompt for the machine (`vcvarsarm64.bat`, or
"ARM64 Native Tools Command Prompt"; on x64 `vcvars64.bat`):

```bat
cmake -S . -B build-debug -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build-debug
ctest --test-dir build-debug --output-on-failure
```

On Linux:

```sh
tools/build.sh [debug|release] [--target T] [--test] [--clean]
```

It takes the same arguments, picks `g++-14` or `g++-13`, and builds out
of the work tree, in `~/nibbler-app-build/<the work tree's folder
name>/<debug|release>`, so a Windows checkout can be built from WSL
(`/mnt/c/...`) without the two builds meeting. Warnings are errors there
(`-Wall -Wextra -Werror`). From Git Bash on Windows:

```sh
MSYS_NO_PATHCONV=1 wsl.exe -d Ubuntu-24.04 -- bash /mnt/c/<work tree>/tools/build.sh debug --test
```

A change is done when both builds and both test runs pass; before a
release the x64 builds and their tests too, on an x64 PC.

`NIBBLER_TEST_KERNEL_LIST=<address or file>` makes `tst_kernelinstaller`
download every archive a real list of kernels has for the system it runs
on, and check it as an installation does, without running any of it.

**Running it in WSLg.** WSL 2's own display runs the Linux build (on
Mesa's software OpenGL), enough to see a page; start it with a profile of
its own, so the real one stays untouched:

```sh
export HOME=/tmp/nibbler-scratch XDG_CONFIG_HOME=/tmp/nibbler-scratch/.config \
       XDG_DATA_HOME=/tmp/nibbler-scratch/.local/share DISPLAY=:0
unset WAYLAND_DISPLAY
~/nibbler-app-build/<work tree folder>/debug/Nibbler
```

WSLg has no panel for the tray icon, no notifications and no folder
portal, so there the window is the application and closing it quits;
GNOME on a DGX Spark has all three (the tray icon through the
AppIndicator extension, which Ubuntu's GNOME has on).

## Deployment

| Build | Package | Install |
| --- | --- | --- |
| `publish\Windows\Build.cmd` | `publish\Windows\Installer.cmd` (Inno Setup 6.3 or later) produces `publish\Windows\Output\Nibbler-<version>-arm64.exe`, on an x64 PC `Nibbler-<version>-x64.exe` | the installer |
| `publish/Linux/package.sh` | `Nibbler-<version>-linux-arm64.tar.gz`, on an x64 PC `-linux-x64.tar.gz`, beside the release build in `~/nibbler-app-build/<work tree folder>/package/` | `./install.sh` from the unpacked archive |

The Windows scripts build `build-release\` at the repository root, the application
alone with the tests switched off; a Release build puts the C++ runtime of
its architecture next to `Nibbler.exe`, and the installer ships it from
there. Both installers come from one `setup.iss`, which the scripts give the
architecture (`/DArch=`), and each installs on its own Windows only: the
ARM64 one refuses x64, the x64 one Windows on ARM. The version comes from
`project(Nibbler VERSION ...)` in `CMakeLists.txt` and nowhere else.

A release the application's own update finds: on
`github.com/HelgeMagnusKeck/Nibbler-App`, tagged `v<version>` (three or
four numbers), not a draft or a pre-release (the API's "latest" leaves
those out), with the installer `Installer.cmd` built,
`Nibbler-<version>.0-arm64.exe`, as an asset, and the x64 PC's
`Nibbler-<version>.0-x64.exe` beside it (each application takes its own;
where its own is missing it says so) -- GitHub gives each asset
its SHA-256 as `digest` -- and a `SHA256SUMS` beside it (`sha256sum`'s
format), which the update reads where an asset has no digest. A release
without a SHA-256 for its installer is not installed. Publishing one is
the owner's decision; the first release with a version above an installed
one is what that installation's App card offers.

**Linux.** `package.sh` builds the release with `tools/build.sh`, strips
it and packs it with the licence and notices beside it (Home's buttons
open them from the program's folder), the desktop entry, the icon (the
PNGs `Nibbler.ico` holds, 16 to 256 px) and `install.sh` /
`uninstall.sh`. `install.sh` needs no root: the program goes to
`~/.local/lib/nibbler-app`, a link to it to `~/.local/bin/nibbler-app`,
the entry and the icon to `~/.local/share/applications` and
`~/.local/share/icons/hicolor` (both named `nibbler-app`, as the window's
class is, so the dock matches them), and with `--autostart` an entry to
`~/.config/autostart`, so Nibbler starts with the session into the top
bar. Run again, it updates in place; `--no-autostart` takes the autostart
entry away. `uninstall.sh` (also copied into the program's folder) takes
away what it put there and leaves the settings and the server. On Linux
the application does not update itself: its App card finds the same
latest release on `github.com/HelgeMagnusKeck/Nibbler-App`, with or
without a Linux archive in it, and its button opens the release's page.
The Linux archives go into the same release as the Windows installers.

## Application icon

`python tools\make-icons.py` draws the icon: the nibble grid, four
rounded squares in two rows of two (a nibble's four bits), three solid
and the bottom-right one hollow, a ring; one colour as the glyphs on
Windows 11's dark taskbar are, at every size Windows 11 asks for (16 to
256 px). Each size is drawn on its own with the grid snapped to whole
pixels, so the cells' sides and the gaps stay crisp and the ring's hole
stays open at 16 px (cells 5 px, a 1 px ring round a 3 px hole); only
the rounded corners are anti-aliased. It writes
`packaging\windows\Nibbler.ico` and needs nothing beyond Python's
standard library. Run it after changing the mark and commit what it
writes; `tests/tst_appicon.cpp` checks every size and the mark's shape.

The shell shows the icon as it is, white: on the taskbar button, in
Alt+Tab, Explorer and the Start menu. Where Nibbler draws it itself it
takes the .ico's image for the size and tints it to the theme: the
pages' text colour (the setup's Done step), and in the notification
area the taskbar's own glyph colour, white on a dark taskbar and black
on a light one. The title bar shows none. Windows keeps icons
in a cache by the program's path; the installer has Explorer refresh it,
so an update that changes the icon shows the new one.

On Linux the desktop's icon stands the white mark on a backplate, a
rounded square in the application's dark ground (#202020): GNOME's dock
and launcher may be light, where the white mark alone is lost.
`make-icons.py` writes it as `packaging/linux/nibbler-app-<size>.png`
(16 to 256 px), which `publish/Linux/package.sh` packs for the launcher,
and the application draws the same for its window
(`NativeAppIconLinux.cpp`, `applicationIconOnPlate()`;
`tests/tst_linuxdesktop.cpp`). The pages tint the mark alone, and the
tray icon stays the white mark: GNOME's top bar is dark, and its other
icons are glyphs without a plate. It takes the Windows icon's marks, the
update's orange dot and the failure's red square, in its pixmaps. The
Windows .ico keeps the mark alone, as Windows 11 wants an application
icon.

## Where Nibbler keeps its data

In `%APPDATA%\Nibbler` (on Linux `~/.config/nibbler`, or
`$XDG_CONFIG_HOME/nibbler`):

- `settings.db`, the application's own settings: the window's geometry and
  state, the theme and background effect, whether the tray notice was
  shown, `checkUpdatesOnStart`, `flyoutGraph`, and of the server only
  `Settings/Server/folder` (empty for the default), `ready` (the setup has
  been through) and `startOnLaunch`;
- `expert-order.bin`, the Live view's learned order;
- `logs\nibbler.log`, the log;
- `log-level`, the lowest level the log writes (0 debug, 1 info, 2
  warning, 3 error).

The server is in `%LOCALAPPDATA%\Nibbler`, on Linux
`~/.local/share/nibbler`, unless the setup was given another
folder:

```
bin/nibbler(.exe)           the server
bin/kernels/<name>/         a kernel, with its model.json
settings.json               the server's settings
package.json                version, platform, interface, the kernels of the package
kernels.json                the list of kernels as it was for this version
models/<folder>/            downloaded model files
models/.verified.json       the checksums found, with the size and time the files had
store/                      saved conversations
logs/server.log             the running server's output
```

`settings.json` is the server's own form, described in its documentation;
the server refuses to start over a key it does not know, so nothing of
the application's own is in it. The application writes values that differ
from the defaults, and keeps every key it does not know, the server's and
each model's, as it was (`ServerSettings`). A file it cannot read is not
written over.

What it reaches on the network: `api.github.com` for the server's and the
application's own latest release, and GitHub's download of either on a
click; `raw.githubusercontent.com` for the list of kernels, as the models
are shown and with a server's update, and GitHub's download of a kernel on
a click; `huggingface.co` for the models' files; and the server on this PC.

Environment variables:

- `NIBBLER_APP_DATA`: an absolute path, used instead of
  `%APPDATA%\Nibbler`. The tests use it to keep out of your profile.
- `NIBBLER_SERVER_ROOT`: an absolute path, used instead of the server's
  default folder.
- `NIBBLER_KERNEL_LIST`: an address or a file, used instead of the list of
  kernels; nothing else is read where that fails. The tests set it to a
  list of their own, so that none asks a real address.
- `NIBBLER_D3D11_DEBUG=1`: asks for Direct3D 11's debug layer, which needs
  Windows' optional Graphics Tools feature.
- `NIBBLER_SHOTS`: for `tst_screenshots` (Windows): a folder, into which it
  draws the pages as BMP files. `NIBBLER_SHOTS_SERVER` names a server's
  installation to show instead of the stand-in's; it is started and its
  default model is loaded, so make a copy for it, never the user's own.
