// The tray icon on Linux: a StatusNotifierItem on the session bus, with its
// menu as a com.canonical.dbusmenu -- see TrayIcon.h.
#include "TrayIcon.h"

#include "NativeAppIconLinux.h"
#include "core/MainThread.h"
#include "core/logging/LogCategories.h"

#include <dbus/dbus.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace nibbler {

namespace {

// The protocol's names: the item's own object and interface, the watcher
// the panel runs, and the menu's interface.
constexpr const char* kItemPath = "/StatusNotifierItem";
constexpr const char* kItemInterface = "org.kde.StatusNotifierItem";
constexpr const char* kWatcherName = "org.kde.StatusNotifierWatcher";
constexpr const char* kWatcherPath = "/StatusNotifierWatcher";
constexpr const char* kWatcherInterface = "org.kde.StatusNotifierWatcher";
constexpr const char* kMenuPath = "/MenuBar";
constexpr const char* kMenuInterface = "com.canonical.dbusmenu";
constexpr const char* kPropertiesInterface = "org.freedesktop.DBus.Properties";
constexpr const char* kIntrospectableInterface = "org.freedesktop.DBus.Introspectable";
constexpr const char* kNotificationsName = "org.freedesktop.Notifications";
constexpr const char* kNotificationsPath = "/org/freedesktop/Notifications";

// The menu's items by id; 0 is the root that holds them.
constexpr int32_t kOpenItem = 1;
constexpr int32_t kSeparatorItem = 2;
constexpr int32_t kQuitItem = 3;

// The sizes the panel picks from: it scales the nearest, so a few around
// the panel's usual 16 to 32 logical pixels at 100 % and 200 %.
constexpr int kPixmapSizes[] = { 16, 22, 24, 32, 48, 64 };

// White, as the glyphs on the dark panels GNOME and DGX OS have; and
// orange, Windows' colour for something asking to be seen, as the badge
// of an update waiting, and red as the square of a server that failed --
// the same as the Windows icon's.
constexpr unsigned kGlyphColor = 0xFFFFFF;
constexpr unsigned kAttentionColor = 0xF7630C;
constexpr unsigned kErrorColor = 0xE81123;

// How long a call to the watcher or the notification server may take:
// both answer at once when they are there.
constexpr int kCallTimeoutMs = 1000;
// How often the bus's thread looks at its stop flag between messages.
constexpr int kPollMs = 100;

constexpr const char* kItemIntrospection = R"xml(<!DOCTYPE node PUBLIC "-//freedesktop//DTD D-BUS Object Introspection 1.0//EN"
 "http://www.freedesktop.org/standards/dbus/1.0/introspect.dtd">
<node>
  <interface name="org.kde.StatusNotifierItem">
    <property name="Category" type="s" access="read"/>
    <property name="Id" type="s" access="read"/>
    <property name="Title" type="s" access="read"/>
    <property name="Status" type="s" access="read"/>
    <property name="WindowId" type="i" access="read"/>
    <property name="IconName" type="s" access="read"/>
    <property name="IconPixmap" type="a(iiay)" access="read"/>
    <property name="OverlayIconName" type="s" access="read"/>
    <property name="OverlayIconPixmap" type="a(iiay)" access="read"/>
    <property name="AttentionIconName" type="s" access="read"/>
    <property name="AttentionIconPixmap" type="a(iiay)" access="read"/>
    <property name="AttentionMovieName" type="s" access="read"/>
    <property name="ToolTip" type="(sa(iiay)ss)" access="read"/>
    <property name="ItemIsMenu" type="b" access="read"/>
    <property name="Menu" type="o" access="read"/>
    <method name="ContextMenu"><arg name="x" type="i" direction="in"/><arg name="y" type="i" direction="in"/></method>
    <method name="Activate"><arg name="x" type="i" direction="in"/><arg name="y" type="i" direction="in"/></method>
    <method name="SecondaryActivate"><arg name="x" type="i" direction="in"/><arg name="y" type="i" direction="in"/></method>
    <method name="Scroll"><arg name="delta" type="i" direction="in"/><arg name="orientation" type="s" direction="in"/></method>
    <signal name="NewTitle"/>
    <signal name="NewIcon"/>
    <signal name="NewAttentionIcon"/>
    <signal name="NewOverlayIcon"/>
    <signal name="NewToolTip"/>
    <signal name="NewStatus"><arg name="status" type="s"/></signal>
  </interface>
  <interface name="org.freedesktop.DBus.Properties">
    <method name="Get"><arg type="s" direction="in"/><arg type="s" direction="in"/><arg type="v" direction="out"/></method>
    <method name="GetAll"><arg type="s" direction="in"/><arg type="a{sv}" direction="out"/></method>
  </interface>
  <interface name="org.freedesktop.DBus.Introspectable">
    <method name="Introspect"><arg type="s" direction="out"/></method>
  </interface>
</node>
)xml";

constexpr const char* kMenuIntrospection = R"xml(<!DOCTYPE node PUBLIC "-//freedesktop//DTD D-BUS Object Introspection 1.0//EN"
 "http://www.freedesktop.org/standards/dbus/1.0/introspect.dtd">
