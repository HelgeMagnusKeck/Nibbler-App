#define NIBBLER_TEST_SUITE "TestDisplayText"
#include "NibblerTest.h"

#include "app/AppUpdater.h"
#include "app/DisplayText.h"
#include "core/utils/Paths.h"
#include "server/ModelInstaller.h"
#include "server/ServerPackageInstaller.h"
#include "server/ServerMonitor.h"
#include "server/ServerProcess.h"

#include <cstdint>
#include <limits>
#include <string>
#include <vector>

using namespace nibbler;

// The numbers the setup and the dashboards show, in words.

NIBBLER_TEST_CASE(sizesAsExplorerShowsThem)
{
    NIBBLER_COMPARE(DisplayText::bytes(0), std::string("0 bytes"));
    NIBBLER_COMPARE(DisplayText::bytes(1), std::string("1 byte"));
    NIBBLER_COMPARE(DisplayText::bytes(900), std::string("900 bytes"));
    NIBBLER_COMPARE(DisplayText::bytes(1024), std::string("1.00 KB"));
    NIBBLER_COMPARE(DisplayText::bytes(512LL * 1024 * 1024), std::string("512 MB"));
    NIBBLER_COMPARE(DisplayText::bytes(1342177280LL), std::string("1.25 GB"));
    // The model, about 45.3 GB.
    NIBBLER_COMPARE(DisplayText::bytes(48640000000LL), std::string("45.3 GB"));
    // Three digits that would round to 1,000 go up a unit.
    NIBBLER_COMPARE(DisplayText::bytes(1023LL * 1024), std::string("1.00 MB"));
    NIBBLER_COMPARE(DisplayText::bytes(-5), std::string("0 bytes"));
}

NIBBLER_TEST_CASE(ratesPerSecond)
{
    NIBBLER_COMPARE(DisplayText::rate(0), std::string("0 bytes/s"));
    NIBBLER_COMPARE(DisplayText::rate(-1), std::string("0 bytes/s"));
    NIBBLER_COMPARE(DisplayText::rate(112.0 * 1024 * 1024), std::string("112 MB/s"));
}

NIBBLER_TEST_CASE(timeLeftAsTheCopyDialogSaysIt)
{
    NIBBLER_COMPARE(DisplayText::timeLeft(-1), std::string());
    NIBBLER_COMPARE(DisplayText::timeLeft(0), std::string("Less than a minute left"));
    NIBBLER_COMPARE(DisplayText::timeLeft(59), std::string("Less than a minute left"));
    NIBBLER_COMPARE(DisplayText::timeLeft(60), std::string("About 1 minute left"));
    NIBBLER_COMPARE(DisplayText::timeLeft(12 * 60 + 10), std::string("About 12 minutes left"));
    NIBBLER_COMPARE(DisplayText::timeLeft(59.8 * 60), std::string("About 1 hour left"));
    NIBBLER_COMPARE(DisplayText::timeLeft(80 * 60), std::string("About 1 hour 20 minutes left"));
    NIBBLER_COMPARE(DisplayText::timeLeft(121 * 60), std::string("About 2 hours 1 minute left"));
    // Past a few hours, whole hours, rounded.
    NIBBLER_COMPARE(DisplayText::timeLeft(3 * 3600 + 40 * 60), std::string("About 4 hours left"));
    NIBBLER_COMPARE(DisplayText::timeLeft(5 * 3600 + 10 * 60), std::string("About 5 hours left"));
    NIBBLER_COMPARE(DisplayText::timeLeft(std::numeric_limits<double>::infinity()), std::string());
}

NIBBLER_TEST_CASE(speedsForTheTiles)
{
    NIBBLER_COMPARE(DisplayText::tokensPerSecond(0), std::string("0.0"));
    NIBBLER_COMPARE(DisplayText::tokensPerSecond(-3), std::string("0.0"));
    NIBBLER_COMPARE(DisplayText::tokensPerSecond(52.34), std::string("52.3"));
    NIBBLER_COMPARE(DisplayText::tokensPerSecond(99.94), std::string("99.9"));
    NIBBLER_COMPARE(DisplayText::tokensPerSecond(99.96), std::string("100"));
    NIBBLER_COMPARE(DisplayText::tokensPerSecond(1234.4), std::string("1,234"));
}

