#pragma once

// The unit-test harness for this application.
//
// A third-party framework would be the only dependency in the tree that is
// not the Windows SDK or something under third_party/, so the tests run
// on this instead: a header with registration macros, assertion macros and
// a main().
//
// A test file looks like this:
//
//     #include "NibblerTest.h"
//
//     NIBBLER_INIT_TEST_CASE() { ... }        // once, before the first case
//     NIBBLER_INIT() { ... }                  // before each case
//     NIBBLER_CLEANUP() { ... }               // after each case
//     NIBBLER_CLEANUP_TEST_CASE() { ... }     // once, after the last case
//
//     NIBBLER_TEST_CASE(aThingHolds)
//     {
//         NIBBLER_COMPARE(answer(), 42);
//         NIBBLER_VERIFY(answer() > 0);
//     }
//
// Cases run in the order they are written. A failing assertion prints the
// file, the line and both values, and leaves the rest of that case
// unrun, so a case that has failed once does not then bury the report
// under its own follow-on damage.
//
// Data-driven cases keep their rows: write the per-row checks in their
// own function, say NIBBLER_DATA_ROW("the row's name") at the top of it,
// and call it in a loop. A failing row then names itself and the rows
// after it still run.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <sstream>
#include <string>
#include <system_error>
#include <type_traits>
#include <vector>

namespace nibbler::test {

// ---------------------------------------------------------------------
// Rendering a value for the failure report
// ---------------------------------------------------------------------

template <typename T, typename = void>
struct HasStreamOutput : std::false_type {};

template <typename T>
struct HasStreamOutput<T, std::void_t<decltype(std::declval<std::ostream&>()
                                               << std::declval<const T&>())>> : std::true_type {};

template <typename T>
struct IsVectorLike : std::false_type {};

template <typename T, typename A>
struct IsVectorLike<std::vector<T, A>> : std::true_type {};

template <typename T>
std::string toText(const T& value);

inline std::string toText(bool value)
{
    return value ? "true" : "false";
}

inline std::string toText(double value)
{
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.17g", value);
    return buffer;
}

inline std::string toText(float value)
{
    return toText(static_cast<double>(value));
}

inline std::string toText(const std::string& value)
{
    return '"' + value + '"';
}

inline std::string toText(const char* value)
{
    return value ? '"' + std::string(value) + '"' : std::string("(null)");
}

template <typename T>
std::string toText(const T& value)
{
    if constexpr (IsVectorLike<T>::value) {
        std::string out = "(";
        for (size_t i = 0; i < value.size(); ++i) {
            if (i > 0)
                out += ", ";
            out += toText(value[i]);
        }
        return out + ")";
    } else if constexpr (std::is_enum_v<T>) {
        return std::to_string(static_cast<long long>(value));
    } else if constexpr (HasStreamOutput<T>::value) {
        std::ostringstream stream;
        stream << value;
        return stream.str();
    } else {
        return "<value>";
    }
}

// ---------------------------------------------------------------------
// Comparison
//
// Floating point is compared relatively, to twelve digits, with zero its
// own case: a computed value equals the one written in the test when the
// two differ only by rounding.
// ---------------------------------------------------------------------

inline bool fuzzyIsNull(double value)
{
    return std::abs(value) <= 0.000000000001;
}

inline bool fuzzyCompare(double left, double right)
{
    return std::abs(left - right) * 1000000000000.0
           <= std::min(std::abs(left), std::abs(right));
}

inline bool compareValues(double left, double right)
{
    if (std::isnan(left) || std::isnan(right))
        return std::isnan(left) && std::isnan(right);
    if (std::isinf(left) || std::isinf(right))
        return left == right;
    if (fuzzyIsNull(left) || fuzzyIsNull(right))
        return fuzzyIsNull(left) && fuzzyIsNull(right);
    return fuzzyCompare(left, right);
}

inline bool compareValues(float left, float right)
{
    return compareValues(static_cast<double>(left), static_cast<double>(right));
}

inline bool compareValues(const char* left, const char* right)
{
    return left && right ? std::strcmp(left, right) == 0 : left == right;
}

inline bool compareValues(const std::string& left, const char* right)
{
    return right && left == right;
}

inline bool compareValues(const char* left, const std::string& right)
{
    return left && right == left;
}

template <typename Left, typename Right>
bool compareValues(const Left& left, const Right& right)
{
    if constexpr (std::is_floating_point_v<Left> || std::is_floating_point_v<Right>) {
        return compareValues(static_cast<double>(left), static_cast<double>(right));
    } else {
        return left == right;
    }
}

// ---------------------------------------------------------------------
// The run
// ---------------------------------------------------------------------

using Body = void (*)();

struct Case {
    const char* name;
    Body body;
};

inline std::vector<Case>& cases()
{
    static std::vector<Case> registered;
    return registered;
}

inline Body& initAllHook()
{
    static Body hook = nullptr;
    return hook;
}

inline Body& cleanupAllHook()
{
    static Body hook = nullptr;
    return hook;
}

inline Body& initEachHook()
{
    static Body hook = nullptr;
    return hook;
}

inline Body& cleanupEachHook()
{
    static Body hook = nullptr;
    return hook;
}

// Failures counted against the case being run.
inline int& caseFailures()
{
    static int failures = 0;
    return failures;
}

// Set when the running case gave up on itself (NIBBLER_SKIP). Empty means
// it ran.
inline std::string& caseSkipped()
{
    static std::string reason;
    return reason;
}

// The data row being checked, named in the failure report.
inline std::string& currentRow()
{
    static std::string row;
    return row;
}

struct Registrar {
    Registrar(const char* name, Body body) { cases().push_back({ name, body }); }
};

enum class Hook { InitAll, CleanupAll, InitEach, CleanupEach };

struct HookRegistrar {
    HookRegistrar(Hook which, Body body)
    {
        switch (which) {
        case Hook::InitAll:     initAllHook() = body; break;
        case Hook::CleanupAll:  cleanupAllHook() = body; break;
        case Hook::InitEach:    initEachHook() = body; break;
        case Hook::CleanupEach: cleanupEachHook() = body; break;
        }
    }
};

// Names the data row the checks below it belong to, and takes the name
// back off when the row's function returns.
class RowScope
{
public:
    explicit RowScope(std::string name) : m_previous(currentRow())
    {
        currentRow() = std::move(name);
    }
    ~RowScope() { currentRow() = m_previous; }