<node>
  <interface name="com.canonical.dbusmenu">
    <property name="Version" type="u" access="read"/>
    <property name="TextDirection" type="s" access="read"/>
    <property name="Status" type="s" access="read"/>
    <property name="IconThemePath" type="as" access="read"/>
    <method name="GetLayout">
      <arg name="parentId" type="i" direction="in"/>
      <arg name="recursionDepth" type="i" direction="in"/>
      <arg name="propertyNames" type="as" direction="in"/>
      <arg name="revision" type="u" direction="out"/>
      <arg name="layout" type="(ia{sv}av)" direction="out"/>
    </method>
    <method name="GetGroupProperties">
      <arg name="ids" type="ai" direction="in"/>
      <arg name="propertyNames" type="as" direction="in"/>
      <arg name="properties" type="a(ia{sv})" direction="out"/>
    </method>
    <method name="GetProperty">
      <arg name="id" type="i" direction="in"/>
      <arg name="name" type="s" direction="in"/>
      <arg name="value" type="v" direction="out"/>
    </method>
    <method name="Event">
      <arg name="id" type="i" direction="in"/>
      <arg name="eventId" type="s" direction="in"/>
      <arg name="data" type="v" direction="in"/>
      <arg name="timestamp" type="u" direction="in"/>
    </method>
    <method name="EventGroup">
      <arg name="events" type="a(isvu)" direction="in"/>
      <arg name="idErrors" type="ai" direction="out"/>
    </method>
    <method name="AboutToShow">
      <arg name="id" type="i" direction="in"/>
      <arg name="needUpdate" type="b" direction="out"/>
    </method>
    <method name="AboutToShowGroup">
      <arg name="ids" type="ai" direction="in"/>
      <arg name="updatesNeeded" type="ai" direction="out"/>
      <arg name="idErrors" type="ai" direction="out"/>
    </method>
    <signal name="ItemsPropertiesUpdated">
      <arg type="a(ia{sv})"/>
      <arg type="a(ias)"/>
    </signal>
    <signal name="LayoutUpdated">
      <arg type="u"/>
      <arg type="i"/>
    </signal>
  </interface>
  <interface name="org.freedesktop.DBus.Properties">
    <method name="Get"><arg type="s" direction="in"/><arg type="s" direction="in"/><arg type="v" direction="out"/></method>
    <method name="GetAll"><arg type="s" direction="in"/><arg type="a{sv}" direction="out"/></method>
  </interface>
  <interface name="org.freedesktop.DBus.Introspectable">
    <method name="Introspect"><arg type="s" direction="out"/></method>
  </interface>
</node>
)xml";

// One size of the icon as the protocol carries it: ARGB32 in network byte
// order, row by row.
struct Pixmap {
    int size = 0;
    std::vector<unsigned char> argb;
};

std::vector<Pixmap> makePixmaps(TrayIcon::Mark mark)
{
    std::vector<Pixmap> out;
    for (const int size : kPixmapSizes) {
        NibblerLinux::IconPixels pixels;
        if (mark == TrayIcon::Mark::Error)
            pixels = NibblerLinux::applicationIconWithSquareBadge(kGlyphColor, kErrorColor, size);
        else if (mark == TrayIcon::Mark::Update)
            pixels = NibblerLinux::applicationIconWithBadge(kGlyphColor, kAttentionColor, size);
        else
            pixels = NibblerLinux::applicationIconIn(kGlyphColor, size);
        if (pixels.width <= 0 || pixels.height <= 0
            || pixels.rgba.size() != static_cast<size_t>(pixels.width) * pixels.height * 4)
            continue;
        Pixmap pixmap;
        pixmap.size = pixels.width;
        pixmap.argb.resize(pixels.rgba.size());
        for (size_t i = 0; i < pixels.rgba.size(); i += 4) {
            pixmap.argb[i] = pixels.rgba[i + 3];
            pixmap.argb[i + 1] = pixels.rgba[i];
            pixmap.argb[i + 2] = pixels.rgba[i + 1];
            pixmap.argb[i + 3] = pixels.rgba[i + 2];
        }
        out.push_back(std::move(pixmap));
    }
    return out;
}

// ---------------------------------------------------------------------
// Writing values
// ---------------------------------------------------------------------

void appendString(DBusMessageIter* iter, const std::string& text)
{
    const char* value = text.c_str();
    dbus_message_iter_append_basic(iter, DBUS_TYPE_STRING, &value);
}

void appendVariantString(DBusMessageIter* iter, const std::string& text)
{
    DBusMessageIter variant;
    dbus_message_iter_open_container(iter, DBUS_TYPE_VARIANT, "s", &variant);
    appendString(&variant, text);
    dbus_message_iter_close_container(iter, &variant);
}

void appendVariantBool(DBusMessageIter* iter, bool on)
{
    DBusMessageIter variant;
    const dbus_bool_t value = on ? TRUE : FALSE;
    dbus_message_iter_open_container(iter, DBUS_TYPE_VARIANT, "b", &variant);
    dbus_message_iter_append_basic(&variant, DBUS_TYPE_BOOLEAN, &value);
    dbus_message_iter_close_container(iter, &variant);
}

void appendVariantInt(DBusMessageIter* iter, int32_t number)
{
    DBusMessageIter variant;
    dbus_message_iter_open_container(iter, DBUS_TYPE_VARIANT, "i", &variant);
    dbus_message_iter_append_basic(&variant, DBUS_TYPE_INT32, &number);
    dbus_message_iter_close_container(iter, &variant);
}

void appendVariantUint(DBusMessageIter* iter, uint32_t number)
{
    DBusMessageIter variant;
    dbus_message_iter_open_container(iter, DBUS_TYPE_VARIANT, "u", &variant);
    dbus_message_iter_append_basic(&variant, DBUS_TYPE_UINT32, &number);
    dbus_message_iter_close_container(iter, &variant);
}

void appendVariantPath(DBusMessageIter* iter, const char* path)
{
    DBusMessageIter variant;
    dbus_message_iter_open_container(iter, DBUS_TYPE_VARIANT, "o", &variant);
    dbus_message_iter_append_basic(&variant, DBUS_TYPE_OBJECT_PATH, &path);
    dbus_message_iter_close_container(iter, &variant);
}

void appendVariantEmptyStrings(DBusMessageIter* iter)
{
    DBusMessageIter variant, array;
    dbus_message_iter_open_container(iter, DBUS_TYPE_VARIANT, "as", &variant);
    dbus_message_iter_open_container(&variant, DBUS_TYPE_ARRAY, "s", &array);
    dbus_message_iter_close_container(&variant, &array);
    dbus_message_iter_close_container(iter, &variant);
}

// a(iiay), the pixmaps given or none.
void appendPixmaps(DBusMessageIter* iter, const std::vector<Pixmap>& pixmaps)
{
    DBusMessageIter array;
    dbus_message_iter_open_container(iter, DBUS_TYPE_ARRAY, "(iiay)", &array);
    for (const Pixmap& pixmap : pixmaps) {
        DBusMessageIter entry, bytes;
        const int32_t side = pixmap.size;
        dbus_message_iter_open_container(&array, DBUS_TYPE_STRUCT, nullptr, &entry);
        dbus_message_iter_append_basic(&entry, DBUS_TYPE_INT32, &side);
        dbus_message_iter_append_basic(&entry, DBUS_TYPE_INT32, &side);
        dbus_message_iter_open_container(&entry, DBUS_TYPE_ARRAY, "y", &bytes);
        const unsigned char* data = pixmap.argb.data();
        dbus_message_iter_append_fixed_array(&bytes, DBUS_TYPE_BYTE, &data,
                                             static_cast<int>(pixmap.argb.size()));
        dbus_message_iter_close_container(&entry, &bytes);
        dbus_message_iter_close_container(&array, &entry);
    }
    dbus_message_iter_close_container(iter, &array);
}