NIBBLER_TEST_CASE(countsWithThousandsSeparators)
{
    NIBBLER_COMPARE(DisplayText::count(0), std::string("0"));
    NIBBLER_COMPARE(DisplayText::count(999), std::string("999"));
    NIBBLER_COMPARE(DisplayText::count(1000), std::string("1,000"));
    NIBBLER_COMPARE(DisplayText::count(1234567), std::string("1,234,567"));
    NIBBLER_COMPARE(DisplayText::count(-1234), std::string("-1,234"));
    NIBBLER_COMPARE(DisplayText::count(std::numeric_limits<int64_t>::min()),
                    std::string("-9,223,372,036,854,775,808"));
}

NIBBLER_TEST_CASE(contextLengthsAsTheSlidersSayThem)
{
    NIBBLER_COMPARE(DisplayText::contextLength(4096), std::string("4K"));
    NIBBLER_COMPARE(DisplayText::contextLength(196608), std::string("192K"));
    NIBBLER_COMPARE(DisplayText::contextLength(1048576), std::string("1M"));
    NIBBLER_COMPARE(DisplayText::contextLength(2097152), std::string("2M"));
    NIBBLER_COMPARE(DisplayText::contextLength(128000), std::string("125K"));
    // Off the K: the number itself.
    NIBBLER_COMPARE(DisplayText::contextLength(100000), std::string("100,000"));
    NIBBLER_COMPARE(DisplayText::contextLength(0), std::string("0"));
    NIBBLER_COMPARE(DisplayText::contextLength(-1024), std::string("-1,024"));
}

NIBBLER_TEST_CASE(theServersStateInWords)
{
    ServerStatus status;
    NIBBLER_COMPARE(DisplayText::statusTitle(status), std::string("Stopped"));
    NIBBLER_COMPARE(DisplayText::statusDetail(status, 8085), std::string("The model is not loaded"));

    status.state = ServerState::Starting;
    status.phase = "Loading the model";
    status.loadProgress = 0.456;
    NIBBLER_COMPARE(DisplayText::statusTitle(status), std::string("Loading the model"));
    // The phase the title names is not said twice.
    NIBBLER_COMPARE(DisplayText::statusDetail(status, 8085), std::string("45%"));
    NIBBLER_COMPARE(DisplayText::statusLine(status, 8085),
                    std::string("Loading the model \xc2\xb7 45%"));
    // Before the progress is known, nothing more than the title.
    status.loadProgress = -1;
    NIBBLER_COMPARE(DisplayText::statusDetail(status, 8085), std::string());
    NIBBLER_COMPARE(DisplayText::statusLine(status, 8085), std::string("Loading the model"));
    // Any other phase is said.
    status.phase = "Starting the server";
    NIBBLER_COMPARE(DisplayText::statusDetail(status, 8085), std::string("Starting the server"));
    NIBBLER_COMPARE(DisplayText::statusLine(status, 8085),
                    std::string("Loading the model \xc2\xb7 Starting the server"));
    status.loadProgress = 0.1;
    NIBBLER_COMPARE(DisplayText::statusDetail(status, 8085),
                    std::string("Starting the server \xc2\xb7 10%"));

    status.state = ServerState::Running;
    NIBBLER_COMPARE(DisplayText::statusTitle(status), std::string("Running"));
    NIBBLER_COMPARE(DisplayText::statusDetail(status, 8086), std::string("Serving on 127.0.0.1:8086"));
    NIBBLER_COMPARE(DisplayText::statusLine(status, 8086),
                    std::string("Running \xc2\xb7 Serving on 127.0.0.1:8086"));

    status.state = ServerState::Failed;
    status.error = "The server ended during its start.\nupdate the NVIDIA driver";
    NIBBLER_COMPARE(DisplayText::statusTitle(status), std::string("Not running"));
    NIBBLER_COMPARE(DisplayText::statusDetail(status, 8085),
                    std::string("The server ended during its start."));
}