    RowScope(const RowScope&) = delete;
    RowScope& operator=(const RowScope&) = delete;

private:
    std::string m_previous;
};

inline void reportHeader(const char* file, int line)
{
    ++caseFailures();
    if (!currentRow().empty())
        std::cout << "   Row      : " << currentRow() << '\n';
    std::cout << "   Loc      : [" << file << '(' << line << ")]\n";
}

inline void reportCompare(const char* file, int line, const char* actualText,
                          const char* expectedText, const std::string& actual,
                          const std::string& expected)
{
    std::cout << "FAIL!  : compared values are not the same\n"
              << "   Actual   (" << actualText << "): " << actual << '\n'
              << "   Expected (" << expectedText << "): " << expected << '\n';
    reportHeader(file, line);
}

inline void reportVerify(const char* file, int line, const char* expression)
{
    std::cout << "FAIL!  : '" << expression << "' returned false\n";
    reportHeader(file, line);
}

// A case that cannot say anything where it is running -- a session whose
// DWM will not cloak a window, a system code page that spells every name
// as UTF-8 does. Neither a pass nor a failure.
inline void reportSkip(const char* file, int line, const std::string& reason)
{
    caseSkipped() = reason;
    std::cout << "SKIP   : " << reason << '\n'
              << "   Loc      : [" << file << '(' << line << ")]\n";
}

inline void reportFailure(const char* file, int line, const std::string& message)
{
    std::cout << "FAIL!  : " << message << '\n';
    reportHeader(file, line);
}

inline void reportOutcome(const char* suite, const char* name, bool quietWhenPassing,
                          int& passed, int& failed, int& skipped)
{
    if (caseFailures() == 0 && !caseSkipped().empty()) {
        std::cout << "SKIPPED: " << suite << "::" << name << "()" << '\n';
        ++skipped;
        return;
    }
    if (caseFailures() == 0) {
        if (!quietWhenPassing) {
            std::cout << "PASS   : " << suite << "::" << name << "()" << '\n';
            ++passed;
        }
        return;
    }
    std::cout << "FAILED : " << suite << "::" << name << "() -- " << caseFailures()
              << (caseFailures() == 1 ? " failure" : " failures") << '\n';
    ++failed;
}

// A folder of the run's own in place of the user's application data
// folder, which holds the settings database, the log level and the logs,
// and of the server's default folder; removed with the object. Paths follows NIBBLER_APP_DATA
// (core/utils/Paths.h), so whatever a case writes there -- the log level
// set, the settings started -- stays out of the profile of whoever runs
// the tests.
class ScratchProfile
{
public:
    explicit ScratchProfile(const char* suite)
    {
        // The random suffix keeps two binaries running at once apart, as
        // TempDir's does; the suite's name says whose a folder a crash left
        // behind is.
        static std::mt19937_64 generator{ std::random_device{}() };

        std::error_code error;
        const std::filesystem::path base = std::filesystem::temp_directory_path(error);
        if (error)
            return;
        for (int attempt = 0; attempt < 32 && m_root.empty(); ++attempt) {
            const std::filesystem::path candidate =
                base / ("nibbler-profile-" + std::string(suite) + '-' + std::to_string(generator()));
            if (std::filesystem::create_directory(candidate, error))
                m_root = candidate;
        }
        // The server's default folder as well: a controller with no folder
        // chosen asks the server there what it takes (nibbler.exe --help),
        // and a test never runs the real one. And a list of kernels with
        // none in it: a test never asks for the published one.
        if (!m_root.empty())
            m_ready = point("NIBBLER_APP_DATA", m_root / "AppData")
                   && point("NIBBLER_SERVER_ROOT", m_root / "Server")
                   && point("NIBBLER_START_MENU", m_root / "Shortcuts")
                   && point("NIBBLER_KERNEL_LIST", m_root / "kernels.json")
                   && static_cast<bool>(std::ofstream(m_root / "kernels.json") << "{\"format\": 1, \"kernels\": []}");
    }

