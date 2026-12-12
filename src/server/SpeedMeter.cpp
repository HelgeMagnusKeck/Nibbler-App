#include "SpeedMeter.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>

namespace nibbler {

namespace {

using Json = nlohmann::json;

// A field as the dashboard reads a number: anything that is not a finite
// number -- null, as /slots has for an idle slot's `reused`, a string, a
// missing field -- counts as 0.
double number(const Json& object, const char* key)
{
    const auto it = object.find(key);
    if (it == object.end() || !it->is_number())
        return 0;
    const double value = it->get<double>();
    return std::isfinite(value) ? value : 0;
}

// `is_processing` as the dashboard tests it: true, or a number other than
// 0. The server writes a bool.
bool processing(const Json& slot)
{
    const auto it = slot.find("is_processing");
    if (it == slot.end())
        return false;
    if (it->is_boolean())
        return it->get<bool>();
    if (it->is_number()) {
        const double value = it->get<double>();
        return value != 0 && !std::isnan(value);
    }
    return false;
}

} // namespace

std::optional<SpeedSample> SpeedMeter::feed(const std::string& metricsJson,
                                            const std::string& slotsJson, double seconds)
{
    // Parsed without exceptions: a server that answers with something else
    // than JSON -- a proxy's error page -- is a poll to skip, not a crash.
    const Json metrics = Json::parse(metricsJson, nullptr, false);
    const Json slots = Json::parse(slotsJson, nullptr, false);
    if (metrics.is_discarded() || slots.is_discarded() || !metrics.is_object())
        return std::nullopt;
    const auto totalsAt = metrics.find("totals");
    if (totalsAt == metrics.end() || !totalsAt->is_object())
        return std::nullopt;
    const Json& totals = *totalsAt;

    double written = number(totals, "written");
    double read = number(totals, "prompt") - number(totals, "reused");
    int running = 0;
    // Anything but a list counts as no slots, as on the dashboard.
    if (slots.is_array()) {
        for (const Json& slot : slots) {
            if (!slot.is_object() || !processing(slot))
                continue;
            ++running;
            written += number(slot, "generated");
            // The reused part of a prompt is not read; a slot still taking
            // its cached part over has read nothing of its own yet.
            read += std::max(0.0, number(slot, "prefill_done") - number(slot, "reused"));
        }
    }

    std::optional<double> since;
    if (const auto it = totals.find("since"); it != totals.end() && it->is_number())
        since = it->get<double>();

    const double elapsed = seconds - m_lastSeconds;
    const bool sameRun = m_started && m_since == since && elapsed > 0;
    m_lastSeconds = seconds;
    if (!sameRun) {
        // The first poll, a restarted server, or no time between the two:
        // where the sums stand now is all this poll can say.
        m_started = true;
        m_since = since;
        m_written = written;
        m_read = read;
        return std::nullopt;
    }

    SpeedSample sample;
    sample.writeTokS = std::max(0.0, written - m_written) / elapsed;
    sample.readTokS = std::max(0.0, read - m_read) / elapsed;
    sample.running = running;
    m_written = std::max(m_written, written);
    m_read = std::max(m_read, read);
    return sample;
}

void SpeedMeter::reset()
{
    m_started = false;
    m_since.reset();
    m_written = 0;
    m_read = 0;
    m_lastSeconds = 0;
}

} // namespace nibbler