NIBBLER_TEST_CASE(theModelsStateForTheFlyout)
{
    ServerStatus status;
    NIBBLER_COMPARE(DisplayText::modelState(status), std::string("Not loaded"));
    status.state = ServerState::Starting;
    status.loadProgress = -1;
    NIBBLER_COMPARE(DisplayText::modelState(status), std::string("Loading the model"));
    status.loadProgress = 0.456;
    NIBBLER_COMPARE(DisplayText::modelState(status), std::string("Loading the model \xc2\xb7 45%"));
    status.state = ServerState::Running;
    NIBBLER_COMPARE(DisplayText::modelState(status), std::string("Loaded"));
    status.state = ServerState::Stopping;
    NIBBLER_COMPARE(DisplayText::modelState(status), std::string("Unloading the model"));
    status.state = ServerState::Failed;
    NIBBLER_COMPARE(DisplayText::modelState(status), std::string("Not running"));
}

NIBBLER_TEST_CASE(theServersAddress)
{
    NIBBLER_COMPARE(DisplayText::serverAddress(8085), std::string("http://127.0.0.1:8085"));
    NIBBLER_COMPARE(DisplayText::serverAddress(9000), std::string("http://127.0.0.1:9000"));
}

NIBBLER_TEST_CASE(theModelJobInWords)
{
    ModelInstallProgress progress;
    NIBBLER_COMPARE(DisplayText::modelPhase(progress), std::string("Looking at the model's files"));
    NIBBLER_COMPARE(DisplayText::modelDetail(progress), std::string());
    NIBBLER_COMPARE(DisplayText::modelFraction(progress), -1.0);

    progress.phase = ModelInstallProgress::Phase::Downloading;
    progress.file = "qwen4-nvfp4/model-00003-of-00009.safetensors";
    progress.fileIndex = 3;
    progress.fileCount = 17;
    progress.bytesDone = 12LL * 1024 * 1024 * 1024;
    progress.bytesTotal = 48LL * 1024 * 1024 * 1024;
    progress.bytesPerSecond = 112.0 * 1024 * 1024;
    progress.secondsLeft = 12 * 60;
    NIBBLER_COMPARE(DisplayText::modelPhase(progress), std::string("Downloading the model"));
    NIBBLER_COMPARE(DisplayText::modelDetail(progress),
                    std::string("12.0 GB of 48.0 GB \xc2\xb7 112 MB/s \xc2\xb7 About 12 minutes left"));
    NIBBLER_COMPARE(DisplayText::modelFile(progress),
                    std::string("model-00003-of-00009.safetensors \xc2\xb7 file 3 of 17"));
    NIBBLER_COMPARE(DisplayText::modelFraction(progress), 0.25);

    // A copy from a folder at no known rate yet says what it has.
    progress.phase = ModelInstallProgress::Phase::Copying;
    progress.bytesPerSecond = 0;
    progress.secondsLeft = -1;
    NIBBLER_COMPARE(DisplayText::modelPhase(progress), std::string("Copying the model's files"));
    NIBBLER_COMPARE(DisplayText::modelDetail(progress), std::string("12.0 GB of 48.0 GB"));

    progress.phase = ModelInstallProgress::Phase::Done;
    NIBBLER_COMPARE(DisplayText::modelFraction(progress), 1.0);
}

// The jobs of the downloads beside a model, by their names.
NIBBLER_TEST_CASE(theSideFilesJobInWords)
{
    ModelInstallProgress progress;
    NIBBLER_COMPARE(DisplayText::sidePhase(progress, "side file"), std::string("Looking at the side file"));
    progress.phase = ModelInstallProgress::Phase::Checking;
    NIBBLER_COMPARE(DisplayText::sidePhase(progress, "side file"), std::string("Checking the side file"));
    progress.phase = ModelInstallProgress::Phase::Downloading;
    NIBBLER_COMPARE(DisplayText::sidePhase(progress, "side file"), std::string("Downloading the side file"));
    progress.phase = ModelInstallProgress::Phase::Done;
    NIBBLER_COMPARE(DisplayText::sidePhase(progress, "side file"), std::string("The side file is in place"));
    NIBBLER_COMPARE(DisplayText::sidePhase(progress, "draft model"), std::string("The draft model is in place"));
}

