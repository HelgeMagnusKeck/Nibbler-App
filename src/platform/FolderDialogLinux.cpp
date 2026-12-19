// Picking a folder or a file on Linux: the desktop's own file chooser,
// asked through xdg-desktop-portal, or zenity or kdialog where no portal
// is on the bus -- see FolderDialog.h.
#include "FolderDialog.h"

#include "core/logging/LogCategories.h"
#include "ui/Window.h"

#include <dbus/dbus.h>

#include <cctype>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <linux/close_range.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

namespace nibbler::FolderDialog {

std::string normalise(const std::string& path)
{
    // The same form as on Windows, which the tests hold it to: what the
    // choosers hand back here has forward slashes already, and at most a
    // trailing one.
    std::string out = path;
    std::replace(out.begin(), out.end(), '\\', '/');
    while (out.size() > 1 && out.back() == '/' && !(out.size() == 3 && out[1] == ':'))
        out.pop_back();
    return out;
}

namespace {

namespace fs = std::filesystem;

// What was asked for, the same whichever chooser shows it.
struct Request {
    bool folder = true;
    std::string title;
    // The folder to open in, and for a file the one to have chosen.
    std::string startFolder;
    std::string startFile;
    std::string typeName;
    std::string pattern;
    // "x11:<window id>" for the portal; empty without an owner.
    std::string parent;
    unsigned long parentId = 0;
};

// What a chooser made of it: a path, cancelled, or no chooser there.
struct Answer {
    enum class Kind { Chosen, Cancelled, Unavailable } kind = Kind::Unavailable;
    std::string path;
};

bool isDirectory(const std::string& path)
{
    std::error_code error;
    return !path.empty() && fs::is_directory(fs::path(path), error);
}

bool isFile(const std::string& path)
{
    std::error_code error;
    return !path.empty() && fs::is_regular_file(fs::path(path), error);
}

// "file:///home/me/My%20Models" as the path it names. Empty for anything
// but a local file.
std::string pathFromUri(const std::string& uri)
{
    const std::string scheme = "file://";
    if (uri.compare(0, scheme.size(), scheme) != 0)
        return {};
    // Past an authority, which for a local file is empty or "localhost".
    const size_t start = uri.find('/', scheme.size());
    if (start == std::string::npos)
        return {};
    std::string out;
    for (size_t i = start; i < uri.size(); ++i) {
        const char c = uri[i];
        if (c == '%' && i + 2 < uri.size() && std::isxdigit(static_cast<unsigned char>(uri[i + 1]))
            && std::isxdigit(static_cast<unsigned char>(uri[i + 2]))) {
            out.push_back(static_cast<char>(std::stoi(uri.substr(i + 1, 2), nullptr, 16)));
            i += 2;
        } else {
            out.push_back(c);
        }
    }
    return out;
}

// ---------------------------------------------------------------------
// xdg-desktop-portal
// ---------------------------------------------------------------------

constexpr const char* kPortalName = "org.freedesktop.portal.Desktop";
constexpr const char* kPortalPath = "/org/freedesktop/portal/desktop";
constexpr const char* kChooserInterface = "org.freedesktop.portal.FileChooser";
// Long enough for the portal to be started by the bus on the first ask.
constexpr int kCallTimeoutMs = 25000;

void appendString(DBusMessageIter* iter, const std::string& text)
{
    const char* value = text.c_str();
    dbus_message_iter_append_basic(iter, DBUS_TYPE_STRING, &value);
}

template <typename Write>
void appendOption(DBusMessageIter* dict, const char* key, const char* signature, Write value)
{
    DBusMessageIter entry, variant;
    dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, nullptr, &entry);
    dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key);
    dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, signature, &variant);
    value(&variant);
    dbus_message_iter_close_container(&entry, &variant);
    dbus_message_iter_close_container(dict, &entry);
}

void appendBool(DBusMessageIter* iter, bool on)
{
    const dbus_bool_t value = on ? TRUE : FALSE;
    dbus_message_iter_append_basic(iter, DBUS_TYPE_BOOLEAN, &value);
}