void appendVariantPixmaps(DBusMessageIter* iter, const std::vector<Pixmap>& pixmaps)
{
    DBusMessageIter variant;
    dbus_message_iter_open_container(iter, DBUS_TYPE_VARIANT, "a(iiay)", &variant);
    appendPixmaps(&variant, pixmaps);
    dbus_message_iter_close_container(iter, &variant);
}

// One entry of an a{sv}: the key, then what `value` writes into the
// variant.
template <typename Write>
void appendEntry(DBusMessageIter* dict, const char* key, Write value)
{
    DBusMessageIter entry;
    dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, nullptr, &entry);
    dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key);
    value(&entry);
    dbus_message_iter_close_container(dict, &entry);
}

bool isMethod(DBusMessage* message, const char* interface, const char* member)
{
    return dbus_message_is_method_call(message, interface, member);
}

// Sends `reply` and lets it go. Null -- out of memory -- is let pass.
void sendReply(DBusConnection* connection, DBusMessage* reply)
{
    if (!reply)
        return;
    dbus_connection_send(connection, reply, nullptr);
    dbus_message_unref(reply);
}

void replyError(DBusConnection* connection, DBusMessage* message, const char* name, const char* text)
{
    sendReply(connection, dbus_message_new_error(message, name, text));
}

void replyIntrospection(DBusConnection* connection, DBusMessage* message, const char* xml)
{
    DBusMessage* reply = dbus_message_new_method_return(message);
    if (reply)
        dbus_message_append_args(reply, DBUS_TYPE_STRING, &xml, DBUS_TYPE_INVALID);
    sendReply(connection, reply);
}

// ---------------------------------------------------------------------
// The menu
// ---------------------------------------------------------------------

bool isMenuItem(int32_t id)
{
    return id == 0 || id == kOpenItem || id == kSeparatorItem || id == kQuitItem;
}

// The properties of item `id`, into the a{sv} `dict`.
void appendItemProperties(DBusMessageIter* dict, int32_t id)
{
    switch (id) {
    case 0:
        appendEntry(dict, "children-display", [](DBusMessageIter* e) { appendVariantString(e, "submenu"); });
        break;
    case kOpenItem:
        appendEntry(dict, "label", [](DBusMessageIter* e) { appendVariantString(e, "Open Nibbler"); });
        appendEntry(dict, "enabled", [](DBusMessageIter* e) { appendVariantBool(e, true); });
        appendEntry(dict, "visible", [](DBusMessageIter* e) { appendVariantBool(e, true); });
        break;
    case kSeparatorItem:
        appendEntry(dict, "type", [](DBusMessageIter* e) { appendVariantString(e, "separator"); });
        appendEntry(dict, "visible", [](DBusMessageIter* e) { appendVariantBool(e, true); });
        break;
    case kQuitItem:
        appendEntry(dict, "label", [](DBusMessageIter* e) { appendVariantString(e, "Quit Nibbler"); });
        appendEntry(dict, "enabled", [](DBusMessageIter* e) { appendVariantBool(e, true); });
        appendEntry(dict, "visible", [](DBusMessageIter* e) { appendVariantBool(e, true); });
        break;
    default:
        break;
    }
}

// (ia{sv}av): item `id`, and under the root its three items while `depth`
// allows (-1 is all).
void appendLayout(DBusMessageIter* iter, int32_t id, int32_t depth)
{
    DBusMessageIter item, properties, children;
    dbus_message_iter_open_container(iter, DBUS_TYPE_STRUCT, nullptr, &item);
    dbus_message_iter_append_basic(&item, DBUS_TYPE_INT32, &id);
    dbus_message_iter_open_container(&item, DBUS_TYPE_ARRAY, "{sv}", &properties);
    appendItemProperties(&properties, id);
    dbus_message_iter_close_container(&item, &properties);
    dbus_message_iter_open_container(&item, DBUS_TYPE_ARRAY, "v", &children);
    if (id == 0 && depth != 0) {
        for (const int32_t child : { kOpenItem, kSeparatorItem, kQuitItem }) {
            DBusMessageIter variant;
            dbus_message_iter_open_container(&children, DBUS_TYPE_VARIANT, "(ia{sv}av)", &variant);
            appendLayout(&variant, child, depth > 0 ? depth - 1 : depth);
            dbus_message_iter_close_container(&children, &variant);
        }
    }
    dbus_message_iter_close_container(&item, &children);
    dbus_message_iter_close_container(iter, &item);
}

// The int32s of an ai at `iter`.
std::vector<int32_t> readIds(DBusMessageIter* iter)
{
    std::vector<int32_t> ids;
    if (dbus_message_iter_get_arg_type(iter) != DBUS_TYPE_ARRAY)
        return ids;
    DBusMessageIter array;
    dbus_message_iter_recurse(iter, &array);
    while (dbus_message_iter_get_arg_type(&array) == DBUS_TYPE_INT32) {
        int32_t id = 0;
        dbus_message_iter_get_basic(&array, &id);
        ids.push_back(id);
        dbus_message_iter_next(&array);
    }
    return ids;
}

} // namespace

// ---------------------------------------------------------------------
// The bus
// ---------------------------------------------------------------------

struct TrayIcon::Bus {
    TrayIcon* icon = nullptr;
    DBusConnection* connection = nullptr;
    // org.kde.StatusNotifierItem-<pid>-1, which the watcher is given.
    std::string name;
    std::string title;
    std::vector<Pixmap> plain;
    std::vector<Pixmap> badged;
    std::vector<Pixmap> errored;

    std::thread thread;
    std::atomic<bool> stop { false };
    // A watcher came onto the bus: register with it, from the thread's
    // loop rather than inside the handler that heard it.
    std::atomic<bool> registerWanted { false };