// What a folder of the user's own model files holds, of what is still
// to get.
NIBBLER_TEST_CASE(aFolderOfModelFilesInWords)
{
    const int64_t gb = 1024LL * 1024 * 1024;
    // A first installation: every file is to get.
    NIBBLER_COMPARE(DisplayText::modelSource(17, 17, 45 * gb, false),
                    std::string("Found all 17 files (45.0 GB). Each is checked as it is taken."));
    NIBBLER_COMPARE(DisplayText::modelSource(17, 5, 12 * gb, false),
                    std::string("Found 5 of 17 files (12.0 GB). The others are downloaded."));
    NIBBLER_COMPARE(DisplayText::modelSource(17, 16, 44 * gb, false),
                    std::string("Found 16 of 17 files (44.0 GB). The other one is downloaded."));
    NIBBLER_COMPARE(DisplayText::modelSource(17, 0, 0, false),
                    std::string("No model files were found in this folder."));
    // A switch of checkpoint: the drafter and the side file are in place,
    // and a folder with the checkpoint's own files has all there is to get.
    NIBBLER_COMPARE(DisplayText::modelSource(7, 7, 43 * gb, true),
                    std::string("Found all 7 files still needed (43.0 GB). Each is checked as it is taken."));
    NIBBLER_COMPARE(DisplayText::modelSource(7, 4, 30 * gb, true),
                    std::string("Found 4 of 7 files still needed (30.0 GB). The others are downloaded."));
    NIBBLER_COMPARE(DisplayText::modelSource(7, 0, 0, true),
                    std::string("This folder has none of the files still needed."));
    NIBBLER_COMPARE(DisplayText::modelSource(1, 1, 3000, true),
                    std::string("Found the one file still needed (2.93 KB). It is checked as it is taken."));
    // Nothing to get: files there that the job only checks.
    NIBBLER_COMPARE(DisplayText::modelSource(0, 0, 0, true),
                    std::string("Every file is in place already: nothing is taken from this folder."));
}

NIBBLER_TEST_CASE(theServersInstallInWords)
{
    PackageProgress progress;
    progress.done = 5 * 1024 * 1024;
    progress.total = 20 * 1024 * 1024;
    NIBBLER_COMPARE(DisplayText::packagePhase(progress), std::string("Downloading the server"));
    NIBBLER_COMPARE(DisplayText::packageDetail(progress), std::string("5.00 MB of 20.0 MB"));
    NIBBLER_COMPARE(DisplayText::packageFraction(progress), 0.25);

    // Checking and unpacking cannot say how far they are.
    progress.phase = PackageProgress::Phase::Unpacking;
    progress.done = 0;
    progress.total = 0;
    NIBBLER_COMPARE(DisplayText::packagePhase(progress), std::string("Unpacking"));
    NIBBLER_COMPARE(DisplayText::packageDetail(progress), std::string());
    NIBBLER_COMPARE(DisplayText::packageFraction(progress), -1.0);
}

NIBBLER_TEST_CASE(aReleaseDayInWords)
{
    NIBBLER_COMPARE(DisplayText::releaseDate("2026-12-20T10:00:00Z"), std::string("20 December 2026"));
    NIBBLER_COMPARE(DisplayText::releaseDate("2027-01-05"), std::string("5 January 2027"));
    NIBBLER_COMPARE(DisplayText::releaseDate(""), std::string());
    NIBBLER_COMPARE(DisplayText::releaseDate("yesterday"), std::string());
    NIBBLER_COMPARE(DisplayText::releaseDate("2026-13-01T00:00:00Z"), std::string());
    NIBBLER_COMPARE(DisplayText::releaseDate("2026/12/20"), std::string());
}

NIBBLER_TEST_CASE(theApplicationsVersionLine)
{
    NIBBLER_COMPARE(DisplayText::appVersion("0.1.0", "arm64", "2026-12-14", "eef9a46"),
                    std::string("0.1.0 (arm64), built 14 December 2026 from eef9a46"));
    // A tree with changes not committed.
    NIBBLER_COMPARE(DisplayText::appVersion("0.1.0", "arm64", "2026-12-14", "eef9a46+"),
                    std::string("0.1.0 (arm64), built 14 December 2026 from eef9a46+"));
    // Built where git was not to be asked.
    NIBBLER_COMPARE(DisplayText::appVersion("0.1.0", "arm64", "2026-12-14", ""),
                    std::string("0.1.0 (arm64), built 14 December 2026"));
    NIBBLER_COMPARE(DisplayText::appVersion("0.1.0", "arm64", "", ""), std::string("0.1.0 (arm64)"));
    NIBBLER_COMPARE(DisplayText::appVersion("0.1.0", "arm64", "", "eef9a46"),
                    std::string("0.1.0 (arm64), built from eef9a46"));
}

