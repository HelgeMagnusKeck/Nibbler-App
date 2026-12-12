#include "Resources.h"

#include <functional>
#include <map>
#include <string>

// The embedded object exports an anchor; naming it here keeps the linker
// from dropping the object, which nothing else refers to, out of the
// static library.
extern "C" int nibbler_embedded_nibbler_embedded_resources_anchor();

namespace nibbler::Resources {

namespace {

std::map<std::string, const Entry*, std::less<>>& table()
{
    static std::map<std::string, const Entry*, std::less<>> instance;
    return instance;
}

std::string_view normalised(std::string_view path)
{
    if (!path.empty() && path.front() == ':')
        path.remove_prefix(1);
    return path;
}

// Forces the anchor to be referenced.
[[maybe_unused]] const int kAnchor = nibbler_embedded_nibbler_embedded_resources_anchor();

} // namespace

Registration::Registration(const Entry* entries, std::size_t count)
{
    for (std::size_t i = 0; i < count; ++i)
        table()[entries[i].path] = &entries[i];
}

std::string_view data(std::string_view path)
{
    const auto it = table().find(normalised(path));
    if (it == table().end())
        return {};
    return std::string_view(reinterpret_cast<const char*>(it->second->data),
                            it->second->size);
}

} // namespace nibbler::Resources