    ~ScratchProfile()
    {
        if (m_root.empty())
            return;
        std::error_code error;
        std::filesystem::remove_all(m_root, error);
    }

    ScratchProfile(const ScratchProfile&) = delete;
    ScratchProfile& operator=(const ScratchProfile&) = delete;

    bool isReady() const { return m_ready; }

private:
    static bool point(const char* name, const std::filesystem::path& folder)
    {
#ifdef _WIN32
        // Wide, as Paths reads it back.
        const std::wstring wideName(name, name + std::strlen(name));
        return _wputenv_s(wideName.c_str(), folder.wstring().c_str()) == 0;
#else
        return ::setenv(name, folder.c_str(), 1) == 0;
#endif
    }

    std::filesystem::path m_root;
    bool m_ready = false;
};

// Runs one of the fixture hooks under the same failure accounting as a
// case, so an assertion made in initTestCase is not lost. A passing hook
// says nothing -- it is not a case, and the report should read like the
// list of cases it is.
inline bool runHook(const char* suite, const char* name, Body hook, int& passed, int& failed,
                    int& skipped)
{
    if (!hook)
        return true;
    caseFailures() = 0;
    caseSkipped().clear();
    currentRow().clear();
    hook();
    reportOutcome(suite, name, true, passed, failed, skipped);
    return caseFailures() == 0;
}

inline int runAll(const char* suite, int argc, char** argv)
{
    // One argument selects a single case: `tst_x someCase`.
    const char* only = argc > 1 ? argv[1] : nullptr;

    // Unbuffered, so a case that crashes still leaves behind the report
    // of everything that ran before it.
    std::cout << std::unitbuf;

    std::cout << "********* Start testing of " << suite << " *********" << '\n';

    int passed = 0;
    int failed = 0;
    int skipped = 0;

    // Before anything can write to the user's folders; a run that cannot
    // have folders of its own does not run at all.
    const ScratchProfile profile(suite);
    if (!profile.isReady()) {
        std::cout << "FAIL!  : no folders of the run's own to stand in for the user's" << '\n';
        std::cout << "Totals: 0 passed, 1 failed, 0 skipped" << '\n';
        std::cout << "********* Finished testing of " << suite << " *********" << '\n';
        return 1;
    }

    // A fixture that could not be built fails the run there and then:
    // every case after it would fail for the one reason, and the report
    // would bury it.
    if (!runHook(suite, "initTestCase", initAllHook(), passed, failed, skipped)) {
        std::cout << "Totals: " << passed << " passed, " << failed << " failed, " << skipped
                  << " skipped" << '\n';
        std::cout << "********* Finished testing of " << suite << " *********" << '\n';
        return 1;
    }
    // NIBBLER_SKIP in the fixture: the suite has nothing to say here.
    if (!caseSkipped().empty()) {
        std::cout << "Totals: 0 passed, 0 failed, " << cases().size() << " skipped" << '\n';
        std::cout << "********* Finished testing of " << suite << " *********" << '\n';
        return 0;
    }

    for (const Case& test : cases()) {
        if (only && std::strcmp(only, test.name) != 0)
            continue;

        caseFailures() = 0;
        caseSkipped().clear();
        currentRow().clear();

        if (Body hook = initEachHook())
            hook();
        test.body();
        if (Body hook = cleanupEachHook())
            hook();

        reportOutcome(suite, test.name, false, passed, failed, skipped);
    }

    runHook(suite, "cleanupTestCase", cleanupAllHook(), passed, failed, skipped);

    std::cout << "Totals: " << passed << " passed, " << failed << " failed, " << skipped
              << " skipped" << '\n';
    std::cout << "********* Finished testing of " << suite << " *********" << '\n';
    return failed == 0 ? 0 : 1;
}

} // namespace nibbler::test