NIBBLER_TEST_CASE(whatTheApplicationsUpdateDoes)
{
    using State = AppUpdateStatus::State;
#ifdef _WIN32
    const std::string selfUpdate;
#else
    // Linux: no self-update, and the line says where the new version is.
    const std::string selfUpdate = " On Linux Nibbler does not update itself: download the new "
                                   "version from its release page.";
#endif
    AppUpdateStatus status;
    NIBBLER_COMPARE(DisplayText::appUpdateState(status), std::string("Not checked since Nibbler started."));
    NIBBLER_COMPARE(DisplayText::appUpdateFraction(status), -1.0);
    status.state = State::Checking;
    NIBBLER_COMPARE(DisplayText::appUpdateState(status), std::string("Checking for updates"));
    status.state = State::UpToDate;
    NIBBLER_COMPARE(DisplayText::appUpdateState(status), std::string("Nibbler is up to date."));

    AppReleaseInfo release;
    release.version = "0.2.0";
    release.publishedAt = "2026-12-20T10:00:00Z";
    status.release = release;
    status.state = State::Available;
    NIBBLER_COMPARE(DisplayText::appUpdateState(status),
                    std::string("Version 0.2.0 is available, released 20 December 2026.") + selfUpdate);
    // What became of the last update tried, on a line of its own.
    status.message = "The update was cancelled; Nibbler was not changed.";
    NIBBLER_COMPARE(DisplayText::appUpdateState(status),
                    std::string("Version 0.2.0 is available, released 20 December 2026.") + selfUpdate
                        + "\nThe update was cancelled; Nibbler was not changed.");
    status.message.clear();
    status.release->publishedAt.clear();
    NIBBLER_COMPARE(DisplayText::appUpdateState(status), std::string("Version 0.2.0 is available.") + selfUpdate);

    status.state = State::Downloading;
    status.total = 4710809;
    status.done = 0;
    NIBBLER_COMPARE(DisplayText::appUpdateState(status), std::string("Downloading version 0.2.0 \xc2\xb7 0%"));
    NIBBLER_COMPARE(DisplayText::appUpdateFraction(status), 0.0);
    status.done = 2355405;
    NIBBLER_COMPARE(DisplayText::appUpdateState(status), std::string("Downloading version 0.2.0 \xc2\xb7 50%"));
    NIBBLER_VERIFY(DisplayText::appUpdateFraction(status) > 0.49 && DisplayText::appUpdateFraction(status) < 0.51);
    status.done = status.total;
    NIBBLER_COMPARE(DisplayText::appUpdateState(status), std::string("Downloading version 0.2.0 \xc2\xb7 100%"));
    NIBBLER_COMPARE(DisplayText::appUpdateFraction(status), 1.0);
    status.total = 0;
    NIBBLER_COMPARE(DisplayText::appUpdateState(status), std::string("Downloading version 0.2.0"));

    status.state = State::Installing;
    NIBBLER_COMPARE(DisplayText::appUpdateState(status),
                    std::string("Installing version 0.2.0: Windows asks for permission, then Nibbler "
                                "closes and starts again."));
    NIBBLER_COMPARE(DisplayText::appUpdateFraction(status), -1.0);

    status.state = State::CheckFailed;
    status.message = "GitHub answered 500.";
    NIBBLER_COMPARE(DisplayText::appUpdateState(status), std::string("Could not check for updates: GitHub answered 500."));
}

