// The server's expert routes read (parseRoutes()), their rate, and the
// heat, counts and text the Model view page draws (ExpertRoutes.h).

#include "ExpertRoutes.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>

namespace nibbler {

namespace {

using Json = nlohmann::json;

// Past what any model has: a reply claiming more is not believed, and the
// grid's arrays stay a sane size.
constexpr int kMaxLayers = 256;
constexpr int kMaxExperts = 4096;
constexpr int kMaxTopK = 64;

bool readInt(const Json& object, const char* key, int64_t& out)
{
    const auto it = object.find(key);
    if (it == object.end() || !it->is_number_integer())
        return false;
    out = it->get<int64_t>();
    return true;
}

} // namespace

RoutesReply parseRoutes(int httpStatus, std::string_view body)
{
    RoutesReply reply;
    if (httpStatus == 0) {
        reply.status = RoutesReply::Status::Unreachable;
        reply.error = "no answer";
        return reply;
    }
    if (httpStatus == 404) {
        reply.status = RoutesReply::Status::Unsupported;
        return reply;
    }
    if (httpStatus < 200 || httpStatus >= 300) {
        reply.error = "the server answered " + std::to_string(httpStatus);
        return reply;
    }
    const Json json = Json::parse(body, nullptr, false);
    if (!json.is_object()) {
        reply.error = "the answer is not a JSON object";
        return reply;
    }
    if (const auto model = json.find("model"); model != json.end() && model->is_string())
        reply.model = model->get<std::string>();
    int64_t layers = 0;
    int64_t experts = 0;
    if (!readInt(json, "layers", layers) || !readInt(json, "experts", experts)
        || !readInt(json, "next", reply.next)) {
        reply.error = "the answer lacks layers, experts or next";
        return reply;
    }
    // No model with routes is loaded.
    if (layers == 0 || experts == 0) {
        reply.status = RoutesReply::Status::Unsupported;
        return reply;
    }
    if (layers < 1 || layers > kMaxLayers || experts < 1 || experts > kMaxExperts || reply.next < 0) {
        reply.error = "the answer's layers, experts or next are out of range";
        return reply;
    }
    const auto tokens = json.find("tokens");
    if (tokens == json.end() || !tokens->is_array()) {
        reply.error = "the answer lacks its tokens";
        return reply;
    }
    reply.layers = static_cast<int>(layers);
    reply.experts = static_cast<int>(experts);
    if (int64_t topK = 0; readInt(json, "top_k", topK) && topK > 0 && topK <= kMaxTopK)
        reply.topK = static_cast<int>(topK);
    if (const auto dropped = json.find("dropped"); dropped != json.end() && dropped->is_boolean())
        reply.dropped = dropped->get<bool>();

    reply.tokens.reserve(tokens->size());
    for (const Json& t : *tokens) {
        if (!t.is_object())
            continue;
        RouteToken token;
        int64_t slot = 0;
        int64_t id = 0;
        if (!readInt(t, "seq", token.seq) || !readInt(t, "slot", slot) || !readInt(t, "id", id))
            continue;
        token.slot = static_cast<int>(slot);
        token.id = static_cast<int>(id);
        if (const auto text = t.find("text"); text != t.end() && text->is_string())
            token.text = text->get<std::string>();
        const auto list = t.find("experts");
        if (list == t.end() || !list->is_array() || list->empty())
            continue;
        const size_t size = list->size();
        if (size % static_cast<size_t>(layers) != 0)
            continue;
        const int topK = static_cast<int>(size / static_cast<size_t>(layers));
        if (topK > kMaxTopK || (reply.topK != 0 && topK != reply.topK))
            continue;
        token.experts.reserve(size);
        bool good = true;
        for (const Json& e : *list) {
            if (!e.is_number_integer()) {
                good = false;
                break;
            }
            const int64_t expert = e.get<int64_t>();
            if (expert < 0 || expert >= experts) {
                good = false;
                break;
            }
            token.experts.push_back(static_cast<uint16_t>(expert));
        }
        if (!good)
            continue;
        reply.topK = topK;
        reply.tokens.push_back(std::move(token));
    }
    reply.status = RoutesReply::Status::Ok;
    return reply;
}

// ---- TokenRate ----

void TokenRate::add(double seconds, int64_t count)
{
    if (!m_samples.empty() && (count < m_samples.back().second || seconds < m_samples.back().first))
        m_samples.clear();
    m_samples.emplace_back(seconds, count);
    // One sample at or before the window's start stays, as its baseline.
    while (m_samples.size() > 2 && m_samples[1].first <= seconds - kWindowSeconds)
        m_samples.pop_front();
}

double TokenRate::perSecond() const
{
    if (m_samples.size() < 2)
        return 0.0;
    const auto& [lastAt, last] = m_samples.back();
    // The oldest sample within the window, or the baseline just before it.
    const auto& [firstAt, first] = m_samples.front();
    const double span = lastAt - firstAt;
    if (span <= 0.0)
        return 0.0;
    return static_cast<double>(last - first) / span;
}

// ---- ExpertActivity ----

float ExpertActivity::fadeFactor(double seconds)
{
    if (seconds <= 0.0)
        return 1.0f;
    return static_cast<float>(std::exp(-seconds / kFadeTau));
}

void ExpertActivity::setShape(int layers, int experts, int topK)
{
    if (layers == m_layers && experts == m_experts && topK == m_topK)
        return;
    m_layers = std::max(0, layers);
    m_experts = std::max(0, experts);
    m_topK = std::max(0, topK);
    const size_t cells = static_cast<size_t>(m_layers) * static_cast<size_t>(m_experts);
    m_heat.assign(cells, 0.0f);
    m_uses.assign(cells, 0);
    m_shareUses.assign(cells, 0);
    m_distinct.assign(static_cast<size_t>(m_layers), 0);
    m_ring.assign(static_cast<size_t>(kWindow) * static_cast<size_t>(m_layers) * static_cast<size_t>(m_topK), 0);
    m_current.clear();
    m_current.reserve(static_cast<size_t>(m_layers) * static_cast<size_t>(m_topK));
    m_ringHead = 0;
    m_ringCount = 0;
    m_queue.clear();
    m_recent.clear();
    m_recentSeq.clear();
    m_trailAge.fill(0.0f);
    m_hovered = kNoToken;
    // A pinned path of another shape would not fit the grid.
    m_pinned.assign(static_cast<size_t>(m_layers) * static_cast<size_t>(m_topK), 0);
    clearPin();
    m_lastPlayed = -1.0;
}

void ExpertActivity::setSlotFilter(int slot)
{
    if (slot < 0)
        slot = kAllSlots;
    if (slot == m_filter)
        return;
    m_filter = slot;
    clear();
}

void ExpertActivity::clear()
{
    std::fill(m_heat.begin(), m_heat.end(), 0.0f);
    std::fill(m_uses.begin(), m_uses.end(), uint16_t { 0 });
    std::fill(m_shareUses.begin(), m_shareUses.end(), uint16_t { 0 });
    std::fill(m_distinct.begin(), m_distinct.end(), 0);
    m_current.clear();
    m_ringHead = 0;
    m_ringCount = 0;
    m_queue.clear();
    m_recent.clear();
    m_recentSeq.clear();
    m_trailAge.fill(0.0f);
    m_hovered = kNoToken;
    // The pin stays: its experts are its own copy.
    m_lastPlayed = -1.0;
}

void ExpertActivity::push(const RouteToken& token)
{
    auto seen = std::find_if(m_slots.begin(), m_slots.end(),
                             [&token](const std::pair<int, double>& s) { return s.first == token.slot; });
    if (seen == m_slots.end())
        m_slots.emplace_back(token.slot, m_clock);
    else
        seen->second = m_clock;

    if (!hasShape() || !accepts(token.slot))
        return;
    if (token.experts.size() != static_cast<size_t>(m_layers) * static_cast<size_t>(m_topK))
        return;
    m_queue.push_back(token);
}

void ExpertActivity::advance(double seconds)
{
    if (seconds < 0.0)
        seconds = 0.0;
    m_clock += seconds;
    if (seconds > 0.0) {
        const float fade = fadeFactor(seconds);
        for (float& h : m_heat)
            h *= fade;
        // Each path's age glides towards its place in the trail.
        const float glide = 1.0f - static_cast<float>(std::exp(-seconds / kTrailGlideTau));
        for (size_t i = 0; i < m_trailAge.size(); ++i)
            m_trailAge[i] += (static_cast<float>(i) - m_trailAge[i]) * glide;
    }
    if (m_queue.empty() || seconds <= 0.0)
        return;
    // The queue plays out over kPlayoutSeconds, at least a token a frame;
    // one that has grown past the window is behind, and caught up at once.
    size_t count = static_cast<size_t>(std::ceil(static_cast<double>(m_queue.size()) * seconds / kPlayoutSeconds));
    if (m_queue.size() > static_cast<size_t>(kWindow))
        count = m_queue.size();
    count = std::min(count, m_queue.size());
    for (size_t i = 0; i < count; ++i) {
        play(m_queue.front());
        m_queue.pop_front();
    }
}

void ExpertActivity::flush()
{
    while (!m_queue.empty()) {
        play(m_queue.front());
        m_queue.pop_front();
    }
}

void ExpertActivity::play(const RouteToken& token)
{
    const int perToken = m_layers * m_topK;
    uint16_t* slot = m_ring.data() + static_cast<size_t>(m_ringHead) * static_cast<size_t>(perToken);

    // The window's oldest token leaves it as this one comes in.
    if (m_ringCount == kWindow) {
        for (int i = 0; i < perToken; ++i)
            --m_uses[index(i / m_topK, slot[i])];
    }
    // And the share's window's.
    if (m_ringCount >= kShareWindow) {
        const int old = (m_ringHead - kShareWindow + kWindow) % kWindow;
        const uint16_t* gone = m_ring.data() + static_cast<size_t>(old) * static_cast<size_t>(perToken);
        for (int i = 0; i < perToken; ++i) {
            const int layer = i / m_topK;
            if (--m_shareUses[index(layer, gone[i])] == 0)
                --m_distinct[static_cast<size_t>(layer)];
        }
    }

    m_current.assign(token.experts.begin(), token.experts.end());
    for (int i = 0; i < perToken; ++i) {
        const int layer = i / m_topK;
        const uint16_t expert = token.experts[static_cast<size_t>(i)];
        slot[i] = expert;
        const size_t cell = index(layer, expert);
        m_heat[cell] = 1.0f;
        ++m_uses[cell];
        if (m_shareUses[cell]++ == 0)
            ++m_distinct[static_cast<size_t>(layer)];
    }
    m_ringHead = (m_ringHead + 1) % kWindow;
    m_ringCount = std::min(m_ringCount + 1, kWindow);

    m_recent.push_back(lineText(token.text));
    m_recentSeq.push_back(token.seq);
    while (m_recent.size() > static_cast<size_t>(kRecentTokens)) {
        m_recent.pop_front();
        m_recentSeq.pop_front();
    }
    // The older paths move one place back and glide on from where they
    // stood (advance()) -- at least from the place they leave, so tokens
    // played in the same frame still differ in age.
    for (size_t i = m_trailAge.size() - 1; i > 0; --i)
        m_trailAge[i] = std::max(m_trailAge[i - 1], static_cast<float>(i - 1));
    m_trailAge[0] = 0.0f;
    m_lastPlayed = m_clock;
}

double ExpertActivity::distinctShare(int layer) const
{
    if (layer < 0 || layer >= m_layers || m_experts <= 0)
        return 0.0;
    return static_cast<double>(m_distinct[static_cast<size_t>(layer)]) / m_experts;
}

bool ExpertActivity::idle() const
{
    return m_queue.empty() && (m_lastPlayed < 0.0 || m_clock - m_lastPlayed >= kIdleSeconds);
}

bool ExpertActivity::animating() const
{
    // After kIdleSeconds the heat is down to 0.7 %: nothing left to see.
    return !m_queue.empty() || (m_lastPlayed >= 0.0 && m_clock - m_lastPlayed < kIdleSeconds);
}

std::vector<int> ExpertActivity::recentSlots() const
{
    std::vector<int> slots;
    for (const auto& [slot, at] : m_slots) {
        if (m_clock - at <= kSlotSeconds)
            slots.push_back(slot);
    }
    std::sort(slots.begin(), slots.end());
    return slots;
}

std::string ExpertActivity::lineText(std::string_view text)
{
    std::string out;
    out.reserve(text.size());
    for (const char c : text) {
        const auto u = static_cast<unsigned char>(c);
        if (c == '\n')
            out += "\xC2\xB6";
        else if (c == '\r')
            continue;
        else if (u < 0x20 || u == 0x7F)
            out += ' ';
        else
            out += c;
    }
    return out;
}

// ---- the paths ----

static_assert(ExpertActivity::kRecentTokens <= ExpertActivity::kWindow,
              "the recent tokens' experts are read from the window's ring");
static_assert(ExpertActivity::kTrailPaths <= ExpertActivity::kRecentTokens, "the trail is the newest recent tokens");

int64_t ExpertActivity::recentSeq(int index) const
{
    if (index < 0 || index >= static_cast<int>(m_recentSeq.size()))
        return kNoToken;
    return m_recentSeq[static_cast<size_t>(index)];
}

const uint16_t* ExpertActivity::recentExperts(int index) const
{
    const int size = static_cast<int>(m_recent.size());
    if (index < 0 || index >= size)
        return nullptr;
    const int back = size - 1 - index;
    const int at = (m_ringHead - 1 - back + kWindow) % kWindow;
    return m_ring.data() + static_cast<size_t>(at) * static_cast<size_t>(m_layers) * static_cast<size_t>(m_topK);
}

int ExpertActivity::recentIndexOf(int64_t seq) const
{
    if (seq == kNoToken)
        return -1;
    // The newest first: a hovered token is usually near the end.
    for (int i = static_cast<int>(m_recentSeq.size()) - 1; i >= 0; --i) {
        if (m_recentSeq[static_cast<size_t>(i)] == seq)
            return i;
    }
    return -1;
}

int ExpertActivity::trailCount() const
{
    return std::min(kTrailPaths, static_cast<int>(m_recent.size()));
}

const uint16_t* ExpertActivity::trailExperts(int age) const
{
    if (age < 0 || age >= trailCount())
        return nullptr;
    return recentExperts(static_cast<int>(m_recent.size()) - 1 - age);
}

int64_t ExpertActivity::trailSeq(int age) const
{
    if (age < 0 || age >= trailCount())
        return kNoToken;
    return recentSeq(static_cast<int>(m_recent.size()) - 1 - age);
}

float ExpertActivity::trailFade() const
{
    if (m_lastPlayed < 0.0)
        return 0.0f;
    const double since = m_clock - m_lastPlayed;
    return since <= kTrailHoldSeconds ? 1.0f : fadeFactor(since - kTrailHoldSeconds);
}

float ExpertActivity::trailStrength(int age) const
{
    if (age < 0 || age >= trailCount())
        return 0.0f;
    // 1 for the newest, falling to a trace for the oldest; by the gliding
    // age, so a path dims smoothly as the tokens after it come.
    const float left = std::max(0.0f, 1.0f - m_trailAge[static_cast<size_t>(age)] / static_cast<float>(kTrailPaths));
    return left * std::sqrt(left) * trailFade();
}

const uint16_t* ExpertActivity::hoveredExperts() const
{
    return recentExperts(recentIndexOf(m_hovered));
}

bool ExpertActivity::togglePin(int index)
{
    const int64_t seq = recentSeq(index);
    if (seq == kNoToken)
        return hasPin();
    if (seq == m_pinnedSeq)
        clearPin();
    else
        pin(index);
    return hasPin();
}

void ExpertActivity::pin(int index)
{
    const uint16_t* experts = recentExperts(index);
    if (!experts)
        return;
    const size_t size = static_cast<size_t>(m_layers) * static_cast<size_t>(m_topK);
    m_pinned.assign(experts, experts + size);
    m_pinnedSeq = m_recentSeq[static_cast<size_t>(index)];
    m_pinnedText = m_recent[static_cast<size_t>(index)];
}

void ExpertActivity::clearPin()
{
    m_pinnedSeq = kNoToken;
    m_pinnedText.clear();
}

} // namespace nibbler