// (sa(us)): a filter by its name and one glob.
void appendFilter(DBusMessageIter* iter, const std::string& name, const std::string& glob)
{
    DBusMessageIter filter, patterns, pattern;
    dbus_message_iter_open_container(iter, DBUS_TYPE_STRUCT, nullptr, &filter);
    appendString(&filter, name);
    dbus_message_iter_open_container(&filter, DBUS_TYPE_ARRAY, "(us)", &patterns);
    dbus_message_iter_open_container(&patterns, DBUS_TYPE_STRUCT, nullptr, &pattern);
    const uint32_t isGlob = 0;
    dbus_message_iter_append_basic(&pattern, DBUS_TYPE_UINT32, &isGlob);
    appendString(&pattern, glob);
    dbus_message_iter_close_container(&patterns, &pattern);
    dbus_message_iter_close_container(&filter, &patterns);
    dbus_message_iter_close_container(iter, &filter);
}

// The object path the portal answers on for `token`: its documented form,
// from the caller's unique name, so the match is in place before the call
// that could answer at once.
std::string requestPath(const char* uniqueName, const std::string& token)
{
    std::string sender = uniqueName ? uniqueName : "";
    if (!sender.empty() && sender[0] == ':')
        sender.erase(0, 1);
    std::replace(sender.begin(), sender.end(), '.', '_');
    return "/org/freedesktop/portal/desktop/request/" + sender + "/" + token;
}

std::string responseMatch(const std::string& path)
{
    return "type='signal',interface='org.freedesktop.portal.Request',member='Response',path='" + path + "'";
}

// The first URI of a Response's results, as a path.
std::string chosenPath(DBusMessage* response)
{
    DBusMessageIter args, results;
    if (!dbus_message_iter_init(response, &args) || !dbus_message_iter_next(&args)
        || dbus_message_iter_get_arg_type(&args) != DBUS_TYPE_ARRAY)
        return {};
    dbus_message_iter_recurse(&args, &results);
    while (dbus_message_iter_get_arg_type(&results) == DBUS_TYPE_DICT_ENTRY) {
        DBusMessageIter entry, variant, uris;
        dbus_message_iter_recurse(&results, &entry);
        const char* key = nullptr;
        dbus_message_iter_get_basic(&entry, &key);
        dbus_message_iter_next(&entry);
        dbus_message_iter_recurse(&entry, &variant);
        if (key && std::strcmp(key, "uris") == 0
            && dbus_message_iter_get_arg_type(&variant) == DBUS_TYPE_ARRAY) {
            dbus_message_iter_recurse(&variant, &uris);
            if (dbus_message_iter_get_arg_type(&uris) == DBUS_TYPE_STRING) {
                const char* uri = nullptr;
                dbus_message_iter_get_basic(&uris, &uri);
                return uri ? pathFromUri(uri) : std::string();
            }
        }
        dbus_message_iter_next(&results);
    }
    return {};
}