// The conversation cache's counters on one line: requests resumed, tokens
// reused, conversations evicted, resume points in use, and what came back
// from the RAM cache where there is one.
NIBBLER_TEST_CASE(theCacheCountsOnOneLine)
{
    CacheCounts c;
    c.conversations = 6;
    c.idle = 2;
    c.lookups = 1200;
    c.hits = 1199;
    c.tokensReused = 4567890;
    c.evictions = 12;
    c.snapshotsUsed = 20;
    c.snapshots = 128;
    NIBBLER_COMPARE(DisplayText::cacheCounts(c),
                    std::string("1,199 of 1,200 requests resumed (99 %) \xc2\xb7 4,567,890 prompt tokens reused "
                                "\xc2\xb7 12 conversations evicted \xc2\xb7 20 of 128 resume points in use"));

    // The RAM cache: what it gave back.
    c.hostSaves = 3;
    c.hostRestores = 1;
    NIBBLER_COMPARE(DisplayText::cacheCounts(c),
                    std::string("1,199 of 1,200 requests resumed (99 %) \xc2\xb7 4,567,890 prompt tokens reused "
                                "\xc2\xb7 12 conversations evicted \xc2\xb7 20 of 128 resume points in use "
                                "\xc2\xb7 1 copied back from RAM"));

    // One of each: no plural; no resume points: not said.
    CacheCounts one;
    one.lookups = 1;
    one.hits = 1;
    one.tokensReused = 1;
    one.evictions = 1;
    NIBBLER_COMPARE(DisplayText::cacheCounts(one),
                    std::string("1 of 1 request resumed (100 %) \xc2\xb7 1 prompt token reused "
                                "\xc2\xb7 1 conversation evicted"));

    // A server just started.
    CacheCounts none;
    none.snapshots = 64;
    NIBBLER_COMPARE(DisplayText::cacheCounts(none),
                    std::string("No requests yet \xc2\xb7 0 prompt tokens reused \xc2\xb7 0 conversations evicted "
                                "\xc2\xb7 0 of 64 resume points in use"));

    // More hits than lookups (counters read between two updates): 100 %.
    CacheCounts odd;
    odd.lookups = 2;
    odd.hits = 3;
    NIBBLER_VERIFY(DisplayText::cacheCounts(odd).starts_with("3 of 2 requests resumed (100 %)"));
}

// The line under the setup's choice of the side file: used and there, used
// and to be downloaded, left out and not there, left out and there -- the
// last with the caveat of a server that cannot be told.
NIBBLER_TEST_CASE(theSideFileInWords)
{
    const int64_t size = 764667344;
    // What going without it costs, as measured (2026-12-09), after the
    // states where it is used.
    const std::string cost = DisplayText::sideFileCost();
    NIBBLER_COMPARE(cost, std::string("Without it, writing is about 13-20 % slower and long prompts read more "
                                      "slowly (the prompt options need it)."));
    NIBBLER_COMPARE(DisplayText::sideFile(true, true, size, true), "In place (729 MB). " + cost);
    NIBBLER_COMPARE(DisplayText::sideFile(true, false, size, true),
                    "729 MB from Hugging Face, with the model's files. " + cost);
    // The caveat is only for a file that is there and left out.
    NIBBLER_COMPARE(DisplayText::sideFile(true, true, size, false), "In place (729 MB). " + cost);
    // Off, the warning after it says what it costs.
    NIBBLER_COMPARE(DisplayText::sideFile(false, false, size, true), std::string("Not downloaded (729 MB)."));
    NIBBLER_COMPARE(DisplayText::sideFile(false, false, size, false), std::string("Not downloaded (729 MB)."));
    NIBBLER_COMPARE(DisplayText::sideFile(false, true, size, true),
                    std::string("Not used: the file (729 MB) stays in the models folder."));
    NIBBLER_COMPARE(DisplayText::sideFile(false, true, size, false),
                    std::string("The file (729 MB) stays, and the server installed uses it all the same; a newer "
                                "one can be told not to."));
    // Off: the warning, the summary's title and line, each with what it
    // costs.
    NIBBLER_VERIFY(DisplayText::sideFileOffWarning().find("13-20 %") != std::string::npos);
    NIBBLER_COMPARE(DisplayText::sideFileOffTitle(), std::string("Side file off: slower writing and reading"));
    NIBBLER_VERIFY(DisplayText::sideFileOffDetail().find("13-20 % slower (measured 2026-12-09)") != std::string::npos);
}