    // Read by the bus's thread as it answers, written by the main thread.
    std::mutex mutex;
    TrayIcon::Mark mark = TrayIcon::Mark::None;
    // The notification last shown, whose click opens the window.
    uint32_t notification = 0;

    ~Bus()
    {
        if (connection) {
            dbus_connection_close(connection);
            dbus_connection_unref(connection);
        }
    }

    bool registerWithWatcher()
    {
        DBusMessage* call = dbus_message_new_method_call(kWatcherName, kWatcherPath, kWatcherInterface,
                                                         "RegisterStatusNotifierItem");
        if (!call)
            return false;
        const char* service = name.c_str();
        dbus_message_append_args(call, DBUS_TYPE_STRING, &service, DBUS_TYPE_INVALID);
        DBusError error;
        dbus_error_init(&error);
        DBusMessage* reply =
            dbus_connection_send_with_reply_and_block(connection, call, kCallTimeoutMs, &error);
        dbus_message_unref(call);
        if (!reply) {
            logInfo(lcApp) << "no panel takes a tray icon:" << (error.message ? error.message : "no answer");
            dbus_error_free(&error);
            return false;
        }
        dbus_message_unref(reply);
        return true;
    }

    void announceAvailable(bool available)
    {
        icon->post([available](TrayIcon& tray) {
            if (tray.m_added == available)
                return;
            tray.m_added = available;
            tray.availabilityChanged.emit(available);
        });
    }

    void emitItemSignal(const char* member, const char* status = nullptr)
    {
        DBusMessage* signal = dbus_message_new_signal(kItemPath, kItemInterface, member);
        if (!signal)
            return;
        if (status)
            dbus_message_append_args(signal, DBUS_TYPE_STRING, &status, DBUS_TYPE_INVALID);
        dbus_connection_send(connection, signal, nullptr);
        dbus_message_unref(signal);
        dbus_connection_flush(connection);
    }

    void run()
    {
        while (!stop) {
            if (!dbus_connection_read_write_dispatch(connection, kPollMs)) {
                // The bus went: nothing shows the icon any more.
                announceAvailable(false);
                return;
            }
            if (registerWanted.exchange(false))
                announceAvailable(registerWithWatcher());
        }
    }

    // ---- the item ----

    void appendItemProperty(DBusMessageIter* iter, const std::string& property, bool* known)
    {
        *known = true;
        TrayIcon::Mark shown = TrayIcon::Mark::None;
        {
            std::lock_guard lock(mutex);
            shown = mark;
        }
        if (property == "Category")
            appendVariantString(iter, "ApplicationStatus");
        else if (property == "Id")
            appendVariantString(iter, "nibbler");
        else if (property == "Title")
            appendVariantString(iter, title);
        else if (property == "Status")
            appendVariantString(iter, "Active");
        else if (property == "WindowId")
            appendVariantInt(iter, 0);
        else if (property == "IconName" || property == "OverlayIconName"
                 || property == "AttentionIconName" || property == "AttentionMovieName"
                 || property == "IconThemePath")
            appendVariantString(iter, "");
        else if (property == "IconPixmap")
            appendVariantPixmaps(iter, shown == TrayIcon::Mark::Error    ? errored
                                       : shown == TrayIcon::Mark::Update ? badged
                                                                         : plain);
        else if (property == "OverlayIconPixmap" || property == "AttentionIconPixmap")
            appendVariantPixmaps(iter, {});
        else if (property == "ToolTip")
            appendToolTip(iter);
        else if (property == "ItemIsMenu")
            appendVariantBool(iter, false);
        else if (property == "Menu")
            appendVariantPath(iter, kMenuPath);
        else
            *known = false;
    }

    // (sa(iiay)ss): no icon of its own, the title, no text under it.
    void appendToolTip(DBusMessageIter* iter)
    {
        DBusMessageIter variant, tip;
        dbus_message_iter_open_container(iter, DBUS_TYPE_VARIANT, "(sa(iiay)ss)", &variant);
        dbus_message_iter_open_container(&variant, DBUS_TYPE_STRUCT, nullptr, &tip);
        appendString(&tip, "");
        appendPixmaps(&tip, {});
        appendString(&tip, title);
        appendString(&tip, "");
        dbus_message_iter_close_container(&variant, &tip);
        dbus_message_iter_close_container(iter, &variant);
    }