Answer askPortal(const Request& request)
{
    DBusError error;
    dbus_error_init(&error);
    DBusConnection* connection = dbus_bus_get_private(DBUS_BUS_SESSION, &error);
    if (!connection) {
        dbus_error_free(&error);
        return {};
    }
    dbus_connection_set_exit_on_disconnect(connection, FALSE);
    const auto done = [connection](Answer answer) {
        dbus_connection_close(connection);
        dbus_connection_unref(connection);
        return answer;
    };

    static std::atomic<unsigned> counter { 0 };
    const std::string token = "nibbler" + std::to_string(::getpid()) + "_" + std::to_string(++counter);
    std::string handle = requestPath(dbus_bus_get_unique_name(connection), token);
    dbus_bus_add_match(connection, responseMatch(handle).c_str(), nullptr);

    DBusMessage* call = dbus_message_new_method_call(kPortalName, kPortalPath, kChooserInterface, "OpenFile");
    if (!call)
        return done({});
    DBusMessageIter iter, options;
    dbus_message_iter_init_append(call, &iter);
    appendString(&iter, request.parent);
    appendString(&iter, request.title);
    dbus_message_iter_open_container(&iter, DBUS_TYPE_ARRAY, "{sv}", &options);
    appendOption(&options, "handle_token", "s", [&](DBusMessageIter* v) { appendString(v, token); });
    appendOption(&options, "modal", "b", [](DBusMessageIter* v) { appendBool(v, true); });
    appendOption(&options, "multiple", "b", [](DBusMessageIter* v) { appendBool(v, false); });
    if (request.folder)
        appendOption(&options, "directory", "b", [](DBusMessageIter* v) { appendBool(v, true); });
    if (!request.startFolder.empty()) {
        // A byte string with its terminating NUL, as the portal takes paths.
        appendOption(&options, "current_folder", "ay", [&](DBusMessageIter* v) {
            DBusMessageIter bytes;
            dbus_message_iter_open_container(v, DBUS_TYPE_ARRAY, "y", &bytes);
            const unsigned char* data = reinterpret_cast<const unsigned char*>(request.startFolder.c_str());
            dbus_message_iter_append_fixed_array(&bytes, DBUS_TYPE_BYTE, &data,
                                                 static_cast<int>(request.startFolder.size() + 1));
            dbus_message_iter_close_container(v, &bytes);
        });
    }
    if (!request.folder && !request.pattern.empty()) {
        const std::string name = request.typeName.empty() ? request.pattern : request.typeName;
        appendOption(&options, "filters", "a(sa(us))", [&](DBusMessageIter* v) {
            DBusMessageIter filters;
            dbus_message_iter_open_container(v, DBUS_TYPE_ARRAY, "(sa(us))", &filters);
            appendFilter(&filters, name, request.pattern);
            appendFilter(&filters, "All files", "*");
            dbus_message_iter_close_container(v, &filters);
        });
        appendOption(&options, "current_filter", "(sa(us))",
                     [&](DBusMessageIter* v) { appendFilter(v, name, request.pattern); });
    }
    dbus_message_iter_close_container(&iter, &options);

    DBusMessage* reply = dbus_connection_send_with_reply_and_block(connection, call, kCallTimeoutMs, &error);
    dbus_message_unref(call);
    if (!reply) {
        // No portal on this bus, or none with a file chooser.
        logInfo(lcApp) << "no file chooser portal:" << (error.message ? error.message : "no answer");
        dbus_error_free(&error);
        return done({});
    }
    const char* given = nullptr;
    if (dbus_message_get_args(reply, nullptr, DBUS_TYPE_OBJECT_PATH, &given, DBUS_TYPE_INVALID) && given
        && handle != given) {
        // An older portal names the request its own way.
        handle = given;
        dbus_bus_add_match(connection, responseMatch(handle).c_str(), nullptr);
    }
    dbus_message_unref(reply);

    // Until the person is done: the chooser is modal to the window, and the
    // frames wait as they do for Windows' dialog.
    for (;;) {
        if (!dbus_connection_read_write(connection, 200))
            return done({});
        while (DBusMessage* message = dbus_connection_pop_message(connection)) {
            const bool response = dbus_message_is_signal(message, "org.freedesktop.portal.Request", "Response")
                && dbus_message_get_path(message) && handle == dbus_message_get_path(message);
            if (!response) {
                dbus_message_unref(message);
                continue;
            }
            uint32_t code = 2;
            DBusMessageIter args;
            if (dbus_message_iter_init(message, &args) && dbus_message_iter_get_arg_type(&args) == DBUS_TYPE_UINT32)
                dbus_message_iter_get_basic(&args, &code);
            Answer answer;
            answer.kind = Answer::Kind::Cancelled;
            // 0 is a choice; 1 cancelled; 2 ended otherwise.
            if (code == 0) {
                answer.path = chosenPath(message);
                if (!answer.path.empty())
                    answer.kind = Answer::Kind::Chosen;
            }
            dbus_message_unref(message);
            return done(answer);
        }
    }
}

// ---------------------------------------------------------------------
// zenity, kdialog
// ---------------------------------------------------------------------

// Runs `args` -- no shell, each argument as it is -- and reads what it
// writes. Unavailable where the program is not installed; else its
// output's first line, chosen on exit status 0, cancelled on any other.
Answer runChooser(const std::vector<std::string>& args)
{
    std::vector<char*> argv;
    for (const std::string& arg : args)
        argv.push_back(const_cast<char*>(arg.c_str()));
    argv.push_back(nullptr);

    int output[2];
    int report[2];
    if (::pipe2(output, O_CLOEXEC) != 0)
        return {};
    if (::pipe2(report, O_CLOEXEC) != 0) {
        ::close(output[0]);
        ::close(output[1]);
        return {};
    }
    const pid_t child = ::fork();
    if (child < 0) {
        for (const int fd : { output[0], output[1], report[0], report[1] })
            ::close(fd);
        return {};
    }
    if (child == 0) {
        ::dup2(output[1], STDOUT_FILENO);
        ::syscall(SYS_close_range, 3u, ~0u, CLOSE_RANGE_CLOEXEC);
        ::execvp(argv[0], argv.data());
        const int error = errno;
        [[maybe_unused]] const ssize_t written = ::write(report[1], &error, sizeof(error));
        ::_exit(127);
    }
    ::close(output[1]);
    ::close(report[1]);

    std::string text;
    char buffer[4096];
    for (;;) {
        const ssize_t got = ::read(output[0], buffer, sizeof(buffer));
        if (got > 0)
            text.append(buffer, static_cast<size_t>(got));
        else if (got == 0 || errno != EINTR)
            break;
    }
    ::close(output[0]);
    int execError = 0;
    ssize_t reported = 0;
    do {
        reported = ::read(report[0], &execError, sizeof(execError));
    } while (reported < 0 && errno == EINTR);
    ::close(report[0]);
    int status = 0;
    while (::waitpid(child, &status, 0) < 0 && errno == EINTR) {
    }

    if (reported > 0)
        return {};
    Answer answer;
    answer.kind = Answer::Kind::Cancelled;
    if (WIFEXITED(status) && WEXITSTATUS(status) == 0) {
        const size_t end = text.find('\n');
        answer.path = text.substr(0, end);
        if (!answer.path.empty())
            answer.kind = Answer::Kind::Chosen;
    }
    return answer;
}

