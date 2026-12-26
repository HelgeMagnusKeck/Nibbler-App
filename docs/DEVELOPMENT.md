# Nibbler App: development notes

What the application does in detail, how the repository is laid out, how
to build it and its installer, and where it keeps its data. The
[README](../README.md) is the short introduction for people who use it.

Nibbler is a desktop application for Windows on ARM and on x64, drawn
through Direct3D 11, and for Linux on arm64 (DGX OS / Ubuntu 24.04, the
DGX Spark), drawn through OpenGL, written in C++20 with Dear ImGui. It is
the front end of the
Nibbler inference server: it installs the server and its model with a
few clicks, loads and unloads the model, and shows how fast it works.
What follows is the arm64 application, for Windows and Linux; the one for
x64 is a part of it ("The x64 build" below).

**The setup.** The first start opens the window on a wizard, at a fixed
size: it cannot be resized or maximised until the setup is done. Its
first step, *Choose models*, takes Qwen4-35B-A3B, Mistral 5 Nano and
Nemotron Cascade-3, one or more (see "Two servers" and "The third server"
below); with Qwen alone the steps after it are:

1. *This PC*: what the server needs, checked: Windows on Arm, the NVIDIA
   GPU (compute capability 12.1) and its driver (616.41 or later), 120 GB
   of memory, 32 GB of it for the GPU, and room on the disk. A PC with
   64 GB (60 GB and more; on Linux 56 GB of MemTotal) warns rather than
   fails: experimental, with the settings for 64 GB machines
   (`ServerMemory::sixtyFourGbSettings()`, the server's docs/memory.md
   recipe, measured on one such PC: the tables in the GPU share, 81,920
   tokens, one request at once, the 8-bit cache of 1 GiB, prompt chunks of
   4,096 tokens, 8 resume points, pictures with a 32 MiB cache; pictures
   off is the leaner choice and stays off), which the setup applies
   itself; servers up to 0.4.6 may still fail while they build their CUDA
   graphs. The *Memory for
   Windows* row then judges those settings: the tables in the share, so
   it asks for the share they need (48 GB: past the 8 GB step's 56, the
   most the NVIDIA app gives, where the GPU side fits it with 1 GiB for
   the display, as the server's own advice has it) where the share is smaller,
   and for a smaller one where it leaves Windows too little; where the
   installed server takes `--plan` and `--tables-gpu` and the model is in
   place, the row is the server's own dry run of them, its share range
   and needs (`ServerController::setPcCheck()`, the value ends "(the
   server's plan)"). On Linux *Memory free now* judges the same settings
   (about 47 GB for a start; there is no share to set). On Windows a
   64 GB PC gets a *Pagefile* row as well: Windows' commit limit (its
   memory and its pagefile as large as it is now, `GlobalMemoryStatusEx`'s
   `ullTotalPageFile`) below 72 GB warns, with the pagefile the server's
   docs/memory.md advises (64 GB initial, 96 GB at most: the reporter of
   issue #4 crashed once with 59 of 60.7 GB committed, and not again with
   it; with a 48 GB share Windows has about 15 GB, so that pagefile makes
   the limit about 79 GB). On
   Linux the driver is judged by the CUDA version it supports against the
   server package's (`package.json` `cuda`; 13.0 before one is installed,
   which DGX OS 7's driver 580 runs), as the server's `install.sh` does:
   older fails, with the driver to install. After the
   share, a row *Memory for Windows* (`src/server/ServerMemory.*`): the
   server keeps about 23 GB of tables in pinned Windows memory, which has
   to fit what the share leaves Windows and the part of it the GPU can map
   (DXGI's shared system memory). A share too large for that, or too
   little memory free now, warns with what to do (the share to set in the
   NVIDIA app, or to close programs) and does not block: it is a setting,
   so *Next* stays on. No advice asks for more than the NVIDIA app gives:
   it caps the share at 75 % of the memory installed (48 GB of 64, 96 of
   128; `ServerMemory::shareMostGb()`), and every range the App names,
   its own or the server's dry run's, ends there.
2. *Server*: where it goes (`%LOCALAPPDATA%\Nibbler` unless another
   folder is chosen), and the server's latest release, downloaded from
   GitHub, checked against its SHA-256 and installed, with a progress bar.
3. *Model*: the model's files, about 45 GB, downloaded from Hugging Face
   with a progress bar, or taken from a folder the user already has (an
   earlier installation, say): every file is checked by its SHA-256, a
   file on the same drive is hard linked rather than copied, and whatever
   is missing is downloaded. A download that stops resumes where it left
   off. A folder used where it is (the model folder, settings.json's
   `modelDir`) is the user's: the job deletes nothing in it and writes
   only missing files and their `.part`s. A file there under one of
   models.json's names that is not a version models.json accepts (another
   size, or another SHA-256) is left as it is
   (`ModelInstallResult::differing`); the info bar names it, and its
   *Replace it* is the user's word for that file
   (`ModelInstallOptions::replaceInModelFolder`). Nibbler's own folder is
   repaired without asking, as before. Nothing is deleted before its
   replacement is there: a new file, downloaded, copied or hard linked,
   comes to the `.part` and is renamed over the old one once its SHA-256
   is right, so a download that fails or is cancelled leaves the old file
   as it was.
4. *Done*: whether the model fits this PC's memory as it is, and whether
   to load it now, and whenever Nibbler starts. The card asks the
   installed server's dry run (`nibbler.exe --plan` with the saved
   settings: one line of JSON, no GPU, no model; servers after 0.4.2,
   `ServerController::checkMemory()`) and shows its answer: what the
   model takes of the GPU's share and of Windows' memory and the
   conversation cache it gets, or the server's own sentence on why it
   would not start and what to change. A server without the dry run
   (0.4.2 and before) leaves the card to the PC check's *Memory for
   Windows* row: shown where that warns, hidden otherwise. A server that
   runs is asked with its port; its plan is shown where it counted the
   running server as stopped (`runningServer.counted`, servers from 0.4.6
   under Windows), and left out as before where it did not (older
   servers, Linux) or while a server starts or stops; the 64 GB row of
   the PC check (above) follows the same rule. An answer
   against loading unticks *Load the model now*, once. On a PC with
   64 GB the setup saves the settings for 64 GB as soon as the server is
   installed and has said which options it takes
   (`ServerMemory::sixtyFourGb()`): only those it takes (an older server's
   missing options are named on this step), and never over memory
   settings of the user's own (anything other than the defaults or the
   recipe, the App's earlier recipe counting as the recipe); a line under
   the card says which, with older servers' CUDA graphs caveat and, on
   Windows, the pagefile advised.

**A stop.** `ServerProcess` asks the server for its clean stop first,
as its stop scripts do: on Windows it sets the event
`Local\nibbler-stop-<pid>` the newer servers wait on (Qwen's of
2026-12-24, the Mistral one of 2026-12-25), on Linux it sends SIGTERM;
the server ends its requests and, with `kvDiskDir`, writes the
conversations it keeps. It is killed where it has no such event (older
servers) or has not ended within 30 s (`ServerProcess::kCleanStopSeconds`); the
wait runs on the object's worker thread, never the window's. A closing
application stops no server, so it waits for none.