    DBusHandlerResult handleItem(DBusMessage* message)
    {
        if (isMethod(message, kItemInterface, "Activate")) {
            int32_t x = 0, y = 0;
            dbus_message_get_args(message, nullptr, DBUS_TYPE_INT32, &x, DBUS_TYPE_INT32, &y,
                                  DBUS_TYPE_INVALID);
            icon->post([x, y](TrayIcon& tray) {
                // Some panels say nothing of where: 0, 0. The flyout then
                // goes where the pointer is.
                tray.m_hasClick = x != 0 || y != 0;
                tray.m_clickX = x;
                tray.m_clickY = y;
                tray.flyoutRequested.emit();
            });
            sendReply(connection, dbus_message_new_method_return(message));
            return DBUS_HANDLER_RESULT_HANDLED;
        }
        if (isMethod(message, kItemInterface, "SecondaryActivate")) {
            icon->postSignal(&TrayIcon::openRequested);
            sendReply(connection, dbus_message_new_method_return(message));
            return DBUS_HANDLER_RESULT_HANDLED;
        }
        if (isMethod(message, kItemInterface, "ContextMenu") || isMethod(message, kItemInterface, "Scroll")) {
            // The panel shows the menu from the menu object itself; a wheel
            // over the icon means nothing here.
            sendReply(connection, dbus_message_new_method_return(message));
            return DBUS_HANDLER_RESULT_HANDLED;
        }
        if (isMethod(message, kIntrospectableInterface, "Introspect")) {
            replyIntrospection(connection, message, kItemIntrospection);
            return DBUS_HANDLER_RESULT_HANDLED;
        }
        if (isMethod(message, kPropertiesInterface, "Get")) {
            const char* interface = nullptr;
            const char* property = nullptr;
            if (!dbus_message_get_args(message, nullptr, DBUS_TYPE_STRING, &interface, DBUS_TYPE_STRING,
                                       &property, DBUS_TYPE_INVALID)) {
                replyError(connection, message, DBUS_ERROR_INVALID_ARGS, "Get takes two strings");
                return DBUS_HANDLER_RESULT_HANDLED;
            }
            DBusMessage* reply = dbus_message_new_method_return(message);
            if (!reply)
                return DBUS_HANDLER_RESULT_NEED_MEMORY;
            DBusMessageIter iter;
            dbus_message_iter_init_append(reply, &iter);
            bool known = false;
            appendItemProperty(&iter, property, &known);
            if (!known) {
                dbus_message_unref(reply);
                replyError(connection, message, DBUS_ERROR_UNKNOWN_PROPERTY, "No such property");
                return DBUS_HANDLER_RESULT_HANDLED;
            }
            sendReply(connection, reply);
            return DBUS_HANDLER_RESULT_HANDLED;
        }
        if (isMethod(message, kPropertiesInterface, "GetAll")) {
            DBusMessage* reply = dbus_message_new_method_return(message);
            if (!reply)
                return DBUS_HANDLER_RESULT_NEED_MEMORY;
            DBusMessageIter iter, dict;
            dbus_message_iter_init_append(reply, &iter);
            dbus_message_iter_open_container(&iter, DBUS_TYPE_ARRAY, "{sv}", &dict);
            for (const char* property :
                 { "Category", "Id", "Title", "Status", "WindowId", "IconName", "IconPixmap",
                   "OverlayIconName", "OverlayIconPixmap", "AttentionIconName", "AttentionIconPixmap",
                   "AttentionMovieName", "ToolTip", "ItemIsMenu", "Menu" }) {
                appendEntry(&dict, property, [this, property](DBusMessageIter* e) {
                    bool known = false;
                    appendItemProperty(e, property, &known);
                });
            }
            dbus_message_iter_close_container(&iter, &dict);
            sendReply(connection, reply);
            return DBUS_HANDLER_RESULT_HANDLED;
        }
        if (isMethod(message, kPropertiesInterface, "Set")) {
            replyError(connection, message, DBUS_ERROR_PROPERTY_READ_ONLY, "The properties are read-only");
            return DBUS_HANDLER_RESULT_HANDLED;
        }
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    }

    // ---- the menu ----

    void appendMenuProperty(DBusMessageIter* iter, const std::string& property, bool* known)
    {
        *known = true;
        if (property == "Version")
            appendVariantUint(iter, 3);
        else if (property == "TextDirection")
            appendVariantString(iter, "ltr");
        else if (property == "Status")
            appendVariantString(iter, "normal");
        else if (property == "IconThemePath")
            appendVariantEmptyStrings(iter);
        else
            *known = false;
    }

    void menuEvent(int32_t id, const char* eventId)
    {
        if (!eventId || std::strcmp(eventId, "clicked") != 0)
            return;
        if (id == kOpenItem)
            icon->postSignal(&TrayIcon::openRequested);
        else if (id == kQuitItem)
            icon->postSignal(&TrayIcon::quitRequested);
    }