// ---------------------------------------------------------------------
// The macros
// ---------------------------------------------------------------------

#define NIBBLER_TEST_CASE(name)                                                                  \
    static void name();                                                                        \
    static const ::nibbler::test::Registrar nibbler_test_registrar_##name(#name, &name);           \
    static void name()

#define NIBBLER_INIT_TEST_CASE()                                                                 \
    static void nibblerInitTestCase();                                                           \
    static const ::nibbler::test::HookRegistrar nibbler_test_init_all_(                            \
        ::nibbler::test::Hook::InitAll, &nibblerInitTestCase);                                     \
    static void nibblerInitTestCase()

#define NIBBLER_CLEANUP_TEST_CASE()                                                              \
    static void nibblerCleanupTestCase();                                                        \
    static const ::nibbler::test::HookRegistrar nibbler_test_cleanup_all_(                         \
        ::nibbler::test::Hook::CleanupAll, &nibblerCleanupTestCase);                               \
    static void nibblerCleanupTestCase()

#define NIBBLER_INIT()                                                                           \
    static void nibblerInitEachCase();                                                           \
    static const ::nibbler::test::HookRegistrar nibbler_test_init_each_(                           \
        ::nibbler::test::Hook::InitEach, &nibblerInitEachCase);                                    \
    static void nibblerInitEachCase()

// Runs after each case, whether it passed or not. An assertion made here
// counts against the case that just ran.
#define NIBBLER_CLEANUP()                                                                        \
    static void nibblerCleanupEachCase();                                                        \
    static const ::nibbler::test::HookRegistrar nibbler_test_cleanup_each_(                        \
        ::nibbler::test::Hook::CleanupEach, &nibblerCleanupEachCase);                              \
    static void nibblerCleanupEachCase()

// Names the data row the enclosing function checks.
#define NIBBLER_DATA_ROW(name) const ::nibbler::test::RowScope nibbler_test_row_(name)

#define NIBBLER_VERIFY(expression)                                                               \
    do {                                                                                       \
        if (!(expression)) {                                                                   \
            ::nibbler::test::reportVerify(__FILE__, __LINE__, #expression);                      \
            return;                                                                            \
        }                                                                                      \
    } while (false)

#define NIBBLER_COMPARE(actualExpression, expectedExpression)                                    \
    do {                                                                                       \
        const auto& nibbler_test_actual_ = (actualExpression);                                   \
        const auto& nibbler_test_expected_ = (expectedExpression);                               \
        if (!::nibbler::test::compareValues(nibbler_test_actual_, nibbler_test_expected_)) {         \
            ::nibbler::test::reportCompare(__FILE__, __LINE__, #actualExpression,                \
                                         #expectedExpression,                                  \
                                         ::nibbler::test::toText(nibbler_test_actual_),            \
                                         ::nibbler::test::toText(nibbler_test_expected_));         \
            return;                                                                            \
        }                                                                                      \
    } while (false)

// Gives up on the rest of the case without failing it. For a case that
// cannot say anything where it is running, not one that is merely
// inconvenient.
#define NIBBLER_SKIP(reason)                                                                     \
    do {                                                                                       \
        ::nibbler::test::reportSkip(__FILE__, __LINE__, (reason));                               \
        return;                                                                                \
    } while (false)

// A failure the case decided on itself, with its own wording.
#define NIBBLER_FAIL(message)                                                                    \
    do {                                                                                       \
        ::nibbler::test::reportFailure(__FILE__, __LINE__, (message));                           \
        return;                                                                                \
    } while (false)

// The suite's name, as the report writes it. Defined by the test file
// before including this header; "nibbler" otherwise.
#ifndef NIBBLER_TEST_SUITE
#define NIBBLER_TEST_SUITE "nibbler"
#endif

int main(int argc, char** argv)
{
#ifdef _WIN32
    // A failed assertion ends the run, instead of waiting for a click or for
    // Windows' error reporting.
    _set_error_mode(_OUT_TO_STDERR);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
    return ::nibbler::test::runAll(NIBBLER_TEST_SUITE, argc, argv);
}