// A folder of the user's own, used where it is: what the line under it
// promises (each file checked, none replaced unasked), and the hint
// before a folder is chosen.
NIBBLER_TEST_CASE(aModelFolderInWords)
{
    const int64_t gb = 1024LL * 1024 * 1024;
    NIBBLER_COMPARE(DisplayText::modelFolderUse(4, 4, 45 * gb, std::string()),
                    std::string("Found all 4 files (45.0 GB). Each is checked, then used where it is; none "
                                "is replaced without asking you."));
    NIBBLER_COMPARE(DisplayText::modelFolderUse(1, 1, 3 * gb, std::string()),
                    std::string("Found the model's file (3.00 GB). It is checked, then used where it is; it "
                                "is not replaced without asking you."));
    NIBBLER_COMPARE(DisplayText::modelFolderUse(4, 3, 39 * gb, std::string()),
                    std::string("Found 3 of 4 files (39.0 GB). Each is checked, then used where it is; the "
                                "other one is downloaded to this folder."));
    NIBBLER_COMPARE(DisplayText::modelFolderUse(4, 1, 6 * gb, std::string()),
                    std::string("Found 1 of 4 files (6.00 GB). Each is checked, then used where it is; the "
                                "others are downloaded to this folder."));
    NIBBLER_COMPARE(DisplayText::modelFolderUse(4, 0, 0, std::string()),
                    std::string("None of the model's files were found in this folder."));
    // A stranger among them: refused, whatever else is there.
    NIBBLER_COMPARE(DisplayText::modelFolderUse(4, 4, 45 * gb, "other.safetensors"),
                    DisplayText::modelFolderRefused("other.safetensors"));

    NIBBLER_COMPARE(DisplayText::modelFolderHint(true),
                    std::string("From an earlier installation, or files you downloaded yourself. They are "
                                "checked and used where they are, whatever is missing is downloaded into "
                                "that folder, and no file of yours there is replaced without asking you."));
    NIBBLER_COMPARE(DisplayText::modelFolderHint(false),
                    std::string("From an earlier installation, or files you downloaded yourself. Every file "
                                "is checked, and whatever is missing is downloaded."));
}

// Files of the model folder a job left as they were: which, where, what
// replacing them fetches, that the user's stay until then, and the
// button's word.
NIBBLER_TEST_CASE(filesOfTheModelFolderThatDifferInWords)
{
    const std::string folder = "/models/checkpoint";
    const std::string where = Paths::toNative(folder);
    const int64_t shard = 6384025288;   // 5.95 GB
    const std::string a = "model-00001-of-00004.safetensors";
    const std::string b = "model-00002-of-00004.safetensors";
    const std::string c = "model-00003-of-00004.safetensors";
    const std::string d = "model-00004-of-00004.safetensors";

    NIBBLER_COMPARE(DisplayText::modelFilesDifferTitle(1),
                    std::string("A file in your model folder differs from Nibbler's"));
    NIBBLER_COMPARE(DisplayText::modelFilesDifferTitle(3),
                    std::string("3 files in your model folder differ from Nibbler's"));
    NIBBLER_COMPARE(DisplayText::modelFilesReplace(1), std::string("Replace it"));
    NIBBLER_COMPARE(DisplayText::modelFilesReplace(2), std::string("Replace them"));

    NIBBLER_COMPARE(DisplayText::modelFilesDiffer({ d }, folder, shard, 0),
                    d + " in " + where
                        + " is not the version this server needs (its contents differ), so it was left as "
                          "it is and the model is not in place yet. To use Nibbler's version (5.95 GB), "
                          "choose Replace it: yours stays until that one is complete and checked.");
    NIBBLER_COMPARE(DisplayText::modelFilesDiffer({ c, d }, folder, 2 * shard, 0),
                    "2 files in " + where + " are not the versions this server needs (" + c + " and " + d
                        + "; their contents differ), so they were left as they are and the model is not in "
                          "place yet. To use Nibbler's versions (11.9 GB), choose Replace them: each of "
                          "yours stays until its replacement is complete and checked.");
    // Three named in full; of more, three and a count.
    NIBBLER_VERIFY(DisplayText::modelFilesDiffer({ b, c, d }, folder, 3 * shard, 0)
                       .find("(" + b + ", " + c + " and " + d + ";")
                   != std::string::npos);
    NIBBLER_VERIFY(DisplayText::modelFilesDiffer({ a, b, c, d }, folder, 4 * shard, 0)
                       .find("4 files in " + where + " are not the versions this server needs (" + a + ", "
                             + b + ", " + c + " and 1 more;")
                   != std::string::npos);
    // Other files that failed are tried again by the same click.
    const std::string one = DisplayText::modelFilesDiffer({ d }, folder, shard, 1);
    NIBBLER_VERIFY(one.ends_with(
        "complete and checked. Another file could not be put in place either: the same click tries it again."));
    const std::string two = DisplayText::modelFilesDiffer({ d }, folder, shard, 2);
    NIBBLER_VERIFY(two.ends_with(
        "complete and checked. 2 other files could not be put in place either: the same click tries them "
        "again."));
}