    DBusHandlerResult handleMenu(DBusMessage* message)
    {
        if (isMethod(message, kMenuInterface, "GetLayout")) {
            int32_t parent = 0, depth = -1;
            DBusMessageIter args;
            if (dbus_message_iter_init(message, &args)
                && dbus_message_iter_get_arg_type(&args) == DBUS_TYPE_INT32) {
                dbus_message_iter_get_basic(&args, &parent);
                if (dbus_message_iter_next(&args) && dbus_message_iter_get_arg_type(&args) == DBUS_TYPE_INT32)
                    dbus_message_iter_get_basic(&args, &depth);
            }
            if (!isMenuItem(parent)) {
                replyError(connection, message, DBUS_ERROR_INVALID_ARGS, "No such menu item");
                return DBUS_HANDLER_RESULT_HANDLED;
            }
            DBusMessage* reply = dbus_message_new_method_return(message);
            if (!reply)
                return DBUS_HANDLER_RESULT_NEED_MEMORY;
            DBusMessageIter iter;
            dbus_message_iter_init_append(reply, &iter);
            // The menu never changes: one revision for good.
            const uint32_t revision = 1;
            dbus_message_iter_append_basic(&iter, DBUS_TYPE_UINT32, &revision);
            appendLayout(&iter, parent, depth);
            sendReply(connection, reply);
            return DBUS_HANDLER_RESULT_HANDLED;
        }
        if (isMethod(message, kMenuInterface, "GetGroupProperties")) {
            DBusMessageIter args;
            std::vector<int32_t> ids;
            if (dbus_message_iter_init(message, &args))
                ids = readIds(&args);
            if (ids.empty())
                ids = { 0, kOpenItem, kSeparatorItem, kQuitItem };
            DBusMessage* reply = dbus_message_new_method_return(message);
            if (!reply)
                return DBUS_HANDLER_RESULT_NEED_MEMORY;
            DBusMessageIter iter, array;
            dbus_message_iter_init_append(reply, &iter);
            dbus_message_iter_open_container(&iter, DBUS_TYPE_ARRAY, "(ia{sv})", &array);
            for (const int32_t id : ids) {
                if (!isMenuItem(id))
                    continue;
                DBusMessageIter entry, dict;
                dbus_message_iter_open_container(&array, DBUS_TYPE_STRUCT, nullptr, &entry);
                dbus_message_iter_append_basic(&entry, DBUS_TYPE_INT32, &id);
                dbus_message_iter_open_container(&entry, DBUS_TYPE_ARRAY, "{sv}", &dict);
                appendItemProperties(&dict, id);
                dbus_message_iter_close_container(&entry, &dict);
                dbus_message_iter_close_container(&array, &entry);
            }
            dbus_message_iter_close_container(&iter, &array);
            sendReply(connection, reply);
            return DBUS_HANDLER_RESULT_HANDLED;
        }
        if (isMethod(message, kMenuInterface, "GetProperty")) {
            int32_t id = 0;
            const char* property = nullptr;
            if (!dbus_message_get_args(message, nullptr, DBUS_TYPE_INT32, &id, DBUS_TYPE_STRING, &property,
                                       DBUS_TYPE_INVALID)
                || !isMenuItem(id)) {
                replyError(connection, message, DBUS_ERROR_INVALID_ARGS, "No such menu item");
                return DBUS_HANDLER_RESULT_HANDLED;
            }
            // Read back out of the item's own a{sv}, so the two never differ.
            DBusMessage* scratch = dbus_message_new_method_return(message);
            DBusMessage* reply = dbus_message_new_method_return(message);
            if (!scratch || !reply) {
                if (scratch)
                    dbus_message_unref(scratch);
                if (reply)
                    dbus_message_unref(reply);
                return DBUS_HANDLER_RESULT_NEED_MEMORY;
            }
            DBusMessageIter write, dict;
            dbus_message_iter_init_append(scratch, &write);
            dbus_message_iter_open_container(&write, DBUS_TYPE_ARRAY, "{sv}", &dict);
            appendItemProperties(&dict, id);
            dbus_message_iter_close_container(&write, &dict);
            bool found = false;
            DBusMessageIter read, entries;
            if (dbus_message_iter_init(scratch, &read)) {
                dbus_message_iter_recurse(&read, &entries);
                while (!found && dbus_message_iter_get_arg_type(&entries) == DBUS_TYPE_DICT_ENTRY) {
                    DBusMessageIter entry;
                    dbus_message_iter_recurse(&entries, &entry);
                    const char* key = nullptr;
                    dbus_message_iter_get_basic(&entry, &key);
                    if (key && std::strcmp(key, property) == 0) {
                        dbus_message_iter_next(&entry);
                        DBusMessageIter variant, out, copy;
                        dbus_message_iter_recurse(&entry, &variant);
                        char* signature = dbus_message_iter_get_signature(&variant);
                        dbus_message_iter_init_append(reply, &out);
                        dbus_message_iter_open_container(&out, DBUS_TYPE_VARIANT, signature, &copy);
                        if (dbus_message_iter_get_arg_type(&variant) == DBUS_TYPE_STRING) {
                            const char* text = nullptr;
                            dbus_message_iter_get_basic(&variant, &text);
                            dbus_message_iter_append_basic(&copy, DBUS_TYPE_STRING, &text);
                        } else {
                            dbus_bool_t on = FALSE;
                            dbus_message_iter_get_basic(&variant, &on);
                            dbus_message_iter_append_basic(&copy, DBUS_TYPE_BOOLEAN, &on);
                        }
                        dbus_message_iter_close_container(&out, &copy);
                        dbus_free(signature);
                        found = true;
                    }
                    dbus_message_iter_next(&entries);
                }
            }
            dbus_message_unref(scratch);
            if (!found) {
                dbus_message_unref(reply);
                replyError(connection, message, DBUS_ERROR_INVALID_ARGS, "No such property");
                return DBUS_HANDLER_RESULT_HANDLED;
            }
            sendReply(connection, reply);
            return DBUS_HANDLER_RESULT_HANDLED;
        }
        if (isMethod(message, kMenuInterface, "Event")) {
            DBusMessageIter args;
            int32_t id = 0;
            const char* eventId = nullptr;
            if (dbus_message_iter_init(message, &args)
                && dbus_message_iter_get_arg_type(&args) == DBUS_TYPE_INT32) {
                dbus_message_iter_get_basic(&args, &id);
                if (dbus_message_iter_next(&args) && dbus_message_iter_get_arg_type(&args) == DBUS_TYPE_STRING)
                    dbus_message_iter_get_basic(&args, &eventId);
            }
            menuEvent(id, eventId);
            sendReply(connection, dbus_message_new_method_return(message));
            return DBUS_HANDLER_RESULT_HANDLED;
        }
        if (isMethod(message, kMenuInterface, "EventGroup")) {
            DBusMessageIter args, events;
            std::vector<int32_t> unknown;
            if (dbus_message_iter_init(message, &args) && dbus_message_iter_get_arg_type(&args) == DBUS_TYPE_ARRAY) {
                dbus_message_iter_recurse(&args, &events);
                while (dbus_message_iter_get_arg_type(&events) == DBUS_TYPE_STRUCT) {
                    DBusMessageIter event;
                    dbus_message_iter_recurse(&events, &event);
                    int32_t id = 0;
                    const char* eventId = nullptr;
                    if (dbus_message_iter_get_arg_type(&event) == DBUS_TYPE_INT32) {
                        dbus_message_iter_get_basic(&event, &id);
                        if (dbus_message_iter_next(&event)
                            && dbus_message_iter_get_arg_type(&event) == DBUS_TYPE_STRING)
                            dbus_message_iter_get_basic(&event, &eventId);
                    }
                    if (isMenuItem(id))
                        menuEvent(id, eventId);
                    else
                        unknown.push_back(id);
                    dbus_message_iter_next(&events);
                }
            }
            DBusMessage* reply = dbus_message_new_method_return(message);
            if (!reply)
                return DBUS_HANDLER_RESULT_NEED_MEMORY;
            DBusMessageIter iter, array;
            dbus_message_iter_init_append(reply, &iter);
            dbus_message_iter_open_container(&iter, DBUS_TYPE_ARRAY, "i", &array);
            for (const int32_t id : unknown)
                dbus_message_iter_append_basic(&array, DBUS_TYPE_INT32, &id);
            dbus_message_iter_close_container(&iter, &array);
            sendReply(connection, reply);
            return DBUS_HANDLER_RESULT_HANDLED;
        }
        if (isMethod(message, kMenuInterface, "AboutToShow")) {
            DBusMessage* reply = dbus_message_new_method_return(message);
            const dbus_bool_t update = FALSE;
            if (reply)
                dbus_message_append_args(reply, DBUS_TYPE_BOOLEAN, &update, DBUS_TYPE_INVALID);
            sendReply(connection, reply);
            return DBUS_HANDLER_RESULT_HANDLED;
        }
        if (isMethod(message, kMenuInterface, "AboutToShowGroup")) {
            DBusMessage* reply = dbus_message_new_method_return(message);
            if (!reply)
                return DBUS_HANDLER_RESULT_NEED_MEMORY;
            DBusMessageIter iter, updates, errors;
            dbus_message_iter_init_append(reply, &iter);
            dbus_message_iter_open_container(&iter, DBUS_TYPE_ARRAY, "i", &updates);
            dbus_message_iter_close_container(&iter, &updates);
            dbus_message_iter_open_container(&iter, DBUS_TYPE_ARRAY, "i", &errors);
            dbus_message_iter_close_container(&iter, &errors);
            sendReply(connection, reply);
            return DBUS_HANDLER_RESULT_HANDLED;
        }
        if (isMethod(message, kIntrospectableInterface, "Introspect")) {
            replyIntrospection(connection, message, kMenuIntrospection);
            return DBUS_HANDLER_RESULT_HANDLED;
        }
        if (isMethod(message, kPropertiesInterface, "Get")) {
            const char* interface = nullptr;
            const char* property = nullptr;
            if (!dbus_message_get_args(message, nullptr, DBUS_TYPE_STRING, &interface, DBUS_TYPE_STRING,
                                       &property, DBUS_TYPE_INVALID)) {
                replyError(connection, message, DBUS_ERROR_INVALID_ARGS, "Get takes two strings");
                return DBUS_HANDLER_RESULT_HANDLED;
            }
            DBusMessage* reply = dbus_message_new_method_return(message);
            if (!reply)
                return DBUS_HANDLER_RESULT_NEED_MEMORY;
            DBusMessageIter iter;
            dbus_message_iter_init_append(reply, &iter);
            bool known = false;
            appendMenuProperty(&iter, property, &known);
            if (!known) {
                dbus_message_unref(reply);
                replyError(connection, message, DBUS_ERROR_UNKNOWN_PROPERTY, "No such property");
                return DBUS_HANDLER_RESULT_HANDLED;
            }
            sendReply(connection, reply);
            return DBUS_HANDLER_RESULT_HANDLED;
        }
        if (isMethod(message, kPropertiesInterface, "GetAll")) {
            DBusMessage* reply = dbus_message_new_method_return(message);
            if (!reply)
                return DBUS_HANDLER_RESULT_NEED_MEMORY;
            DBusMessageIter iter, dict;
            dbus_message_iter_init_append(reply, &iter);
            dbus_message_iter_open_container(&iter, DBUS_TYPE_ARRAY, "{sv}", &dict);
            for (const char* property : { "Version", "TextDirection", "Status", "IconThemePath" }) {
                appendEntry(&dict, property, [this, property](DBusMessageIter* e) {
                    bool known = false;
                    appendMenuProperty(e, property, &known);
                });
            }
            dbus_message_iter_close_container(&iter, &dict);
            sendReply(connection, reply);
            return DBUS_HANDLER_RESULT_HANDLED;
        }
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    }

