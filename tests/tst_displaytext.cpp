#define NIBBLER_TEST_SUITE "TestDisplayText"
#include "NibblerTest.h"

#include "app/AppUpdater.h"
#include "app/DisplayText.h"
#include "server/KernelInstaller.h"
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
    const std::string address = "127.0.0.1:8085";
    ServerStatus status;
    NIBBLER_COMPARE(DisplayText::statusLine(status, address), std::string("Stopped"));
    status.state = ServerState::Starting;
    NIBBLER_COMPARE(DisplayText::statusLine(status, address), std::string("Starting"));
    status.state = ServerState::Running;
    NIBBLER_COMPARE(DisplayText::statusTitle(status), std::string("Running"));
    NIBBLER_COMPARE(DisplayText::statusDetail(status, address), address);
    NIBBLER_COMPARE(DisplayText::statusLine(status, address), std::string("Running \xc2\xb7 127.0.0.1:8085"));

    status.state = ServerState::Failed;
    status.error = "The server ended during its start.\nupdate the NVIDIA driver";
    NIBBLER_COMPARE(DisplayText::statusTitle(status), std::string("Not running"));
    NIBBLER_COMPARE(DisplayText::statusDetail(status, address), std::string("The server ended during its start."));
}

NIBBLER_TEST_CASE(aModelsStateInWords)
{
    NIBBLER_COMPARE(DisplayText::modelState(nullptr), std::string("Not loaded"));
    ServerModel model;
    NIBBLER_COMPARE(DisplayText::modelState(&model), std::string("Not loaded"));
    model.state = ServerModel::State::Loading;
    NIBBLER_COMPARE(DisplayText::modelState(&model), std::string("Loading"));
    model.loadingSeconds = 5.5;
    model.loadEstimateSeconds = 10;
    NIBBLER_COMPARE(DisplayText::modelState(&model), std::string("Loading \xc2\xb7 55%"));
    // Longer than it was thought to take: not yet there.
    model.loadingSeconds = 20;
    NIBBLER_COMPARE(DisplayText::modelState(&model), std::string("Loading \xc2\xb7 99%"));
    model.state = ServerModel::State::Loaded;
    NIBBLER_COMPARE(DisplayText::modelState(&model), std::string("Loaded"));
}

NIBBLER_TEST_CASE(theModelJobInWords)
{
    ModelInstallProgress progress;
    NIBBLER_COMPARE(DisplayText::modelPhase(progress), std::string("Looking at the model's files"));
    NIBBLER_COMPARE(DisplayText::modelDetail(progress), std::string());
    NIBBLER_COMPARE(DisplayText::modelFraction(progress), -1.0);

    progress.phase = ModelInstallProgress::Phase::Downloading;
    progress.file = "model-00003-of-00009.safetensors";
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

    // At no known rate yet it says what it has.
    progress.phase = ModelInstallProgress::Phase::Checking;
    progress.bytesPerSecond = 0;
    progress.secondsLeft = -1;
    NIBBLER_COMPARE(DisplayText::modelPhase(progress), std::string("Checking the model's files"));
    NIBBLER_COMPARE(DisplayText::modelDetail(progress), std::string("12.0 GB of 48.0 GB"));

    progress.phase = ModelInstallProgress::Phase::Done;
    NIBBLER_COMPARE(DisplayText::modelFraction(progress), 1.0);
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

    // Nor can the kernels, until it is known which there are to get.
    progress.phase = PackageProgress::Phase::Kernels;
    NIBBLER_COMPARE(DisplayText::packagePhase(progress), std::string("Updating the models' kernels"));
    NIBBLER_COMPARE(DisplayText::packageDetail(progress), std::string());
    NIBBLER_COMPARE(DisplayText::packageFraction(progress), -1.0);
    progress.done = 1024 * 1024;
    progress.total = 2 * 1024 * 1024;
    NIBBLER_COMPARE(DisplayText::packageDetail(progress), std::string("1.00 MB of 2.00 MB"));
    NIBBLER_COMPARE(DisplayText::packageFraction(progress), 0.5);
}

NIBBLER_TEST_CASE(aKernelsInstallInWords)
{
    KernelProgress progress;
    NIBBLER_COMPARE(DisplayText::kernelFraction(progress), -1.0);
    progress.done = 1;
    progress.total = 4;
    NIBBLER_COMPARE(DisplayText::kernelPhase(progress), std::string("Downloading it"));
    NIBBLER_COMPARE(DisplayText::kernelFraction(progress), 0.25);
    // A server that sends more than it said.
    progress.done = 5;
    NIBBLER_COMPARE(DisplayText::kernelFraction(progress), 1.0);
    progress.phase = KernelProgress::Phase::Checking;
    NIBBLER_COMPARE(DisplayText::kernelPhase(progress), std::string("Checking the download"));
    progress.phase = KernelProgress::Phase::Waiting;
    NIBBLER_COMPARE(DisplayText::kernelPhase(progress), std::string("Waiting for the server to stop"));
    progress.phase = KernelProgress::Phase::Placing;
    NIBBLER_COMPARE(DisplayText::kernelPhase(progress), std::string("Installing it"));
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

// What became of the conversations kept, on one line.
NIBBLER_TEST_CASE(theCacheCountsOnOneLine)
{
    CacheCounts c;
    c.conversations = 6;
    c.lookups = 1200;
    c.hits = 1199;
    c.tokensReused = 4567890;
    c.evictions = 12;
    NIBBLER_COMPARE(DisplayText::cacheCounts(c),
                    std::string("1,199 of 1,200 requests resumed (99 %) \xc2\xb7 4,567,890 prompt tokens reused "
                                "\xc2\xb7 12 conversations evicted"));
    // One of each: no plural.
    NIBBLER_COMPARE(DisplayText::cacheCounts({ 1, 1, 1, 1, 1 }),
                    std::string("1 of 1 request resumed (100 %) \xc2\xb7 1 prompt token reused "
                                "\xc2\xb7 1 conversation evicted"));
    // A server just started.
    NIBBLER_COMPARE(DisplayText::cacheCounts({}),
                    std::string("No requests yet \xc2\xb7 0 prompt tokens reused \xc2\xb7 0 conversations evicted"));
    // More hits than lookups (counters read between two updates): 100 %.
    NIBBLER_VERIFY(DisplayText::cacheCounts({ 0, 2, 3, 0, 0 }).starts_with("3 of 2 requests resumed (100 %)"));
}