**A start that fails.** The tray flyout says "Something went wrong" and
Details over its graph, and the tray icon carries a red square (see "The
tray"); Home's info bar begins with the server's own
reason, taken from the end of its log (`serverStartReason()` in
`src/server/ServerProcess.*`: its last `nibbler: ... did not start:
<why>` line), then what was seen and the log's last lines; an
out-of-memory start also says where the conversation cache is made
smaller. A server without the dry run that sizes its own cache would,
on a large share, take 64 conversation snapshots without asking whether
the GPU can map them, and fail: the application starts it with a cache
of a set size there (`--kv-gib`, `ServerMemory::legacyCacheGib()`), which
keeps them to 32, says so in its log, and leaves `settings.json` as it
is.

**The tray.** Nibbler lives in the notification area. A click on its icon
shows a flyout over the taskbar, framed as Windows' Quick Settings: how
many tokens a second the server writes and reads, each a large figure
over a graph of the last minute, and a footer on a darker ground with a
play/stop glyph that loads and unloads the model (a progress bar along
the footer's edge while it does), the model's state, the server's
address, and a gear that opens the window on Home (the settings' sections
are in its navigation). A click on the graph (the pointing hand over it)
switches it to the Model view's grid of the experts -- the heat cells
alone, in the same place, the figures as they were -- and back on the
next; the choice is kept (`Settings/UiInterface/flyoutGraph`). The grid
follows the page's column order and asks for the routes only while the
flyout is up with the grid on show; a server without the route leaves it
empty, with nothing said. At 150 % its 540 device pixels across have no
room for 256 columns with gaps (766), so its columns are packed; its rows
keep the page's two-pixel gaps. When something is wrong -- the server
failed ("Something went wrong"), a switch could not start the other
server ("Could not switch"), files are missing ("Something is missing")
-- an info bar lies over the graph, whichever it shows, in its place:
the padding in from the sides, from the graph's top to the chart's gap
above the footer's line (340 x 109 at 100 %), the severity's mark, the
title alone and its button (Details, or Repair) in the middle, the
figures and the footer as they were. The flyout keeps its size, the
graph takes no click and the grid asks for no routes while it shows
(`SpeedChart::setPlotCover()`, `InfoBar::setCentered()`). The button
brings the window up on Home, wherever it was left, whose info bar says
it in full: the server's reason and its log's last lines. Until the
setup is through, its own info bar stands in the chart's place instead.
A double click (or Enter on the icon, from the keyboard) brings the
window up, with the same and the server's version, address and folder.
The icon carries one mark at its bottom right, cut clear of the grid by
a ring of nothing: an orange dot (`#f7630c`, the taskbar's colour for
something asking to be seen) while an update of the application or the
server is out, where the check at the start is on; a red square
(`#e81123`, 3:1 on a dark and a light taskbar alike), its corners
rounded, while the server has failed, which wins over the dot. The
square goes with the failure: the next start (Try again, the flyout's
play glyph, Load) takes it away (`NibblerApp::refreshAttention()`,
`TrayIcon::setError()`; both marks drawn by `src/platform/IconBadge.h`,
the same on Linux's StatusNotifierItem). The tooltip stays the
application's name.
Closing the window puts it back in the tray; the icon's right-click menu
has Open and Quit. Quitting leaves the server running, whether Nibbler
started it or found it: the next start takes it on again, and Unload ends
it. Starting Nibbler again brings the running one's
window up. Where the taskbar takes no icon, as when Explorer is not
running, it starts as its window and closing it quits; should the icon be
lost later, the window comes up the same way.

**Settings.** The settings' sections in the window's navigation (one
form, `src/app/SettingsPage.*`) hold every setting the server takes, in
Windows 11 Settings' cards: *Network* (port, the local network or this PC
only, the API key with an eye that shows it, allowed host names, trusted
web pages), *Model and memory* (under the heading Configuration: context
length on a slider of steps, 4K, 8K, 16K, 32K, 64K, 128K, 192K, 256K, 512K
and 1M tokens, the value beside it (a number in `settings.json` off the
steps, such as 128000, shows as itself with the thumb on the nearest step,
and stays as it is until the slider is moved), requests at once, the
conversation cache, automatic or in GiB, the cache on demand (GPU
memory taken as conversations need it rather than all at the start;
off), the resume points (snapshots;
empty is the server's own choice), the lookup tables in the GPU share
(experimental, for 64 GB machines), the n-gram table on the SSD (for
64 GB machines; off for a server that does not list `--ngram-ssd` in its
`--help`) with its page cache in MiB, a row shown only while that is on,
the bits that table is kept in (a drop-down of 8, 5 and 4; greyed while
the table is on the SSD), and *Settings for 64 GB machines*
with an Apply button that fills in the server's docs/memory.md recipe --
the tables in the GPU share, 81,920 tokens of context, one request at
once, the 8-bit cache of 1 GiB, prompt chunks of 4,096 tokens, 8 resume
points, pictures with a 32 MiB cache (pictures off, the leaner choice,
counts as the recipe too) -- for Save to keep (off
for a server without `--tables-gpu` and `--snapshots`); under Performance: the 8-bit prompt
path, on unless `settings.json` says `"off"` (on leaves the key out, the
server's own default; a file's `"on"` shows on and stays until the switch
is touched), larger prompt chunks, the 8-bit conversation
cache, 8-bit reading for short prompts, agents' long prompts read in
slices, conversations kept across restarts (off, and in no preset: the
files hold what users wrote; the folder, named under the switch, is
`%LOCALAPPDATA%\Nibbler\kv-disk`, on Linux
`~/.local/share/nibbler/kv-disk`) with the disk space they may take,
a row shown only while that is on, and Ultra mode (off; it changes the written text a little, so no
preset turns it on), whose row opens and closes the rows of its parts
(closed at first; its switch works either way), a switch for each, on, and
greyed while Ultra mode is off: lossy acceptance for greedy
requests, for sampled requests, and the 16-bit linear-attention state (a
part off writes `"ultraAccept": "0"`, `"ultraAcceptSampled": "0"` or
`"gdn16": false`; the parts are `kUltraParts` in `ServerLayout.h`, so a
new one is an entry there and a switch on the page); all are switched off
for a server whose `--help` does not name their option (`--ultra`,
`--ultra-accept`, `--ultra-accept-sampled`, `--no-gdn16`), and Ultra
mode's row stays closed for one without `--ultra`),
*Pictures* (on or off,
pictures from web links, the largest picture, the picture cache), *Thinking* (the thinking loop,
the answer room) and *Compatibility* (the model's name in the API). Each field is
checked as it is typed against the server's own ranges and says what is
wrong under it; Save waits until nothing is, and writes `settings.json`.
Every row's control sits at its right edge; "Reset to defaults" in the
footer puts every field back to its default (there is no reset per row),
"Discard changes" goes back to what is saved; what was typed and not
saved stays when another page is shown and the settings page comes
back. A server that is up goes on with
the settings it was started with: the page says so and offers "Restart
now", the info bar's only button. The bar shows only when there is
something to say -- a save that failed, a restart needed or under way, a
save with no server running, the server not yet asked what it takes --
and not with the model loaded on what is saved; the Mistral server's
page keeps the same rule (its folders change through Home's setup).
Settings the installed server does not take are switched off and say so
(see "Where Nibbler keeps its data").

**What the settings take of the memory.** Above the cards, the *Memory*
card (`src/app/MemoryPreview.*`, `MemoryBar.*`): the installed server's
dry run (`nibbler --plan`, servers from 0.4.3) for the settings, as two
bars -- the GPU's memory (the model, the conversation cache, the
engine's working memory, pictures and videos, and what other programs
hold) out of the GPU's share, and the pinned memory (the model's tables,
the resume points, evicted conversations, buffers) out of the part of
Windows' memory the GPU can map; on unified memory (the DGX Spark, where
the plan says `unified`) one bar of the whole memory -- with the
verdict (or the server's own sentence on why not), the free rest and the
resume points. A change in the form asks the dry run again on a thread
of its own 120 ms later (the wait is not begun anew by each change, so
a slider being dragged is followed while it is held), one plan at a
time (about half a second each): a plan that runs is let finish and
shown, the latest change waits for it, replacing one that waited, and
is always run last; plans had are kept for a minute. The bars show the
memory after Save, a mark on each where it is now, and the card's
header the difference ("After Save: −1.3 GB GPU, +8.0 GB RAM"). The
bars are the one place the memory is shown: the rows carry no lines of
their own. Once the card's bars have scrolled above the rows (or the
card is closed), smaller copies of them stand under the page's heading
with that difference, so a setting far down the page shows what it does
as it changes (`ScrollArea::scrolled`). The finer parts newer servers
name (`deviceTables`, `engineKvPool`) are used in the bars where there;
so are the CUDA graphs and the driver's headroom (`deviceGraphs`,
`deviceHeadroom`, servers after 0.4.6), which are not in the plan's
`device` but which the share must also have free: parts of the GPU's bar
and of its sum, and with the model loaded the verdict counts them with
1 GiB for the display (2.5 GiB for all three where a plan does not name
them). With the n-gram table on the SSD (`--ngram-ssd`, servers after
0.4.8) the tables shrink by its 19.07 GiB as the plan says, and its page
cache (`hostNgramCache`) is plain RAM, not pinned: no part of the pinned
bar (the part the GPU can map), but said after the verdict's line ("The
n-gram table's page cache takes 1.0 GB of Windows memory besides, not
pinned.") and counted in the RAM of the header's difference; on unified
memory a part of the one bar.
With that table in 5 or 4 bits (`--ngram-bits`) the tables shrink by
6.56 or 8.34 GiB, in the pinned bar or, with the tables in the share, in the GPU's.
Every dry run the application asks is given the port of the server
(`--port`, the one a running server was started with): servers from
0.4.6 count a server running on that port as stopped and say so
(`system.runningServer`, `counted`), and the card then shows the plan as
it is, with the line "The running server's memory is counted as free."
Where the server does not say so (older servers; Linux, where it finds
the server but cannot count its memory), while the model is loaded the
dry run counts the running
server as another program: the page passes the automatic cache's size
(and, where the server takes `--snapshots`, the resume points') of a
plan made with nothing loaded, or estimates them by the server's rule
(the one of servers after 0.4.6, which take `--prompt-slice-ms`: 8 resume
points a request at once, 64 at least, half again with snapshots along
long reads, 128 at most, with a cache over 4 GiB of its own or set,
stepping down by 16 to 32 where the pinned room is short; older servers:
64 with a cache of their own over 4 GiB, else 32),
compares the needs with the whole share rather than what is free, and
says "With the model loaded" instead of the dry run's verdict. The page
learns which it is from the plans themselves, for each process on the
port: the first plan with the model loaded carries these stand-ins
(`MemoryPreview::Request::extra`, part of what a plan is kept by); one
that says the running server was counted is asked again without them,
and a later one from another process that is not counted brings them
back. A server
without the dry run leaves the card saying it needs 0.4.3 or newer.

**Home.** No banner at the top: an info bar when something needs doing
(the server failed, something is missing, a server update is out, with
its button: Try again, Repair, Update), then the cards. The Server card's
header carries the server's state after its title ("Running · Serving on
127.0.0.1:8085", cut short where the window is narrow) and *Load the
model* / *Unload the model* at the right; while the model loads, the
header fills from the left as far as the load has come, as the
benchmark's rows do (`CardBuilder::header()` with trailing widgets,
`CardPart::setProgress()`). Under it: the server's version (with *Check
for updates*), address (*Open dashboard*), the conversation cache's
counters while the server runs and reports them (servers after 0.4.6,
`engine.cache` in `/metrics`, read by `ServerMonitor` as `CacheCounts`:
"312 of 400 requests resumed (78 %) · 1,234,567 prompt tokens reused ·
3 conversations evicted · 20 of 128 resume points in use"; the row is
left out for older servers and while stopped) and folder. Last, the Setup
card: *Load the model whenever Nibbler starts*, and *Run the setup again*
to repair, update or move the installation.

**The pages.** The navigation's items, top to bottom: Home, Model (the
server's settings, one page: the cards Memory, Configuration, Thinking,
Pictures, Compatibility and Performance; the network's are on Home),
Benchmark, and Model view (Live view).

**Model view** (`src/app/ModelViewPage.*`). Which of the model's routed
experts each token goes through, live: a heat grid of its 40 MoE layers
(layer 0 at the top) by 256 experts (`src/widgets/ExpertGrid.*`). The
latest token's 8 experts a layer light up in the writing blue and fade
over about a second (by `exp(-t / 0.3 s)`, so alike at any frame rate);
at the right of each row a bar, the share of the layer's experts the last
32 tokens used; over a cell, how many of the last 256 tokens used it.
Above the grid the speed, from the server's token count over the last
second, and where several requests run at once a selector (All, Slot 0,
...); under it the last 60 tokens as a running line, the newest in the
accent. Over the grid, dimmed under them, the tokens' paths (*Paths*
above it switches them off): each token's line through its rank-0
expert, the one the router weighted highest, from layer 0 to 39, its other
7 experts a layer as dots -- the newest token's in the accent on a dark
casing, the 8 before it fading with their age (an age that glides as
tokens come, frame-rate independent), and all of them after the last
token. The page says what the line is not: a layer's 8 experts all work
on the token and their outputs are summed, so it shows the router's
choices in turn, not a wire. A token pointed at in the line under the
grid shows its path in the warm accent, thicker, with its text by the
start; a click pins it (another click, or Esc, lets it go), and its
experts are copied, so the pinned path stays after the token has left
the line. The paths are drawn segment by segment: a thick polyline's
mitred joins break up at the few-degree angles of a path's zigzag. With
a slot chosen only that slot's tokens make the trail. With nothing being
written the grid fades under "Waiting for tokens".