    // ---- the signals heard ----

    DBusHandlerResult handleSignal(DBusMessage* message)
    {
        if (dbus_message_is_signal(message, "org.freedesktop.DBus", "NameOwnerChanged")) {
            const char* owned = nullptr;
            const char* before = nullptr;
            const char* after = nullptr;
            if (dbus_message_get_args(message, nullptr, DBUS_TYPE_STRING, &owned, DBUS_TYPE_STRING, &before,
                                      DBUS_TYPE_STRING, &after, DBUS_TYPE_INVALID)
                && std::strcmp(owned, kWatcherName) == 0) {
                // The panel restarted, or one came, or went: a new watcher
                // knows nothing of the items the last one had.
                if (after && *after)
                    registerWanted = true;
                else
                    announceAvailable(false);
            }
            return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
        }
        if (dbus_message_is_signal(message, "org.freedesktop.Notifications", "ActionInvoked")) {
            uint32_t id = 0;
            const char* action = nullptr;
            if (dbus_message_get_args(message, nullptr, DBUS_TYPE_UINT32, &id, DBUS_TYPE_STRING, &action,
                                      DBUS_TYPE_INVALID)) {
                std::lock_guard lock(mutex);
                if (id != 0 && id == notification)
                    icon->postSignal(&TrayIcon::openRequested);
            }
            return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
        }
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    }

    static DBusHandlerResult onItem(DBusConnection*, DBusMessage* message, void* bus)
    {
        return static_cast<Bus*>(bus)->handleItem(message);
    }
    static DBusHandlerResult onMenu(DBusConnection*, DBusMessage* message, void* bus)
    {
        return static_cast<Bus*>(bus)->handleMenu(message);
    }
    static DBusHandlerResult onSignal(DBusConnection*, DBusMessage* message, void* bus)
    {
        return static_cast<Bus*>(bus)->handleSignal(message);
    }
};

TrayIcon::TrayIcon(const std::string& appName)
    : m_name(appName)
{
    // The connection is used from the bus's thread and from this one
    // (setAttention(), setError(), notify()).
    dbus_threads_init_default();

    auto bus = std::make_unique<Bus>();
    bus->icon = this;
    bus->title = appName;
    DBusError error;
    dbus_error_init(&error);
    // A connection of its own: the shared one may be anybody's in the
    // process, and this one is closed with the icon.
    bus->connection = dbus_bus_get_private(DBUS_BUS_SESSION, &error);
    if (!bus->connection) {
        logInfo(lcApp) << "no session bus, so no tray icon:" << (error.message ? error.message : "");
        dbus_error_free(&error);
        return;
    }
    dbus_connection_set_exit_on_disconnect(bus->connection, FALSE);

    bus->name = "org.kde.StatusNotifierItem-" + std::to_string(::getpid()) + "-1";
    const int owned =
        dbus_bus_request_name(bus->connection, bus->name.c_str(), DBUS_NAME_FLAG_DO_NOT_QUEUE, &error);
    if (owned != DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER) {
        logWarning(lcApp) << "the tray icon's bus name could not be had:" << (error.message ? error.message : "");
        dbus_error_free(&error);
        return;
    }

    bus->plain = makePixmaps(Mark::None);
    bus->badged = makePixmaps(Mark::Update);
    bus->errored = makePixmaps(Mark::Error);

    const DBusObjectPathVTable item = { nullptr, &Bus::onItem, nullptr, nullptr, nullptr, nullptr };
    const DBusObjectPathVTable menu = { nullptr, &Bus::onMenu, nullptr, nullptr, nullptr, nullptr };
    dbus_connection_register_object_path(bus->connection, kItemPath, &item, bus.get());
    dbus_connection_register_object_path(bus->connection, kMenuPath, &menu, bus.get());
    dbus_connection_add_filter(bus->connection, &Bus::onSignal, bus.get(), nullptr);
    dbus_bus_add_match(bus->connection,
                       "type='signal',sender='org.freedesktop.DBus',interface='org.freedesktop.DBus',"
                       "member='NameOwnerChanged',arg0='org.kde.StatusNotifierWatcher'",
                       nullptr);
    dbus_bus_add_match(bus->connection,
                       "type='signal',interface='org.freedesktop.Notifications',member='ActionInvoked'",
                       nullptr);

    // Before the thread runs, so available() says at once whether a panel
    // shows the icon: main() decides from it whether to show the window.
    m_added = bus->registerWithWatcher();
    if (m_added)
        logInfo(lcApp) << "tray icon registered as" << bus->name;

    m_bus = std::move(bus);
    m_bus->thread = std::thread([b = m_bus.get()] { b->run(); });
}

