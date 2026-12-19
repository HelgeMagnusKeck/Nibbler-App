#define NIBBLER_TEST_SUITE "TestSha256"
#include "NibblerTest.h"
#include "TempDir.h"

#include "core/utils/Paths.h"
#include "core/utils/Sha256.h"
#include "core/utils/WideString.h"
#include "server/ConsoleProgram.h"

#include <cstdlib>
#include <string>

using namespace nibbler;
using nibbler::test::TempDir;

// The digests FIPS 180-2 gives for its examples.
NIBBLER_TEST_CASE(knownDigests)
{
    NIBBLER_COMPARE(Sha256::hex("", 0),
                    std::string("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
    NIBBLER_COMPARE(Sha256::hex("abc", 3),
                    std::string("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    const std::string two = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    NIBBLER_COMPARE(Sha256::hex(two.data(), two.size()),
                    std::string("248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"));
    const std::string four =
        "abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmnoijklmnopjklmnopqklmnopqrlmnopqrs"
        "mnopqrstnopqrstu";
    NIBBLER_COMPARE(Sha256::hex(four.data(), four.size()),
                    std::string("cf5b16a778af8380036ce59e7b0492370b249b11e8f07a51afac45037afee9d1"));
    const std::string million(1000000, 'a');
    NIBBLER_COMPARE(Sha256::hex(million.data(), million.size()),
                    std::string("cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"));
}

// Every length around the 64-byte blocks and their padding, whole and fed
// one byte at a time, gives one digest.
NIBBLER_TEST_CASE(blockBoundaries)
{
    std::string data;
    for (int length = 0; length <= 200; ++length) {
        NIBBLER_DATA_ROW(std::to_string(length));
        Sha256 hash;
        for (const char c : data)
            hash.update(&c, 1);
        NIBBLER_COMPARE(hash.finishHex(), Sha256::hex(data.data(), data.size()));
        data += static_cast<char>('A' + length % 53);
    }
}

#ifndef _WIN32
// The processor's SHA-256 instructions and the plain rounds give the same
// digests: this test again, in a process forced to the plain rounds.
NIBBLER_TEST_CASE(plainRoundsAgree)
{
    if (const char* forced = std::getenv("NIBBLER_SHA256_PORTABLE"); forced && std::string(forced) == "1") {
        std::cout << "   (the plain rounds)\n";
        return;
    }
    setenv("NIBBLER_SHA256_PORTABLE", "1", 1);
    ConsoleProgram::Options options;
    options.timeoutMs = 60000;
    options.captureErrors = true;
    const ConsoleProgram::Result child = ConsoleProgram::run("/proc/self/exe", {}, options);
    unsetenv("NIBBLER_SHA256_PORTABLE");
    NIBBLER_VERIFY(child.started);
    NIBBLER_VERIFY(child.ok());
    NIBBLER_VERIFY(child.output.find("(the plain rounds)") != std::string::npos);
    if (!child.ok())
        std::cout << child.output;
}
#endif

// Fed in pieces, the same digest; and the object starts over after it.
NIBBLER_TEST_CASE(piecesAndReuse)
{
    Sha256 hash;
    NIBBLER_VERIFY(hash.isValid());
    hash.update("a", 1);
    hash.update("bc", 2);
    const std::string first = hash.finishHex();
    NIBBLER_COMPARE(first, Sha256::hex("abc", 3));
    hash.update("abc", 3);
    NIBBLER_COMPARE(hash.finishHex(), first);

    hash.update("junk", 4);
    hash.reset();
    hash.update("abc", 3);
    NIBBLER_COMPARE(hash.finishHex(), first);
}

// A file, whole or its first bytes, with progress; a missing one gives
// nothing; a cancelled read gives nothing.
NIBBLER_TEST_CASE(files)
{
    TempDir dir("nibbler-sha");
    // A name past ASCII: the path goes through the wide API.
    const std::string path = Paths::fromFsPath(Paths::toFsPath(dir.path())) + "/Modell \xc3\xa4.bin";
    std::string data(40u << 20, '\0');
    for (size_t i = 0; i < data.size(); ++i)
        data[i] = static_cast<char>(i * 7);
    std::FILE* f = Paths::openFile(path, "wb");
    NIBBLER_VERIFY(f != nullptr);
    std::fwrite(data.data(), 1, data.size(), f);
    std::fclose(f);

    int64_t lastDone = 0;
    int64_t lastTotal = 0;
    int reports = 0;
    Sha256::FileOptions options;
    options.progress = [&](int64_t done, int64_t total) {
        lastDone = done;
        lastTotal = total;
        ++reports;
    };
    const auto whole = Sha256::ofFile(path, options);
    NIBBLER_VERIFY(whole.has_value());
    NIBBLER_COMPARE(*whole, Sha256::hex(data.data(), data.size()));
    NIBBLER_COMPARE(lastDone, static_cast<int64_t>(data.size()));
    NIBBLER_COMPARE(lastTotal, static_cast<int64_t>(data.size()));
    NIBBLER_VERIFY(reports >= 2);

    Sha256::FileOptions head;
    head.limit = 1000;
    // Kept in a local: the macro binds a reference, which into a temporary
    // optional would dangle.
    const auto first = Sha256::ofFile(path, head);
    NIBBLER_VERIFY(first.has_value());
    NIBBLER_COMPARE(*first, Sha256::hex(data.data(), 1000));

    NIBBLER_VERIFY(!Sha256::ofFile(dir.filePath("missing.bin")).has_value());

    Sha256::FileOptions stop;
    stop.cancelled = [] { return true; };
    NIBBLER_VERIFY(!Sha256::ofFile(path, stop).has_value());
}

NIBBLER_TEST_CASE(wideStrings)
{
    const std::string text = "Gr\xc3\xbc\xc3\x9f" "e \xe6\x97\xa5\xe6\x9c\xac";
    NIBBLER_COMPARE(fromWide(toWide(text)), text);
    NIBBLER_VERIFY(toWide("").empty());
    NIBBLER_COMPARE(toWide("abc"), std::wstring(L"abc"));
}