The columns are not the experts' numbers, which mean nothing from one
layer to the next, but an order learned per layer
(`src/server/ExpertOrder.*`): each token adds, for every two layers in a
row, a weight to each pair of its experts -- 1 for the two rank-0 ones,
a tenth over (1 + rank)(1 + rank) for the others -- into a decayed count
(half-life 100,000 tokens); every 2 s while tokens come the layout is
done again by the layered-graph barycentre method (each layer's experts
at the mean column of their strongest predecessors, then of their
successors, ranked into columns), freely for the first 2,000 tokens and
after that a single sweep held to the order shown, and taken only where
it lays the last 512 tokens' paths out at least 5 % straighter, so the
columns settle rather than reshuffle; moved columns glide over 0.5 s.
Measured on 7,700 tokens the server wrote, the next tokens' paths step
29 columns a layer against 87 by number. *Sorted* / *By number* above the
grid switch between the two (the axis says "Experts (sorted by
routing)" or shows the numbers), *Reset order* forgets what was learned;
the tooltip names the real expert either way. The order and the
strongest transitions are kept in `expert-order.bin` in the data folder
(about 0.5 MB, versioned and checksummed, ignored where it does not fit
the model), written at most every 30 s while learning and when the page
is left or closed. The most expensive part of a layout, taking each
row's strongest transitions (10 ms for all, release build), is spread
over the answers, a pair of layers each; the layout itself takes 1 ms. The page asks the server's `GET /api/routes?since=<seq>`
(`src/server/RoutesMonitor.*`, read by `src/server/ExpertRoutes.*`) on a
thread of its own about twenty times a second, only while it is on show
in a window that is neither minimised nor put away, and stops as it is
left; the tokens of each answer are played out over the frames, not all
at once. A server without the route (404) is asked every five seconds,
and the page says to update it. The poller and the order are one
`RoutesFeed` (`src/app/RoutesFeed.*`), which the application shares
between the page and the flyout's grid: one poller while either wants
the routes, one order, one writer of `expert-order.bin`; each grid
glides the columns by the clock (`ExpertOrder::advanceTo()`), so two at
once glide no faster.