TrayIcon::~TrayIcon()
{
    // The thread first: it posts through m_alive, which goes after it.
    if (m_bus && m_bus->thread.joinable()) {
        m_bus->stop = true;
        m_bus->thread.join();
    }
    *m_alive = false;
    m_alive.reset();
    // Closing the connection gives up the name, which is how the watcher
    // hears that the item has gone.
    m_bus.reset();
}

bool TrayIcon::notify(const std::string& title, const std::string& text)
{
    if (!m_bus || !m_bus->connection)
        return false;
    DBusMessage* call = dbus_message_new_method_call(kNotificationsName, kNotificationsPath,
                                                     "org.freedesktop.Notifications", "Notify");
    if (!call)
        return false;
    DBusMessageIter iter, actions, hints;
    dbus_message_iter_init_append(call, &iter);
    appendString(&iter, "Nibbler");
    const uint32_t replaces = 0;
    dbus_message_iter_append_basic(&iter, DBUS_TYPE_UINT32, &replaces);
    appendString(&iter, "");
    appendString(&iter, title);
    appendString(&iter, text);
    // "default" is the click on the notification itself.
    dbus_message_iter_open_container(&iter, DBUS_TYPE_ARRAY, "s", &actions);
    appendString(&actions, "default");
    appendString(&actions, "Open Nibbler");
    dbus_message_iter_close_container(&iter, &actions);
    dbus_message_iter_open_container(&iter, DBUS_TYPE_ARRAY, "{sv}", &hints);
    appendEntry(&hints, "suppress-sound", [](DBusMessageIter* e) { appendVariantBool(e, true); });
    appendEntry(&hints, "desktop-entry", [](DBusMessageIter* e) { appendVariantString(e, "nibbler-app"); });
    dbus_message_iter_close_container(&iter, &hints);
    const int32_t expire = -1;
    dbus_message_iter_append_basic(&iter, DBUS_TYPE_INT32, &expire);

    // Not dbus_connection_send_with_reply_and_block(): the bus's thread
    // reads this connection all the time, and a blocking call beside it
    // waited until some other message woke that thread -- seconds, the
    // window not shown meanwhile. Sent here, the answer is read by that
    // thread, which completes the pending call; this one only waits for it.
    DBusPendingCall* pending = nullptr;
    const bool sent = dbus_connection_send_with_reply(m_bus->connection, call, &pending, kCallTimeoutMs);
    dbus_message_unref(call);
    if (!sent || !pending) {
        logInfo(lcApp) << "no notification shown: the call could not be sent";
        return false;
    }
    struct Waiter {
        std::mutex mutex;
        std::condition_variable done;
    };
    auto waiter = new Waiter;
    dbus_pending_call_set_notify(
        pending,
        [](DBusPendingCall*, void* data) {
            auto* w = static_cast<Waiter*>(data);
            std::lock_guard lock(w->mutex);
            w->done.notify_all();
        },
        waiter, [](void* data) { delete static_cast<Waiter*>(data); });
    {
        // The timeout given above ends the call with an error reply, so
        // this wait ends too; the margin only guards against a lost wake.
        std::unique_lock lock(waiter->mutex);
        waiter->done.wait_for(lock, std::chrono::milliseconds(kCallTimeoutMs + 500),
                              [pending] { return dbus_pending_call_get_completed(pending) != 0; });
    }
    DBusMessage* reply = dbus_pending_call_steal_reply(pending);
    if (!reply)
        dbus_pending_call_cancel(pending);
    dbus_pending_call_unref(pending);
    if (!reply) {
        logInfo(lcApp) << "no notification shown: no answer";
        return false;
    }
    DBusError error;
    dbus_error_init(&error);
    if (dbus_set_error_from_message(&error, reply)) {
        logInfo(lcApp) << "no notification shown:" << (error.message ? error.message : "");
        dbus_error_free(&error);
        dbus_message_unref(reply);
        return false;
    }
    uint32_t id = 0;
    dbus_message_get_args(reply, nullptr, DBUS_TYPE_UINT32, &id, DBUS_TYPE_INVALID);
    dbus_message_unref(reply);
    std::lock_guard lock(m_bus->mutex);
    m_bus->notification = id;
    return true;
}

void TrayIcon::setAttention(bool attention)
{
    if (m_attention == attention)
        return;
    m_attention = attention;
    refreshMark();
}

void TrayIcon::setError(bool error)
{
    if (m_error == error)
        return;
    m_error = error;
    refreshMark();
}

void TrayIcon::refreshMark()
{
    if (!m_bus || !m_bus->connection)
        return;
    {
        std::lock_guard lock(m_bus->mutex);
        if (m_bus->mark == mark())
            return;
        m_bus->mark = mark();
    }
    m_bus->emitItemSignal("NewIcon");
}

bool TrayIcon::iconRect(int rect[4]) const
{
    if (!m_added || !m_hasClick)
        return false;
    rect[0] = m_clickX;
    rect[1] = m_clickY;
    rect[2] = m_clickX + 1;
    rect[3] = m_clickY + 1;
    return true;
}

void TrayIcon::post(std::function<void(TrayIcon&)> work)
{
    std::weak_ptr<bool> alive = m_alive;
    MainThread::post([this, alive, work = std::move(work)] {
        if (const auto still = alive.lock(); still && *still)
            work(*this);
    });
}

void TrayIcon::postSignal(Signal<> TrayIcon::*signal)
{
    post([signal](TrayIcon& icon) { (icon.*signal).emit(); });
}

} // namespace nibbler