Answer askZenity(const Request& request)
{
    std::vector<std::string> args = { "zenity", "--file-selection" };
    if (request.folder)
        args.push_back("--directory");
    if (!request.title.empty())
        args.push_back("--title=" + request.title);
    // A trailing slash opens the folder itself rather than choosing it.
    if (!request.startFile.empty())
        args.push_back("--filename=" + request.startFile);
    else if (!request.startFolder.empty())
        args.push_back("--filename=" + request.startFolder + "/");
    if (!request.folder && !request.pattern.empty()) {
        const std::string name = request.typeName.empty() ? request.pattern : request.typeName;
        args.push_back("--file-filter=" + name + " | " + request.pattern);
        args.push_back("--file-filter=All files | *");
    }
    return runChooser(args);
}

Answer askKdialog(const Request& request)
{
    std::vector<std::string> args = { "kdialog" };
    if (request.parentId) {
        char id[32];
        std::snprintf(id, sizeof(id), "%lu", request.parentId);
        args.push_back("--attach");
        args.push_back(id);
    }
    const std::string start = !request.startFile.empty() ? request.startFile
                            : !request.startFolder.empty() ? request.startFolder
                                                           : std::string(".");
    if (request.folder) {
        args.push_back("--getexistingdirectory");
        args.push_back(start);
    } else {
        args.push_back("--getopenfilename");
        args.push_back(start);
        if (!request.pattern.empty())
            args.push_back(request.pattern + "|" + (request.typeName.empty() ? request.pattern : request.typeName));
    }
    if (!request.title.empty()) {
        args.push_back("--title");
        args.push_back(request.title);
    }
    return runChooser(args);
}

std::optional<std::string> ask(Request request, Window* owner)
{
    if (void* handle = owner ? owner->platformHandleRaw() : nullptr) {
        request.parentId = static_cast<unsigned long>(reinterpret_cast<uintptr_t>(handle));
        char parent[40];
        std::snprintf(parent, sizeof(parent), "x11:%lx", request.parentId);
        request.parent = parent;
    }
    for (Answer (*chooser)(const Request&) : { &askPortal, &askZenity, &askKdialog }) {
        const Answer answer = chooser(request);
        if (answer.kind == Answer::Kind::Unavailable)
            continue;
        if (answer.kind == Answer::Kind::Cancelled)
            return std::nullopt;
        return normalise(answer.path);
    }
    logWarning(lcApp) << "no file chooser: neither the desktop portal nor zenity or kdialog is there";
    return std::nullopt;
}

} // namespace

std::optional<std::string> pick(Window* owner, const std::string& title, const std::string& initialFolder)
{
    Request request;
    request.folder = true;
    request.title = title;
    const std::string start = normalise(initialFolder);
    if (isDirectory(start))
        request.startFolder = start;
    return ask(std::move(request), owner);
}

std::optional<std::string> pickFile(Window* owner, const std::string& title, const std::string& initialPath,
                                    const std::string& typeName, const std::string& pattern)
{
    Request request;
    request.folder = false;
    request.title = title;
    request.typeName = typeName;
    request.pattern = pattern;
    const std::string start = normalise(initialPath);
    if (isFile(start)) {
        request.startFile = start;
        const size_t slash = start.find_last_of('/');
        if (slash != std::string::npos)
            request.startFolder = slash == 0 ? std::string("/") : start.substr(0, slash);
    } else if (isDirectory(start)) {
        request.startFolder = start;
    }
    return ask(std::move(request), owner);
}

} // namespace nibbler::FolderDialog