**The App card and the application's own update.** Home starts with
the App card, above the Server card: the version, with the processor and
the day and commit it was built from (`src/app/BuildInfo.h`; CMake writes
`BuildInfo.cpp` from `cmake/BuildInfo.cpp.in` each time it configures,
asking git for the commit, a `+` after it where the tree had changes not
committed), *Release notes* (the latest release's page), the update's
row, *Check for updates when Nibbler starts* (on by default), where the
program is, where its settings and logs are (`%APPDATA%\Nibbler`), its
code on GitHub, and the licence and third-party notices where the
installer put them beside the program (opened in Notepad).

The update (`src/app/AppUpdater.*`) asks GitHub for the application's
latest release (`api.github.com/repos/HelgeMagnusKeck/Nibbler-App/releases/latest`):
at the start, quietly, where the setting is on, and on *Check for
updates*. Only a tag strictly newer than `project(Nibbler VERSION ...)`,
compared part by part as numbers (three parts or four, a leading `v`
dropped), offers *Update*. That downloads the release's asset
`Nibbler-*-arm64.exe` (the x64 build's `-x64.exe`, each its own
architecture's and no other) into `%TEMP%\nibbler-update` (emptied first), with
the progress on the row and *Cancel*; checks it against the asset's size
and its SHA-256 (GitHub's `digest`, else the release's `SHA256SUMS`;
with neither nothing is downloaded, and nothing unverified is run); holds
it open against writes and hashes it once more through that handle, so
what was checked is what runs; and starts it, not elevated, with
`/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /CLOSEAPPLICATIONS
/NORESTARTAPPLICATIONS /RESTARTAPP=1 /LOG="%TEMP%\nibbler-update\setup.log"`.

The restart, step by step:

1. The installer (`PrivilegesRequired=admin`) asks Windows for an
   administrator itself. Started without elevation, it knows the user
   who clicked Update, which `runasoriginaluser` below rests on.
2. Its Restart Manager closes the programs that hold a file it installs
   (`CloseApplications=yes`): `Nibbler.exe`, which takes the request as
   Quit -- and Quit leaves the server running. The server runs from
   `%LOCALAPPDATA%\Nibbler\bin`, holds none of the installed files (its
   own folder and working directory; of the application's handles it
   inherits only its log and its input; out of the application's job where
   Windows lets it go), and is not touched: a model loaded stays loaded
   through the update.
3. Once the files are in place, `setup.iss`'s `[Run]` entry for
   `/RESTARTAPP=1` (a `[Code]` check reads the parameter) starts
   `Nibbler.exe --updated` as the original user, not as the administrator.
   `--updated` brings the new version's window up on Home; it takes on the
   running server as any start does.

Where the installer ends while the application still runs -- Windows'
prompt declined (Inno Setup's exit code 1, or `ERROR_CANCELLED` from the
shell where it asked first), cancelled (2, 5) or failed -- the row says so
("The update was cancelled; Nibbler was not changed.", or the code and the
log's path) and *Update* can be tried again.

The server installs the same way, and into the same layout, as its own
installer (`install.ps1`) does, so either can update or repair what the
other installed.

An installer or `taskkill` (without `/F`) asking Nibbler to close ends
it, saved as for Quit, and so does signing out.

The window is frameless and draws its own Windows 11 title bar, with
minimise, maximise and close, and at its left the navigation's
hamburger, as Windows 11's own apps put it there: a caption button that
opens and closes the pane and keeps its clicks, while the rest of the
bar still drags the window. The hamburger and the navigation's icons are
20 px, a step above WinUI's 16, and the hamburger stands over the items'
icons. The bar has no title and no icon (the taskbar and Alt+Tab show
both); while the setup is on show there is no navigation and no
hamburger either. Windows rounds its corners (DWM), it
has resize edges, and it remembers its position and size.

Windows 11 puts a new tray icon among the hidden ones, under the arrow
beside the clock; drag it onto the taskbar, or turn it on in Settings >
Personalization > Taskbar > Other system tray icons, to keep it in view.
The first start says so in a notification, once; clicking it opens the
window.

It looks native: Windows 11's title bar, colours and Segoe UI Variable.
There are two themes, Dark (the default) and Light. The main window
shows Mica behind its pages by default, as Settings does, and the tray
flyout acrylic, as Quick Settings (Windows 11 22H2 and later; the
window's own colour before). The charts -- the
flyout's speeds, the benchmark's -- draw writing and reading in
Nibbler's own colours, the ones the README and the server's dashboard
use: writing blue (`#338ced` on Dark, `#257de0` on Light), reading
orange (`#e76624`, `#f47230`); buttons, switches, focus and the rest
keep the Windows accent (`Theme::chartWriting`, `Theme::chartReading`).
All colours meet WCAG 2.2 AA contrast but one: Light's reading orange is
2.6:1 to 2.8:1 on the grounds it is drawn on, under the 3:1 a graph
asks for, and is kept as Nibbler's colour; the figures beside each line
carry its value as text.

## Two servers: Qwen and Mistral 5 Nano

The app runs one of two servers: the Qwen server, installed and updated
as above, or the Mistral 5 Nano server. Both may be set up; one runs at a
time (each takes nearly all of the GPU's share), and the two are told
apart by their ports: the Mistral server's (8086 by default) must differ
from the Qwen server's. The one that runs is the *active model*
(`Settings/Server/kind`): it starts with the app and on Load. The code is
kept apart from the Qwen path so it can be taken out again:
`src/server/MistralServer.*` (`ServerKind`, `MistralSettings` and its
checks, `MistralCommand`, `MistralCheck`, `MistralRelease`,
`MistralModel`), `src/app/MistralSetupCards.*`,
`src/app/MistralSettingsPage.*`, and in `ServerController` the "which
server", "Mistral 5 Nano server" and "package and model" parts.

- *The setup: one wizard for both.* `SetupPage` runs the same five steps
  whichever models are ticked: *Choose models*, *This PC*, *Server(s)*,
  *Model(s)*, *Done* (the indicator says "Servers" and "Models" with both
  ticked). Each step shows a card per ticked model, under the model's name
  where both are ticked: the Qwen server's install location and status,
  the Mistral server's card (`MistralSetupCards::buildServerCard`), the
  Qwen model's choice, the Mistral model's card (`buildModelCard`). A
  part already there shows as done (a green check, its folder and
  Change) and needs nothing. Beside a disabled Next one line says what it
  waits for (`SetupPage::waitingText()`).
  - *Choose models:* a card per model (Qwen4-35B-A3B, Mistral 5 Nano) with
    a check box and a line; a click anywhere on the card ticks it. One
    already set up is ticked and marked "Installed" (Qwen: its model in
    place; Mistral: its folders kept, the model complete). Next waits for
    at least one. The first start ticks Qwen; Home's *Run the setup again*
    ticks what is installed (`restart()`); Home's "Add" opens it with
    Mistral ticked beside an installed Qwen
    (`NibblerApp::showSetup(qwen, mistral, cascade)`). The Qwen server's steps work
    on the Qwen installation, so Next switches the active model to Qwen
    where it is ticked (Cancel puts the one from before back).
  - *This PC:* as above; with Mistral ticked, a note that it needs a 64 GB
    GPU share and about 63 GB of disk.
  - *Server(s):* the Mistral card offers "Download and install the latest
    release" (with its version, size and folder) or "Use a server folder I
    already have"; with no public release the folder is the choice taken
    and the first says why. Next waits until every ticked server is there.
  - *Model(s):* each model's own choice: download (the default: Qwen into
    its installation or a folder of the user's, Mistral into
    `<mistralRoot>/models/mistral-5-nano` or a folder the user picks) or
    files the user has. Under Mistral's choice, the tick *4-bit trunk*
    (off to begin with): ticked, the trunk's side file is downloaded too
    (below), also when the model's files are a folder the user has. One
    job runs at a time: a second download asked for meanwhile is queued,
    says so, and starts by itself once the first ends (both ways round;
    the side file after the model's files). Next keeps the Mistral folders
    (`MistralSetupCards::keepFolders`, which refuses a port that clashes
    with the Qwen server's, and with the tick turns `trunk4` on with
    `trunk4File` the downloaded file), marks the setup done and emits
    `progressKept`: from here a Cancel or a closed window keeps what is
    through.
  - *Done:* with both there, *Active model* (two radio buttons, Qwen to
    begin with): the one Finish makes active and, with "Load ... now"
    ticked, loads. The memory card is the Qwen server's `--plan`; for
    Mistral 5 Nano it says what it takes (55 to 61 GB of the share), since
    its server has no dry run.
  - *Cancel* (once a setup was done before, or the Models step is
    through): keeps whatever is complete, drops a queued download, puts
    the active model from before back and opens Home.
- *Mistral's server.* Its latest release from GitHub
  (`MistralRelease::kLatestUrl`, a placeholder repository
  `HelgeMagnusKeck/Nibbler-Mistral` until one is public), the asset
  `Nibbler-Mistral-<version>-win-arm64.zip`, checked against the asset's
  digest or else the release's `SHA256SUMS`, installed by
  `ServerPackageInstaller` as the Qwen server's package is (the same
  layout) into the app's own folder for it, `Nibbler-Mistral` beside the
  Qwen server's installation folder (`ServerController::mistralRoot()`).
  No public release yet: GitHub answers 404, the card says "No public
  Mistral 5 Nano server release yet: use a server folder you already
  have" and takes the second way, a server folder the user has (its `nibbler.exe`, or the one
  in its `bin`; probed with `--help` on a thread: the first line names
  Mistral 5 Nano, and a build without the engine is refused). Home's
  update check does not cover the Mistral server yet.
- *Mistral's model.* Downloaded from Hugging Face
  (`MistralModel`: `mistralai/NemoChonk-Nano-95B-A7B-Preview` at a fixed
  commit, public, not gated; params.json, tekken.json, the index and the
  four consolidated shards, 63.3 GB, each with its size and SHA-256 --
  the Hub's LFS hashes, and for params.json and the index their own) by
  `ModelInstaller`, as the Qwen model is: resumed `.part` files, every
  file hashed, a cache in `<mistralRoot>/models/.verified.json`. It goes
  to `<mistralRoot>/models/mistral-5-nano`, or to a folder the user picks
  (a folder `mistralai-NemoChonk-Nano-95B-A7B-Preview` in it, or the
  folder itself where it holds the files already); a file there of
  another version is left as it is, and the download button turns into
  *Replace it*. Or a folder of files the user has (`params.json`,
  `tekken.json` and the shards its index names), used where it is, never
  copied. The step links the licence.
  There is no memory check: the Mistral server's `--plan` answers
  ok:false, and the Done step says so.
- *Mistral's 4-bit side file.* The calibrated values of the 4-bit trunk
  (`--trunk4-file`): `MistralModel::trunk4Manifest()`, one file
  (`HelgeKeck/Mistral-5-Nano-95B-A7B-Nibbler`, `trunk-nvfp4.safetensors`
  at a fixed commit, 1,870,458,664 bytes, with its SHA-256), a manifest
  of its own downloaded by `ModelInstaller`
  (`ServerController::installMistralTrunk4()`) into
  `<mistralRoot>/models/trunk4/` -- never into a model folder of the
  user's -- sharing `<mistralRoot>/models/.verified.json` with the model
  (each job leaves the other's entries in the cache: `leftOut`). Two ways
  in: the setup's tick (above), and the *Download* button beside the
  settings page's "4-bit side file" field (clickable with the 4-bit trunk
  on): *Resume* over a `.part`, *Check* where the file is there but not
  in the cache, *Cancel* with a bar while it runs; once in, it fills the
  field, which Save keeps as any field. *Use downloaded* where the file is
  there and the field names another (it only fills the field); disabled
  *Downloaded* where the field names the side file -- the App's, or any
  file of its size whose SHA-256 matches (`checkMistralTrunk4File()`
  hashes it on a thread, *Checking* meanwhile, the answer kept per path,
  size and time). A file with the wrong hash is deleted and the reason
  shown under the row (and beside the setup's tick, which goes off).
- *Start.* The Mistral server has no settings.json: its options are kept
  in Nibbler's settings as JSON of the values that differ from the
  defaults, which are its start script's -Best set but for the 4-bit
  trunk (a little less exact, so the user's to turn on). `ServerProcess` starts
  it as a given program (`ServerProgram`: exe, arguments, log, a 600 s
  start timeout); options its `--help` does not list are left out. Its log
  goes to the app's `logs\mistral-<port>.log`. It takes of the context
  asked for what fits the GPU's memory (unless *Exact context*): where the
  plan of the settings page's form gives a request less
  (`MemoryPlan::contextTokens`), the Context length row says how much,
  "With these settings: 217,088 tokens per request". With the shared
  attention cache (`kvPool`, `--kv-pool`) the plan names one pool for
  all requests (`kvPool`, `kvTokens`), and with more than one at once the
  row says "With these settings: N tokens shared by the requests, up to M
  for one." Among its options of 2026-12-24, each left out by a server
  whose `--help` does not name it: `kvPool`; `expertsHostGib`
  (`--experts-host-gib`, 0 to 1024 GiB of the least used experts read
  from RAM, only with sparse experts; its row's memory line is the plan's
  `pinnedExperts`); and `copyCorpusMib` (`--copy-corpus`, 0 to 4096 MiB,
  only with copy drafts; off by default, as the Qwen server's: a
  request's speed can tell one user of another's text). And of 2026-12-25,
  off by default and only with the conversation cache: `kvDiskDir`
  (`--kv-disk-dir`), the folder a clean stop writes the cached
  conversations to; the page's switch takes `kv-disk-mistral` under the
  default root (`ServerLayout::defaultMistralKvDiskDir()`), or the folder
  the settings already name; and `kvDiskGib` (`--kv-disk-gib`, 1 to 1024,
  empty the server's 8), the most it holds. And of 2026-12-26, four
  switches, parts of Ultra mode: `router8` (`--router8`, the expert
  routers in 8 bits too, only with the 8-bit trunk), `promptGdpc`
  (`--prompt-gdpc`, prompts over 512 tokens read in blocks of 16),
  `promptDsa8` (`--prompt-dsa8`, 8-bit attention while reading, only with
  FP8 caches) and `mtpSample` (`--mtp-sample`, the drafts of requests with
  a temperature above 0 drawn from the draft head's distribution, only
  with MTP drafts). The first three change the text slightly, with no
  measurable loss; with the last a seed gives another text, distributed as
  without it.
- *Ultra mode* (`ultra`, off by default) is the last row of the page's
  Performance card, as Ultra mode is of the Qwen server's: a switch of the
  application's own, with no option of the server's behind it. Its row
  opens and closes the rows of its parts (closed at first; its switch works
  either way), a switch for each, on by default and greyed while it is off:
  those four, `mtpAuto` (`--mtp-auto`) and `kvPool` (`--kv-pool`), the
  parts listed in `kMistralUltraParts` (`MistralServer.h`). A part's option is
  passed only with Ultra mode on. Kept are `"ultra":true` and a part that is
  off (`"router8":false`), also while Ultra mode is off. Up to 0.3.15 each
  part was a switch of its own, off by default and kept as `true`: such
  settings, a part on and no `ultra`, are read as Ultra mode on with those
  parts alone, so the server's command line stays as it was. 0.3.16 called
  it Nano mode and kept it as `nano`, which is still read. Unlike the Qwen
  server's Ultra mode, its parts have no measurable loss of quality.
- *Switch.* `ServerController::switchTo()` stops the server that runs and
  starts the other, and makes it the active model from then on (the next
  start goes by it). The tray flyout shows a line with the model that runs
  and a "Switch to ..." link while both are set up; Home's Models card
  has the switch ("Active model") and adds or removes the Mistral server (removing only
  forgets its folders). With the Mistral server active, the settings'
  item (Model) shows `MistralSettingsPage`, and the Model view leaves the
  navigation; models.json and W4 do not apply. Its updates are looked for
  as Qwen's where the application installed it (see the third server's
  *Updates*).
- *Tests.* `tests/fake_nibbler` acts as the Mistral server with
  `FAKE_NIBBLER_HELP=nano` or a file `fake-nano` beside it
  (`nano-pool`, a file saying `pool`: the server of 2026-12-24, with
  `--kv-pool`, `--experts-host-gib` and `--copy-corpus`; `nano-kvdisk`,
  `kvdisk`: the server of 2026-12-25, with `--kv-disk-dir`,
  `--kv-disk-gib` and the clean stop; `nano-router8`, `router8`: the
  server of 2026-12-26, with `--router8`, `--prompt-gdpc`,
  `--prompt-dsa8` and `--mtp-sample`);
  `tests/TwoServers.h` sets up both servers with it.
  `tst_mistralserver`, `tst_mistralpages` and `tst_flyoutview` use it.
  `tst_mistralpages` covers the Choose step (none, Qwen, Mistral, both),
  the steps with both and with Qwen alone, Done's active model, Home's
  "Add", a cancel half way and on Qwen, existing installations, the
  queued second download, the steps' fit in the setup's window, the
  release (found through SHA256SUMS, none, a wrong checksum: a loopback
  GitHub serving a package made with tar) and the model download (a
  loopback Hugging Face with a small
  checkpoint, `ServerController::setMistralManifest`/
  `setMistralModelBaseUrl`; a wrong hash), and the 4-bit side file (the
  same stand-in with a small one, `setMistralTrunk4Manifest`: the tick off
  to begin with, after the model's download, with a folder of model files
  and only the side file fetched, the trunk on after Next; the settings
  page's button through Resume, Cancel, Downloaded, Save and Use
  downloaded; a file of the user's hashed; a wrong hash). Its case `wizardScreenshots`
  renders every step for Qwen, Mistral, both and Home's "Add" to BMP
  files in the folder `NIBBLER_WIZARD_SHOTS` names (skipped without it;
  Windows only). The
  last case of `tst_flyoutview` runs the real Mistral server and is skipped
  unless `NIBBLER_E2E_MISTRAL_SERVER` (its folder) and
  `NIBBLER_E2E_MISTRAL_MODEL` (its checkpoint) are set
  (`NIBBLER_E2E_MISTRAL_ULTRA=1` turns Ultra mode on,
  `NIBBLER_E2E_MISTRAL_TRUNK4`: the calibrated side file, which turns the
  4-bit trunk on). It loads the model: run that program alone, through the
  GPU lock.

### The third server: Nemotron Cascade-3

A third kind of server (`ServerKind::Cascade`), made as the Mistral one
is: `src/server/CascadeServer.*`, `src/app/CascadeSettingsPage.*`
and `src/app/CascadeSetupCards.*`, and in `ServerController` the "Nemotron
Cascade-3 server" and "server's model" parts. The options kept as JSON are read and written by
`src/server/KeptSettings.h`, shared with `MistralSettings`: a key this
version does not know, a newer application's, stays through a save
(`others`); one retired on purpose is dropped (`Reader::retire()`).

- *The setup.* A card beside the other two in every step
  (`CascadeSetupCards`). The server's latest release is downloaded and
  installed as Mistral's is (`CascadeRelease`: a program-only package
  `Nibbler-Cascade-<version>-win-arm64.zip`, on x64 `-win-x64.zip`, of
  `Nibbler-Nemotron-Labs-Cascade-3-30B-A3B`, into `cascadeRoot()`), or a
  folder the user has is used; without a public release the card says so
  and takes the folder. The model is downloaded as Mistral's is, or a folder
  used where it is. The folders are kept at the Models step's Next. "Add"
  on Home's Models card opens the setup with it ticked, and Qwen where
  that is the active model. Two models' cards fit the setup's window; with
  all three the Servers and Models steps scroll (`SetupPage::m_stepArea`).
  Once it is set up, its page changes the folders too. Where the settings
  know no Cascade server but one lies in `cascadeRoot()`
  (`cascadeLeftHere()`: a profile started anew), Home says so and the setup
  takes it, and the model in `cascadeOwnModelFolder()`, instead of
  downloading them. With it alone ticked, *This PC* is checked for what it
  needs (`PcCheck::cascadeLimits()`: 60 GB of memory, a 24 GB share, 24 GB
  of disk, no pinned tables). *Done* says by the server's own plan whether
  the active model fits (`checkOwnMemory()`, `ownMemoryPlan()`; the Mistral
  server's too), or that this server can't say.
- *What is checked.* A server is this one when its `--help` names
  Cascade-3 (the first line of the newer ones does); a model folder has a
  `config.json` of the NemotronH architecture, `tokenizer.json` and every
  shard its index names; a draft model's a `config.json` with
  `dflash_config` and this model's vocabulary, and a `.safetensors` file
  (`CascadeCheck::drafterProblem()`).
- *Its model.* `CascadeModel`:
  `Xylolabs/Nemotron-Labs-Cascade-3-30B-A3B-NVFP4` at a fixed commit,
  public, not gated: config.json, tokenizer.json, the index and five
  shards, 20.95 GB, each with its size and SHA-256. Its own folder is
  `<cascadeRoot>/models/cascade-3`, `cascadeRoot()` being
  `Nibbler-Cascade` beside the Qwen server's installation.
- *Its draft model* (`--drafter-dir`, off by default).
  `CascadeModel::draftManifest()`:
  `latencylabs/Nemotron-Labs-Cascade-3-30B-A3B-DFlash2` at a fixed commit,
  public, not gated: config.json, the licence with its notice and
  model.safetensors, 822,985,322 bytes, each with its size and SHA-256.
  Downloaded (`ServerController::installCascadeDraft()`) into a folder of
  its own, `<cascadeRoot>/models/cascade-3-dflash2`, or a folder of the
  user's used where it is. The same two ways in as the Mistral server's
  4-bit side file, by the same code (`src/app/SideDownload.*`: the button of
  a settings page's row and the tick of a setup's card; in `ServerController`
  `installBeside()`): the *Draft model folder* row's *Download*, which on
  its end fills the folder and turns the draft model on in the form, and
  the tick *Draft model* on the setup's model card (off to begin with; left
  out where the server of the step before does not take one). One already
  in that folder, or beside the model's folder
  (`CascadeCheck::drafterBeside()`), is offered with *Use it*, and the
  setup's tick takes it, instead of a download.
- *Options.* The context (up to 262,144), `--thinking-loop`,
  `--answer-room`, `--alias` and the network's on Home go to every server;
  the rest only to one whose `--help` lists them (`CascadeFlags`): `--slots`,
  `--snapshots`, `--snap-stride`, `--host-cache-gib`,
  `--unknown-calls-as-text`, `--no-kv8`, `--no-copy`, `--copy-wide`,
  `--drafter-dir`, `--prompt-4bit`, `--prompt-chunk` and `--warm-hold`. Version 0.4.12 lists
  the Qwen server's options too and ignores them: it is told by
  `--tables-gpu`, and only what it acts on is taken from its list
  (`CascadeCheck::actedOn()`). A start before the options are known asks the
  program first, on the start's own thread (`ServerProgram::resolve`).
- *Requests at once* (`slots`, 1, 2, 4 or 8, one by default). The row shows
  only where the server lists `--slots`; one that does not answers one
  request at a time, and what the application counts with is then one,
  whatever the settings say (`takeOver()` in `ServerController.cpp`). Each
  request has a conversation cache of its own, so the row's line is what
  those beyond the first take (`MemoryCost::MoreRequests`).
- *Its page.* As the Mistral one's: Folders, Memory, Configuration,
  Performance. A row whose option the server does not take is greyed and
  says so. The Memory card shows the server's `--plan` for the form, "After
  Save" with the marks of now, a line of what each setting takes, less
  context where less fits, the server's advice where it does not fit, and
  on a PC with 64 GB the range of the GPU's share that does
  (`MemoryPreview`, `MemoryView`); a server without `--plan` gets one line
  instead. The plan is asked while the page is on show, with the port of the
  server that runs, whichever it is, which the plan then counts as stopped.
- *Updates.* `updatable()`: the active server's program lies in the
  application's own folder for it; one in a folder of the user's is the
  user's to update. Home's button and bar, and the look at the start and
  after a switch, go by the active server's release (`checkForUpdate()`,
  `updateAvailable()`, `updateVersion()`), the Mistral server's as well. The
  update unloads the model first and loads it again.
- *Port.* 8087 by default, not the server's own 8086, which is the Mistral
  server's here; each of the two refuses the other's and Qwen's.
- *Tests.* `tst_cascadeserver`, and the last cases of `tst_mistralpages`
  (its page's memory, speed options and older server, the setup with it
  alone, its server and model downloaded, its download in its turn, one left
  on the PC, the update from Home, all three models;
  `cascadeScreenshots`, `cascadeLeftHereScreenshot` and
  `cascadeSetupScreenshots` draw them with `NIBBLER_WIZARD_SHOTS`);
  the stand-in acts as it with `FAKE_NIBBLER_HELP=cascade` or a file
  `fake-cascade` beside it: empty, version 0.4.12; `cascade-plan`, a file
  saying `plan`: the server after it, with a plan and its options;
  `cascade-draft`, `draft`: with `--copy-wide`, `--drafter-dir` and
  `--prompt-4bit` as well;
  `cascade-slots`, `slots`: with `--slots` too. The draft model's download
  goes to a loopback Hugging Face with a small one
  (`ServerController::setCascadeDraftManifest`); `cascadeDraftScreenshots`
  draws its row, its tick and the requests at once in both colour schemes.
  The case `theRealServerLoadsAnswersAndUnloads`
  loads the real one, only where `NIBBLER_E2E_CASCADE_SERVER` and
  `NIBBLER_E2E_CASCADE_MODEL` name its folders, and once more with the
  draft model in `NIBBLER_E2E_CASCADE_DRAFT` where that is set: alone,
  through the GPU lock.

### The x64 build

For one kind of PC: a Windows 11 laptop with a GeForce RTX 4070 Laptop GPU
(compute capability 8.9, 8 GB of its own) and a processor with AVX2 and
AVX-VNNI. Only the Nemotron Cascade-3 server has a package for it; there
the GPU holds the experts it has room for and the processor's cores compute
the rest, from pinned system memory. The application is the same source,
with what differs decided in two places:

- `src/core/Machine.h`: the architecture, `Machine::kX64`, and the names
  that go by it: the installer's suffix, the server packages'
  (`Machine::kPackageSuffix`), the one in Home's version line.
- `ServerKinds::kAll` (`src/server/MistralServer.h`): the servers the build
  has. x64: Cascade; the others: all three. `ServerKinds::kSeveral` is
  whether there is a choice, `ServerKinds::has()` whether one is there.

What follows from them on x64:

- *The setup* starts with *This PC* (`SetupPage::kFirstStep`), as there is
  no model to choose, and Home has no Models card. The Qwen and Mistral
  servers' pages, downloads and update checks are never reached: the active
  server is Cascade's whatever the settings kept.
- *This PC* (`PcCheck::laptopLimits()`): Windows on x64, the processor's
  AVX2 and AVX-VNNI (cpuid), the GPU by its compute capability and memory
  (the RTX 4070 Laptop GPU passes, another one of capability 8.9 with 8 GB
  warns, as it was not tried), the CUDA version the driver supports (from
  nvidia-smi's banner) against the package's, 32 GB of system memory, what
  of it is free, the x64 Visual C++ runtime and the disk. Which rows come is
  the limits' (`PcCheckLimits::laptop`), so both sets are tested on either
  Windows.
- *Memory.* The bars are the GPU's own memory and the system memory the GPU
  can map, with the part of the model the processor computes as an entry of
  its own; the note under them says how much of the experts the GPU holds
  (`expertsGpu` of `expertsTotal` in the server's plan). The context is
  64K by default (`CascadeLimits::kCtxDefault`), the server's own default
  there: a longer one takes the GPU's memory from the experts.
- *Settings* that do nothing there have no row: requests at once and 4-bit
  prompt reading. *Wide copy rounds* pass `--copy-wide 256` (128 elsewhere,
  `CascadeLimits::kCopyWideRows`); a server whose `--help` does not list
  the option leaves the row greyed. The draft model has its rows
  on the page, but no tick in the setup: there it helps thinking and slows
  rewrites and edits.
- *Tests.* All suites build and run on x64. A case about another server, or
  about the choice between them, starts with `NIBBLER_NEEDS_ALL_SERVERS()`
  and one about a setting that is not there with `NIBBLER_NEEDS_N1X_OPTIONS()`
  (`tests/BuildServers.h`), and is skipped; so are the suites of the Qwen
  server's installation and page. `laptopScreenshots` in `tst_mistralpages`
  draws Home, the Model page and the setup with `NIBBLER_WIZARD_SHOTS`. The
  suites that open a window need a desktop: over SSH they end with "no
  renderer".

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

- arm64 (aarch64): DGX OS or Ubuntu 24.04. As on Windows, the build runs
  what it builds, so it builds on an arm64 machine (or in WSL 2 on one).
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

## Layout

| Path | What |
| --- | --- |
| `src/main.cpp` | Entry point: single instance, services, application, window |
| `src/app/` | `NibblerApp` (the pieces put together), `ServerController` (the server, its installation and the setup's jobs), `AppUpdater` (the application's own update) and `BuildInfo` (its version, commit and build day), the pages (`SetupPage`, `HomePage`, `SettingsPage` and its `SettingsForm`, `BenchmarkPage`, `ModelViewPage`, built with `CardBuilder` and `PageKit`), `RoutesFeed` (the expert routes' poller and learned order, shared by the Model view and the flyout), the tray flyout (`TrayFlyout`, `FlyoutView`, `FlyoutPlacement`), `DisplayText`, `MainWindow`, `Services`, `WindowGeometry` |
| `src/server/` | The Nibbler server: its folder's layout and settings, its command line and the options it takes (`ServerCommand`), its release and package (`ServerRelease`, `ServerPackageInstaller`), the model's files (`ModelManifest`, `ModelInstaller`, `VerifiedCache`), the PC's check (`PcCheck`) and its memory as the server's start meets it (`ServerMemory`: the share rule, the server's dry run), the running server (`ServerProcess`, `ServerMonitor`, `SpeedMeter`), its expert routes (`ExpertRoutes`, `RoutesMonitor`) and the Model view's learned column order (`ExpertOrder`) |
| `src/net/` | `HttpClient`: requests and resumable downloads through WinHTTP; `GitHubRelease`: GitHub's latest release, its files, SHA256SUMS and versions compared; `VerifiedDownload`: a download checked against its release's size and SHA-256 (the server's package and the application's installer) |
| `src/ui/` | The widget toolkit on ImGui: `Application`, `Window` (the main window and popups), `Widget`, `Layout`, `Painter`, fonts |
| `src/widgets/` | WinUI 3's controls: `Label`, `PushButton`, `CheckBox`, `RadioButton`, `ProgressBar`, `ProgressRing`, `InfoBar`, `Card`, `StatTile`, `Readout`, `Sparkline`, `StatusGlyph`, `StepIndicator`, `Separator`, `NavigationView`, `SpeedChart` (the flyout's two speeds) and `XyChart` (the benchmark's), `ConsoleView`, `ExpertGrid` (the Model view's grid and token line), `TextField` (ImGui's text input in a WinUI text box), `ToggleSwitch`, `Slider` (of fixed steps), `ScrollArea`; `WindowTitleBar`, window backdrop, corners and resizing |
| `src/platform/` | The Direct3D 11 renderer and the Windows window layer: frameless window, DWM, display scale, the executable's icon, the tray icon, the folder and file pickers, opening a page or a folder; beside them their Linux pairs (`*Linux.cpp`, `GlRenderer`): the OpenGL renderer, the frameless X11 window (moved and resized through the window manager, EWMH), the icon drawn in code, the tray icon as a StatusNotifierItem over D-Bus, the portal's folder picker, `xdg-open` |
| `src/theme/` | The Dark and Light themes (`Theme.cpp`), title bar metrics (`PlatformStyle`), typography, backdrop |
| `src/icons/` | `IconEngine`: icons rasterised, cached and drawn tinted; the application icon |
| `src/core/` | Signals, objects, timers, background tasks, logging, settings (SQLite), paths, SHA-256 |
| `resources/assets/` | Embedded in the binary: the icons |
| `third_party/` | Vendored: ImGui (docking), GLFW, FreeType, SQLite, nanosvg, nlohmann/json; their licenses in `THIRD-PARTY-NOTICES.md` (update it when one of them is updated) |
| `packaging/windows/` | The application icon, the resource script and the manifest |
| `cmake/` | The source list (`NibblerSources.cmake`), the resource embedding, and `BuildInfo.cpp.in` (the commit and build day) |
| `tools/` | `build.cmd`, and `build.sh` for Linux; `make-icons.py`, which draws the application icon; `embed/`, the build's resource embedder |
| `publish/Windows/` | The release build and the installer |
| `publish/Linux/` | The Linux archive (`package.sh`), its `install.sh`, `uninstall.sh` and desktop entry |
| `tests/` | Unit tests, one executable per `tst_*.cpp`, on `tests/NibblerTest.h` |

## The benchmark's groups

Each model has its own results on the page while the application runs: a
switch of the active model shows that one's (`BenchmarkPage::showKind()`).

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
earlier coding averages stay comparable.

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
one set, or for the application's own server, once it runs, the smaller
of that and the one it reports (`GET /props`,
`default_generation_settings.n_ctx`, asked once a start), since the
Mistral server takes only what fits. A run reads the same from `/props`
and does not send a picked test that does not fit: its row says
"Skipped" and why, and it is in no average.

A new group goes in the enum, the tests in `makeTests()` in the order the
cards should show, and in the page's switches on the group.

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
release the x64 build and its tests too, on an x64 PC.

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
| `publish/Linux/package.sh` | `Nibbler-<version>-linux-arm64.tar.gz`, beside the release build in `~/nibbler-app-build/<work tree folder>/package/` | `./install.sh` from the unpacked archive |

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
The Linux archive goes into the same release as the Windows installer.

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

- `settings.db`, the settings: the window's geometry
  (`Settings/UiInterface/windowX`, `windowY`, `windowWidth`,
  `windowHeight`, `windowState`), whether the tray notice was shown
  (`trayNoticeShown`), the theme (`Settings/Personalization/windowStyle`:
  0 Dark, 1 Light), the background effect
  (`Settings/Personalization/windowBackdrop`: 0 none, 1 Mica, the
  default, 2 acrylic) and the tint over acrylic (`tintOpacity`, percent),
  and the server's:
  `Settings/Server/installFolder` (empty for the default),
  `setupDone`, `startOnLaunch`, `loadMilliseconds` (what the last
  load took, for the next one's progress bar), and `serverOptions` and
  `serverOptionsOf`: the options the installed `nibbler.exe` takes, and
  which program said so (its version, size and time);
  `Settings/Server/kind` (`qwen`, the default, `mistral` or `cascade`: the
  server the app runs) and the Mistral 5 Nano server's
  `Settings/Mistral/serverFolder`, `modelFolder`, `options` (its start
  options as JSON, only those that differ from the defaults),
  `serverOptions` and `serverOptionsOf` (its version and options, and
  which program said so) and `loadMilliseconds`, and the same six under
  `Settings/Cascade/` for the Nemotron Cascade-3 server; and
  `Settings/UiInterface/checkUpdatesOnStart` (1 by default: whether the
  application asks GitHub for a newer version of itself when it starts),
  `Settings/UiInterface/flyoutGraph` (the tray flyout's graph: 0 the
  speeds, the default; 1 the experts' grid);
- `expert-order.bin`, the Model view's learned column order and the
  strongest transitions behind it (see Model view);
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

`models.json` names the checkpoint in `"checkpoints"` (from the server's
0.3.1 package; its files in `models\qwen4-nvfp4\`): NVIDIA's, the one
Nibbler supports. The files of a choice are every entry of `"files"`
outside the choice's folder, then the choice's own
(`ModelManifest::filesFor()`). Older packages, from 0.3.1 on, offer a
second checkpoint as well (the same tensors in other files), which is no longer
supported: the app keeps only the manifest's default
(`ModelManifest::defaultCheckpointOnly()`, in `ServerController`), so an
installation that has only the other one has no model in place, and the
setup installs NVIDIA's; its job removes the other's shards from
`models\` once all of its own are in place (a job that fails part way
removes nothing; a folder of the user's own that holds them is refused,
never cleared). The setup shows no choice of checkpoint where there is
one only. A manifest without `"checkpoints"` works as before, and older
versions of the app ignore the key and install `"files"`, which names
NVIDIA's files too.

An entry may also list `"sha256Also"`: other versions of the same file
that serve as well, each 64 hex digits, as when a checkpoint is revised
upstream only in tensors the server does not load. A file with one of
those digests is kept, wherever it is, and `.verified.json` records the
digest found (`ModelFile::accepts()`); a download still fetches the file
of `"sha256"`. A malformed list refuses the manifest, as a malformed
`"sha256"` does. A manifest without the key works as before, and older
versions of the app ignore it: to them such a file is not the right one.

`settings.json` is the server's own: its installer writes the first five
keys, and the app reads it as the server's start script does. A key left
out is the server's default, and its option is not passed. The app
writes the keys it knows where they were, and keeps every other key and
the file's order. The keys of options the app no longer has
(`promptR16`, `promptHc2`, `promptGdnc`, `promptK4x2`, `promptA16`,
`lateSystemAsUser`, `buildInfo`, `hc2Level`, `sel8`, `blockVerify`) are
such keys: kept, not read, not passed. The new kernels' ways back an older
app wrote (`k8Tma`, `qfuse`, `pickParts`, and `sc5`, the scale codes') are
dropped on the next save without a word: not read, not passed, not
written again; the Mistral server's options drop their `k8Tma` the same
way.

| Key | Passed as | What |
| --- | --- | --- |
| `port` | `--port` | 1 to 65535; 8085 |
| `ctx` | `--ctx` | tokens, 256 to 1048576; 196608. The settings page's slider writes one of its steps, 4096 to 1048576; a number off them stays until the slider is moved |
| `slots` | `--slots` | requests at once, 1 to 32; 8 |
| `listen` | `--host` | `127.0.0.1`; `0.0.0.0` for the local network |
| `apiKey` | `--api-key` | empty: none |
| `kvGib` | `--kv-gib` | the conversation cache, 0.5 to 64 GiB; 0: the server sizes it |
| `w4` | `--no-w4` when `false` (servers after 0.4.8) | the dense W4 side file used at all; `true`, `null` or left out: on. Off, the setup neither downloads nor needs `models\w4\dense-nvfp4.safetensors` (a file there stays), `--w4-file` is not passed, and the server runs the dense matrices in 8-bit: writing about 13-20 % slower (measured 2026-12-09) and long prompts read more slowly, since the 8-bit prompt path and its options need the file. The app writes `false`, and on removes the key unless the file says `true` (the server's installers write it either way), which stays. A server up to 0.4.8 cannot be told: it is passed nothing, the start log says so, and it uses a file that is there |
| `w4File` | `--w4-file` | the full path of a W4 side file to use instead of the models folder's; left out, with a warning in the log, while the file is missing (and not at all with `w4` off). The settings page saves a file: a folder typed or picked there is saved as the side file in it |
| `alias` | `--alias` | the model's name in the API |
| `images` | `--no-vision` when `false` | pictures and video; `true` |
| `imageFetch` | `--no-image-fetch` when `false` | pictures fetched from the http and https links of image parts, and fetched again where a web-fetch tool could return one only as text; `true`. Servers after 0.2.1 |
| `imageMaxPixels` | `--image-max-pixels` | 65536 to 4194304 |
| `imageCacheMib` | `--image-cache-mib` | 16 to 65536 |
| `thinkingLoop` | `--thinking-loop` | 0 to 65536; 0 never ends the thinking |
| `answerRoom` | `--answer-room` | -1 to 1048576; -1 the server's own rule, 0 none |
| `allowedHosts` | `--allowed-host`, once each | a list of host names; `"*"` any |
| `trustedOrigins` | `--trusted-origin`, once each | a list of web page origins; `"*"` any |
| `promptK8` | `NIBBLER_PROMPT_K8=1` or `0` in the server's environment | `"on"` or `"off"`; left out: the build's own choice, which is on. The settings page's switch writes `"off"` or leaves the key out |
| `promptChunk` | `--prompt-chunk` | `16384`: long prompts read in chunks of 16384 tokens, about 1.2 GB more GPU memory while reading (the settings page's switch); `64`, `256`, `1024` or `4096`: smaller chunks, less working memory (for 64 GB machines), kept as they are while the switch is off; left out, `0` or `8192`: the server's 8192, and any other value reads as that (with a warning). Servers after 0.3.0 |
| `kv8` | `--kv8` when `true` | the conversation cache of the attention layers as 8-bit codes rather than 16-bit: twice the context in the same memory, long prompts read faster, writing about as fast, answers no longer bit-for-bit the 16-bit cache's; `false` or left out: 16-bit, and anything else reads as that (with a warning). Servers after 0.3.0 |
| `promptK8Min` | `--prompt-k8-min` | `0`: every prompt read on the 8-bit path, not only those of 4,096 tokens or more: prompts of 1,000-3,000 tokens 10-20 % faster, writing about as fast (the writing tests, 2026-12-16); no extra memory; for testing. Left out: the server's 4096, and any other value reads as that (with a warning). Servers after 0.3.0 |
| `copyWide` | `--copy-wide 128` when on | after a confirmed copy from the prompt, a round of one request may verify up to 128 rows rather than 32: rewrites and edits 8-61 % faster, new code, tests and thinking unchanged, greedy output the same; about 0.6 GB more GPU memory. The settings page's switch writes `128` or leaves the key out; any other number above 0 (the server takes 64 too) reads as on and is passed as it is by the start script, as 128 by the app; `0` or left out: off, and anything else (`true`, text, below 0) reads as that (with a warning). Servers 0.4.1 from 2026-12-17 on |
| `snapStride` | `--snap-stride 8192` when on | long prompts also keep a snapshot every 8,192 tokens and where they leave the cached prefix, so a new conversation about the same long document resumes near its end: on a 104K-token document a new question 0.9 s rather than 15 s, every further one 0.03 s; no measurable extra read time, no extra GPU memory, the same tokens. The settings page's switch writes `8192` or leaves the key out; any other number above 0 reads as on and is passed as it is by the start script (the server rounds it up to whole prompt chunks), as 8192 by the app; `0` or left out: off, and anything else (`true`, text, below 0) reads as that (with a warning). Servers from 2026-12-17 on |
| `hostCacheGib` | `--host-cache-gib` | GiB of Windows RAM, pinned and taken as the server starts, for the conversations the GPU's cache evicts: a later turn copies them back rather than reading its prompt again (47K tokens: 72 ms to the first token rather than 6 s, 120K: 90 ms rather than 18 s), the same tokens; 1 GiB holds about 92K tokens with `kv8`. The settings page takes 0 to 32 (8 is a good start) and leaves the key out at 0 or empty; a larger number in the file is kept and passed, and the page asks for one it takes before it saves. `0` or left out: off, and anything else (`true`, text, below 0) reads as that (with a warning). Servers from 2026-12-17 on |
| `snapshots` | `--snapshots N` | resume points of the conversation cache, 0 to 256: saved conversation states (74.4 MiB of pinned memory each) a later turn goes on from instead of reading the whole conversation again; `0` none. Left out, `null`, empty or `"auto"`: the server's own choice (after 0.4.6: 8 a request at once, 64 at least, half again with `snapStride`, 128 at most, with a cache over 4 GiB, stepping down by 16 to 32 where the pinned room is short, else 32; up to 0.4.6: 32, or 64 where there is room; fewer where short), and the application never writes the key then; anything else reads as that (with a warning). While the model is loaded, the memory card's dry run is given the resume points of a plan made with nothing loaded only where the key is left out. Servers after 0.4.5 |
| `tablesGpu` | `--tables-gpu` when `true` | experimental, for 64 GB machines: the model's lookup tables (20.3 GiB) in the GPU's share rather than pinned Windows RAM, of which the GPU can map only a part; the share then needs about 20 GiB more (48 GB on a 64 GB PC). The same tokens at the same speed. On the DGX Spark, one memory for both, it changes nothing. `false` or left out: off, and anything else reads as that (with a warning). Servers after 0.4.5 |
| `ngramSsd` | `--ngram-ssd` when `true` | for 64 GB machines: the model's n-gram table (19.07 GiB of the lookup tables) stays in the checkpoint's files on the SSD rather than pinned Windows RAM, or, with `tablesGpu`, the GPU's share; a page cache of plain RAM (`ngramCacheMib`) holds the rows in use. About 18 GB less Windows RAM (with `tablesGpu` a share 19 GiB smaller: 32 GB rather than 48 on a 64 GB PC) and a start a few seconds shorter, for writing about 9 % slower and long prompts read about 15 % slower (measured 2026-12-21 on the 128 GB laptop with the server's defaults). The same tokens. `false` or left out: off, and anything else reads as that (with a warning). Servers after 0.4.8: an older one is passed nothing, its row is off and says so, and the start log names the option left out |
| `ngramCacheMib` | `--ngram-cache-mib` with `ngramSsd`, where not 1024 | the n-gram page cache, 64 to 65536 MiB; left out, `null` or empty: the server's 1024, and a number out of range reads as that (with a warning). Kept in the file while `ngramSsd` is off, as the picture cache is with pictures off; the settings page shows its row only while the switch is on and checks it only then |
| `ngramBits` | `--ngram-bits` where 5 or 4, and not with `ngramSsd` | the bits the model's n-gram table is kept in: 8 (or left out, `null`, empty or 0) as it is in the files, 19.1 GiB; 5 or 4 12.5 or 10.7 GiB of pinned Windows RAM, or with `tablesGpu` of the GPU's share, at the same speed, the text slightly different with no measurable loss. It needs no Ultra mode. The server refuses 5 and 4 together with `ngramSsd`, and its start scripts pass whatever the file holds: a file with both reads as 8 (with a warning), a save with `ngramSsd` on leaves the key out, and the settings page greys the row then. Any other value reads as 8 (with a warning). Servers from 2026-12-26: an older one is passed nothing, its row is off and says so, and the start log names the option left out |
| `promptSliceMs` | `--prompt-slice-ms N` when above 0 | 0 to 60000 ms: while other requests write, a long prompt is read in slices of about N ms between their rounds rather than in one go, so many agents at once each get their first token sooner (8 agents: about 4.0 s rather than 18.5 s, the whole run about 10 % faster), while a single answer being written pauses up to about 0.7 s at each slice; no extra memory. The settings page's switch writes `600` or leaves the key out; another number above 0 shows on and is kept while the switch stays on; `0` or left out: off, and anything else reads as that (with a warning). Servers after 0.4.6 |
| `qsaKey16` | `--qsa-key16` when `true` | writing picks the attended parts of a long conversation from a 16-bit copy of the attention index: about 4 % faster at 128K tokens, 16 % at 512K, 30 % at 1M, the same tokens; the copy takes about 5 % of the conversation cache (660 bytes a token), so slightly fewer tokens fit; `false` or left out: off, and anything else reads as that (with a warning). Servers from 2026-12-17 on |
| `ultra` | `--ultra` when `true` | Ultra mode: the server's speed levers that change the written text a little (drafted tokens the exact check turns down kept where likely, and the linear-attention state in 16 bits); the three keys below turn its parts off one by one. `false` or left out: off, and anything else reads as that (with a warning). The settings page's switch, off by default and in no preset, writes `true` or leaves the key out; a file's `false` is kept as it is. Passed only to a server whose `--help` names it; while it is off, none of its parts' options is passed |
| `ultraAccept` | `--ultra-accept 0` with `ultra`, when off | Ultra mode's lossy acceptance for greedy requests (temperature 0). `"0"`, `0`, or a top K of 0 as an older app typed it (`"0,0.5"`): off; left out or anything else (an older app's `"4,0.2"` too): on, the server's own setting, and written back as left out, without a warning. The settings page's switch under Ultra mode writes `"0"` (text, as the start scripts read it) or leaves the key out; kept while Ultra mode is off, and Reset to defaults takes it out. Passed only to a server whose `--help` names it |
| `ultraAcceptSampled` | `--ultra-accept-sampled 0` with `ultra`, when off | the same for sampled requests (temperature above 0) |
| `gdn16` | `--no-gdn16` with `ultra`, when `false` | Ultra mode's 16-bit linear-attention state: 31.5 MB less a slot and a resume point. `false`: off (the 32-bit state under Ultra mode); left out, `null` or `true`: on, written back as left out; anything else reads as on (with a warning). The settings page's switch under Ultra mode writes `false` or leaves the key out; kept while Ultra mode is off, and Reset to defaults takes it out. Nothing is passed without `ultra` (an older app passed `--gdn16` for a file's `true` without Ultra mode). Passed only to a server whose `--help` names it |
| `copyCorpusMib` | `--copy-corpus N` when above 0 | the copy corpus: N MiB of RAM, 1 to 4096 (64 hold about 4M tokens), that keep what earlier requests read new and wrote, as drafts for later ones: a retried request, or a file a subagent wrote and the parent writes again, comes faster; the same tokens. A request's speed then shows whether another user's text continued the same way, so it is off by default; requests with a `cache_salt` neither add to it nor read from it. `0`, left out, `null` or empty: off, and anything else (above 4096, not whole, `true`) reads as that (with a warning); a number written as text is taken; written only above 0. The settings page's row takes 0 to 4096 and leaves the key out at 0 or empty. Passed only to a server whose `--help` names it (the server's master of 2026-12-22, after Ultra mode) |
| `kvOnDemand` | `--kv-on-demand` when `true` | the conversation cache takes GPU memory as conversations need it rather than its whole size at the start (16 GiB less at the start with the automatic cache), the same tokens; a program that fills the GPU later can leave conversations short of room. `false` or left out: off, and anything else reads as that (with a warning). The settings page's switch (Configuration), off by default and in no preset, writes `true` or leaves the key out. Passed to the start and the memory card's dry run, only for a server whose `--help` names it (the server's master of 2026-12-24) |
| `kvDiskDir` | `--kv-disk-dir` | the folder in which the server keeps its cached conversations across a restart: a clean stop writes them, a later start reads one back when a request continues it, rather than the whole prompt again; the same tokens. The files hold what users wrote, so it is off by default; the server reads them through its host tier (2 GiB of pinned RAM without `hostCacheGib`, which the memory card shows as the switch's cost). Left out, `null` or empty: off. The settings page's switch (Performance), in no preset, writes `%LOCALAPPDATA%\Nibbler\kv-disk` (on Linux `~/.local/share/nibbler/kv-disk`) or takes the key out; a folder of the file's own shows on, is named under the switch and is kept while it stays on. Passed to the start and the dry run, only for a server whose `--help` names it (the server's master of 2026-12-24) |
| `kvDiskGib` | `--kv-disk-gib` with `kvDiskDir` | the most the folder holds in GiB, the newest conversations kept; `0`, left out, `null` or empty: the server's 8, and anything else (`true`, text, below 0) reads as that (with a warning). The settings page takes above 0 to 1024 and leaves the key out when empty. Kept in the file while `kvDiskDir` is off; the settings page shows its row only while the switch is on and checks it only then |

The servers after 0.4.8 (the server's master of 2026-12-20) changed the
defaults of four of these: `kv8`, `copyWide` (128), `snapStride` (8192)
and `qsaKey16` are on
where the key is left out, off at `false` (`copyWide`, `snapStride`: `0`),
and with `tablesGpu` the wide rounds and the index copy stay off unless the
file turns them on. The app tells the generations apart by the server's
`--help` (it names `--no-kv8`; `ServerOptions::newDefaults()`), and by
`package.json`'s version (after 0.4.8) until it has answered, and reads
the file for the one installed (`ServerSettings::newDefaults`). For a
newer server it writes off as `false`/`0` and takes the key out for on,
and starts it with `--no-kv8`, `--no-qsa-key16`, `--copy-wide 0`
or `--snap-stride 0` only for a switch turned off (with the tables in the
share, `--copy-wide 128` and `--qsa-key16` for those turned on); the table
above is the older servers' rule, which stays as it was for them. Settings
read for an older server keep a key that says what they say
(`"kv8": false`), so an older app's write loses no off of a newer server.

The Model page's Configuration card ends with the part "W4 side file", a
header that opens and closes as Home's Network part does (closed at
first). Under it: the `w4` switch, the
file's state (the W4 file typed where it names the side file, else the
models folder's file as the setup's check found it: there with the size
models.json gives) with a way to the setup to download it, the W4 file, and
the options that act only with it: `promptK8` and `promptK8Min` (0).
While `w4` is off or the file is not there they
are greyed and say why, their values kept in the file. Home's "Open the
W4 settings" and the Performance card's "Show the W4 file" lead to the
Model page with the part open and its header at the top of the rows
(`SettingsPage::showW4File()`).

The W4 file's Browse picks a folder, not a file ("Choose the folder that
holds the W4 side file"; it opens in the W4 file's folder, else the models
folder's `w4`, else the models folder): a file dialog over the
checkpoint's folder offers its shards, which are `.safetensors` too, and
one was once taken as the side file. In the folder the App takes the file
named as models.json names the side file (`dense-nvfp4.safetensors`) where
it has the size models.json gives, else the one `*.safetensors` of exactly
that size (`src/app/SideFileCheck.*`); the field gets its full path. A
folder with none (a checkpoint's), or with two of the size and neither
named so, leaves the field as it was and says why on the row. The field
itself, typed, picked or read from `settings.json`, has to be the side
file: a file of the side file's size (any size without models.json, which
gives it), or a folder that holds it, which Save turns into the file's
path. A file of another size -- a checkpoint's shard -- is a problem on the
row ("This is not the W4 side file: it has 20,480,480,000 bytes;
dense-nvfp4.safetensors has 764,667,344. Checkpoint files don't work
here."), and Save waits, as for any field with a problem. The server,
given such a file, checks it by its SHA-256 and goes without the side
file; so the App counts it as no side file: the prompt options are greyed
and name the wrong file, and the Performance card and Home's Server card
say "Wrong W4 file: slower writing and reading" (Home from the saved
settings, `Installation::w4FileWrong()`), with a way to the W4 part. A
path to nothing is still only a problem on the row: the server is not
given it and reads the models folder's file.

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
release and GitHub's download of it; `api.github.com` for the
application's own latest release, and GitHub's download of its installer
(to `%TEMP%\nibbler-update`) only on a click on *Update*;
`huggingface.co` for the model's files; and the server itself on
`127.0.0.1`.

Environment variables:

- `NIBBLER_APP_DATA`: an absolute path, used instead of
  `%APPDATA%\Nibbler`. The tests use it to keep out of your profile.
- `NIBBLER_SERVER_ROOT`: an absolute path, used instead of
  `%LOCALAPPDATA%\Nibbler` as the server's default folder.
- `NIBBLER_D3D11_DEBUG=1`: asks for Direct3D 11's debug layer, which needs
  Windows' optional Graphics Tools feature.
