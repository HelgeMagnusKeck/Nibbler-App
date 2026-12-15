// The Model view's learned column order: transition counts, the barycentre
// layout, the glide and the file (ExpertOrder.h).

#include "ExpertOrder.h"

#include "core/utils/Paths.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace nibbler {

namespace {

constexpr char kMagic[8] = { 'N', 'B', 'X', 'O', 'R', 'D', 'E', 'R' };
// The gain is folded into the counts before it grows past this: a float
// count then still takes a token's weight to seven digits.
constexpr double kMaxGain = 1.0e6;

void putU8(std::string& out, uint8_t v)
{
    out.push_back(static_cast<char>(v));
}

void putU16(std::string& out, uint16_t v)
{
    out.push_back(static_cast<char>(v & 0xFF));
    out.push_back(static_cast<char>(v >> 8));
}

void putU32(std::string& out, uint32_t v)
{
    for (int i = 0; i < 4; ++i)
        out.push_back(static_cast<char>((v >> (8 * i)) & 0xFF));
}

void putU64(std::string& out, uint64_t v)
{
    for (int i = 0; i < 8; ++i)
        out.push_back(static_cast<char>((v >> (8 * i)) & 0xFF));
}

void putF32(std::string& out, float v)
{
    uint32_t bits = 0;
    std::memcpy(&bits, &v, sizeof bits);
    putU32(out, bits);
}

uint32_t fnv1a(std::string_view data)
{
    uint32_t h = 2166136261u;
    for (const char c : data) {
        h ^= static_cast<uint8_t>(c);
        h *= 16777619u;
    }
    return h;
}

// Reads little-endian values off the front of a buffer; once one does not
// fit, every later read fails too.
struct Reader {
    std::string_view data;
    size_t at = 0;
    bool good = true;

    bool take(size_t n)
    {
        if (!good || data.size() - at < n) {
            good = false;
            return false;
        }
        return true;
    }
    uint64_t le(size_t n)
    {
        if (!take(n))
            return 0;
        uint64_t v = 0;
        for (size_t i = 0; i < n; ++i)
            v |= static_cast<uint64_t>(static_cast<uint8_t>(data[at + i])) << (8 * i);
        at += n;
        return v;
    }
    float f32()
    {
        const uint32_t bits = static_cast<uint32_t>(le(4));
        float v = 0.0f;
        std::memcpy(&v, &bits, sizeof v);
        return v;
    }
};

} // namespace

float ExpertOrder::transitionWeight(int rankFrom, int rankTo)
{
    if (rankFrom == 0 && rankTo == 0)
        return 1.0f;
    return kOtherRanks / static_cast<float>((1 + rankFrom) * (1 + rankTo));
}

void ExpertOrder::setShape(int layers, int experts, int topK)
{
    if (layers == m_layers && experts == m_experts && topK == m_topK)
        return;
    m_layers = std::max(0, layers);
    // Columns are kept as 16-bit numbers.
    m_experts = std::clamp(experts, 0, 65535);
    m_topK = std::max(0, topK);
    const size_t cells = static_cast<size_t>(m_layers) * static_cast<size_t>(m_experts);
    const size_t rows = static_cast<size_t>(std::max(0, m_layers - 1)) * static_cast<size_t>(m_experts);
    m_counts.assign(rows * static_cast<size_t>(m_experts), 0.0f);
    m_gain = 1.0;
    m_tokens = 0;
    m_sinceLayout = 0;
    m_fresh = true;
    m_order.assign(cells, 0);
    m_atColumn.assign(cells, 0);
    m_from.assign(cells, 0.0f);
    m_to.assign(cells, 0.0f);
    m_shown.assign(cells, 0.0f);
    m_edgeTo.assign(rows * kEdgesPerRow, 0);
    m_edgeWeight.assign(rows * kEdgesPerRow, 0.0f);
    m_edgeCount.assign(rows, 0);
    m_extracted.assign(static_cast<size_t>(std::max(0, m_layers - 1)), 0);
    m_nextPair = 0;
    m_x.assign(cells, 0.0f);
    m_anchorX.assign(cells, 0.0f);
    m_num.assign(static_cast<size_t>(m_experts), 0.0f);
    m_den.assign(static_cast<size_t>(m_experts), 0.0f);
    m_key.assign(static_cast<size_t>(m_experts), 0.0f);
    m_rank.assign(static_cast<size_t>(m_experts), 0);
    m_recent.assign(static_cast<size_t>(kRecentTokens) * static_cast<size_t>(m_layers), 0);
    m_recentHead = 0;
    m_recentCount = 0;
    identityOrder();
    for (size_t i = 0; i < cells; ++i)
        m_shown[i] = m_to[i] = m_from[i] = static_cast<float>(m_order[i]);
    m_glide = 0.0;
    m_gliding = false;
}

void ExpertOrder::identityOrder()
{
    for (int layer = 0; layer < m_layers; ++layer)
        for (int e = 0; e < m_experts; ++e) {
            m_order[index(layer, e)] = static_cast<uint16_t>(e);
            m_atColumn[index(layer, e)] = static_cast<uint16_t>(e);
        }
}

void ExpertOrder::observe(const uint16_t* experts)
{
    if (!experts || !hasShape() || m_layers < 2)
        return;
    const int perToken = m_layers * m_topK;
    for (int i = 0; i < perToken; ++i)
        if (experts[i] >= m_experts)
            return;
    // The decay: later tokens weigh more, by a gain that doubles every
    // kHalfLifeTokens, rather than every count shrinking each token.
    static const double growth = std::exp(std::log(2.0) / kHalfLifeTokens);
    m_gain *= growth;
    if (m_gain > kMaxGain) {
        const float scale = static_cast<float>(1.0 / m_gain);
        for (float& c : m_counts)
            c *= scale;
        m_gain = 1.0;
    }
    const float gain = static_cast<float>(m_gain);
    for (int pair = 0; pair + 1 < m_layers; ++pair) {
        const uint16_t* up = experts + static_cast<size_t>(pair) * static_cast<size_t>(m_topK);
        const uint16_t* down = up + m_topK;
        for (int a = 0; a < m_topK; ++a) {
            float* row = m_counts.data() + rowIndex(pair, up[a]) * static_cast<size_t>(m_experts);
            for (int b = 0; b < m_topK; ++b)
                row[down[b]] += transitionWeight(a, b) * gain;
        }
    }
    // Its path, for judging a layout by.
    uint16_t* path = m_recent.data() + static_cast<size_t>(m_recentHead) * static_cast<size_t>(m_layers);
    for (int layer = 0; layer < m_layers; ++layer)
        path[layer] = experts[static_cast<size_t>(layer) * static_cast<size_t>(m_topK)];
    m_recentHead = (m_recentHead + 1) % kRecentTokens;
    m_recentCount = std::min(m_recentCount + 1, kRecentTokens);
    ++m_tokens;
    ++m_sinceLayout;
}

double ExpertOrder::recentStep(const float* columns) const
{
    double sum = 0.0;
    for (int t = 0; t < m_recentCount; ++t) {
        const uint16_t* path = m_recent.data() + static_cast<size_t>(t) * static_cast<size_t>(m_layers);
        for (int layer = 0; layer + 1 < m_layers; ++layer)
            sum += std::abs(columns[index(layer + 1, path[layer + 1])] - columns[index(layer, path[layer])]);
    }
    return m_recentCount > 0 ? sum / (static_cast<double>(m_recentCount) * (m_layers - 1)) : 0.0;
}

void ExpertOrder::prepare(int pairs)
{
    const int count = std::max(0, m_layers - 1);
    for (int i = 0; i < pairs && count > 0; ++i) {
        extractPair(m_nextPair);
        m_nextPair = (m_nextPair + 1) % count;
    }
}

void ExpertOrder::extractPair(int pair)
{
    m_extracted[static_cast<size_t>(pair)] = 1;
    const size_t first = rowIndex(pair, 0);
    for (size_t r = first; r < first + static_cast<size_t>(m_experts); ++r) {
        const float* row = m_counts.data() + r * static_cast<size_t>(m_experts);
        uint16_t* to = m_edgeTo.data() + r * kEdgesPerRow;
        float* weight = m_edgeWeight.data() + r * kEdgesPerRow;
        int n = 0;
        // The strongest, kept in falling order by insertion: most of a
        // row is zero or below the last kept.
        for (int b = 0; b < m_experts; ++b) {
            const float v = row[b];
            if (v <= 0.0f || (n == kEdgesPerRow && v <= weight[n - 1]))
                continue;
            int at = n < kEdgesPerRow ? n++ : n - 1;
            while (at > 0 && weight[at - 1] < v) {
                weight[at] = weight[at - 1];
                to[at] = to[at - 1];
                --at;
            }
            weight[at] = v;
            to[at] = static_cast<uint16_t>(b);
        }
        m_edgeCount[r] = static_cast<uint8_t>(n);
    }
}

void ExpertOrder::place(int layer, float anchor)
{
    // The pull back to where it was shown, as heavy as `anchor` average
    // experts' evidence: little evidence moves an expert little.
    double total = 0.0;
    int weighed = 0;
    for (int e = 0; e < m_experts; ++e)
        if (m_den[static_cast<size_t>(e)] > 0.0f) {
            total += m_den[static_cast<size_t>(e)];
            ++weighed;
        }
    const float lambda = weighed > 0 ? anchor * static_cast<float>(total / weighed) : 0.0f;
    float* x = m_x.data() + index(layer, 0);
    const float* old = m_anchorX.data() + index(layer, 0);
    for (int e = 0; e < m_experts; ++e) {
        const size_t i = static_cast<size_t>(e);
        const float den = m_den[i] + lambda;
        m_key[i] = den > 0.0f ? (m_num[i] + lambda * old[i]) / den : x[i];
        m_rank[i] = static_cast<uint16_t>(e);
    }
    // Ranked into columns; ties keep their present order.
    std::sort(m_rank.begin(), m_rank.end(), [&](uint16_t a, uint16_t b) {
        return m_key[a] < m_key[b] || (m_key[a] == m_key[b] && x[a] < x[b]);
    });
    for (int c = 0; c < m_experts; ++c)
        x[m_rank[static_cast<size_t>(c)]] = static_cast<float>(c);
}

bool ExpertOrder::relayout()
{
    if (!hasShape() || m_layers < 2 || m_tokens < kLeastTokens)
        return false;
    // The pairs not taken since the last layout; prepare() has usually
    // taken them all.
    for (int pair = 0; pair + 1 < m_layers; ++pair)
        if (!m_extracted[static_cast<size_t>(pair)])
            extractPair(pair);
    std::fill(m_extracted.begin(), m_extracted.end(), uint8_t { 0 });
    const size_t cells = m_x.size();
    for (size_t i = 0; i < cells; ++i)
        m_anchorX[i] = m_x[i] = static_cast<float>(m_order[i]);
    // Until kSettleTokens the evidence is thin and the order is laid out
    // freely each time; after it, a sweep held to the order shown.
    const bool unheld = m_fresh || m_tokens < kSettleTokens;
    const int sweeps = unheld ? kFirstSweeps : 1;
    const float anchor = unheld ? 0.0f : kAnchor;

    for (int sweep = 0; sweep < sweeps; ++sweep) {
        // Down: each layer from its predecessors above.
        for (int layer = 1; layer < m_layers; ++layer) {
            std::fill(m_num.begin(), m_num.end(), 0.0f);
            std::fill(m_den.begin(), m_den.end(), 0.0f);
            const float* above = m_x.data() + index(layer - 1, 0);
            for (int a = 0; a < m_experts; ++a) {
                const size_t r = rowIndex(layer - 1, a);
                const float xa = above[a];
                for (int k = 0; k < m_edgeCount[r]; ++k) {
                    const float w = m_edgeWeight[r * kEdgesPerRow + static_cast<size_t>(k)];
                    const uint16_t b = m_edgeTo[r * kEdgesPerRow + static_cast<size_t>(k)];
                    m_num[b] += w * xa;
                    m_den[b] += w;
                }
            }
            place(layer, anchor);
        }
        // Up: each layer from its successors below, layer 0 last.
        for (int layer = m_layers - 2; layer >= 0; --layer) {
            const float* below = m_x.data() + index(layer + 1, 0);
            for (int a = 0; a < m_experts; ++a) {
                const size_t r = rowIndex(layer, a);
                float num = 0.0f;
                float den = 0.0f;
                for (int k = 0; k < m_edgeCount[r]; ++k) {
                    const float w = m_edgeWeight[r * kEdgesPerRow + static_cast<size_t>(k)];
                    num += w * below[m_edgeTo[r * kEdgesPerRow + static_cast<size_t>(k)]];
                    den += w;
                }
                m_num[static_cast<size_t>(a)] = num;
                m_den[static_cast<size_t>(a)] = den;
            }
            place(layer, anchor);
        }
    }

    // A layout read right to left is as good as left to right, and a
    // free one may come out either way: the way nearer the order shown,
    // so the grid does not flip over (seen live, 2026-12-14). m_anchorX
    // is still the order shown.
    double kept = 0.0;
    double flipped = 0.0;
    const float last = static_cast<float>(m_experts - 1);
    for (size_t i = 0; i < cells; ++i) {
        kept += std::abs(m_x[i] - m_anchorX[i]);
        flipped += std::abs(last - m_x[i] - m_anchorX[i]);
    }
    if (flipped < kept)
        for (float& x : m_x)
            x = last - x;

    // Taken only where it lays the last tokens' paths out clearly
    // straighter than the order shown: a layout that only reshuffles what
    // little evidence there is moves nothing.
    const bool fresh = m_fresh;
    m_fresh = false;
    m_sinceLayout = 0;
    if (!fresh) {
        if (m_recentCount < kLeastTokens)
            return false;
        if (recentStep(m_x.data()) >= recentStep(m_anchorX.data()) * (1.0 - kBetter))
            return false;
    }
    bool moved = false;
    for (int layer = 0; layer < m_layers; ++layer)
        for (int e = 0; e < m_experts; ++e) {
            const size_t i = index(layer, e);
            const uint16_t c = static_cast<uint16_t>(m_x[i]);
            moved = moved || c != m_order[i];
            m_order[i] = c;
            m_atColumn[index(layer, c)] = static_cast<uint16_t>(e);
        }
    if (moved && m_sorted)
        startGlide();
    return moved;
}

void ExpertOrder::reset()
{
    std::fill(m_counts.begin(), m_counts.end(), 0.0f);
    m_gain = 1.0;
    m_tokens = 0;
    m_sinceLayout = 0;
    m_recentHead = 0;
    m_recentCount = 0;
    m_fresh = true;
    identityOrder();
    startGlide();
}

void ExpertOrder::setSorted(bool sorted)
{
    if (sorted == m_sorted)
        return;
    m_sorted = sorted;
    startGlide();
}

void ExpertOrder::startGlide()
{
    bool differs = false;
    for (int layer = 0; layer < m_layers; ++layer)
        for (int e = 0; e < m_experts; ++e) {
            const size_t i = index(layer, e);
            m_from[i] = m_shown[i];
            m_to[i] = static_cast<float>(m_sorted ? m_order[i] : e);
            differs = differs || m_from[i] != m_to[i];
        }
    m_glide = 0.0;
    m_gliding = differs;
}

void ExpertOrder::advance(double seconds)
{
    if (!m_gliding || seconds <= 0.0)
        return;
    m_glide = std::min(1.0, m_glide + seconds / kGlideSeconds);
    // Eased in and out: a function of the time passed alone.
    const float t = static_cast<float>(m_glide);
    const float eased = t * t * (3.0f - 2.0f * t);
    const size_t cells = m_shown.size();
    if (m_glide >= 1.0) {
        std::copy(m_to.begin(), m_to.end(), m_shown.begin());
        m_gliding = false;
        return;
    }
    for (size_t i = 0; i < cells; ++i)
        m_shown[i] = m_from[i] + (m_to[i] - m_from[i]) * eased;
}

void ExpertOrder::advanceTo(double clockSeconds)
{
    if (m_clock >= 0.0 && clockSeconds > m_clock)
        advance(clockSeconds - m_clock);
    m_clock = std::max(m_clock, clockSeconds);
}

int ExpertOrder::expertAt(int layer, float column) const
{
    if (layer < 0 || layer >= m_layers || !(column >= 0.0f) || column >= static_cast<float>(m_experts))
        return -1;
    if (!m_gliding) {
        const int c = static_cast<int>(column);
        return m_sorted ? m_atColumn[index(layer, c)] : c;
    }
    int best = -1;
    float nearest = 0.0f;
    for (int e = 0; e < m_experts; ++e) {
        const float d = std::abs(m_shown[index(layer, e)] + 0.5f - column);
        if (best < 0 || d < nearest) {
            best = e;
            nearest = d;
        }
    }
    return best;
}

double ExpertOrder::meanStep(const uint16_t* experts) const
{
    if (!experts || !hasShape() || m_layers < 2)
        return 0.0;
    double sum = 0.0;
    for (int layer = 0; layer + 1 < m_layers; ++layer) {
        const int a = experts[static_cast<size_t>(layer) * static_cast<size_t>(m_topK)];
        const int b = experts[static_cast<size_t>(layer + 1) * static_cast<size_t>(m_topK)];
        sum += std::abs(m_to[index(layer + 1, b)] - m_to[index(layer, a)]);
    }
    return sum / (m_layers - 1);
}

// ---- the file ----
//
//   "NBXORDER"  u32 version  u32 layers  u32 experts  u64 tokens
//   u16 column[layers][experts]
//   per row [layers - 1][experts]: u8 n, n x (u16 to, f32 weight)
//   u32 FNV-1a of everything before it
//
// Little-endian; the weights as the counts would be with the gain at 1.

std::string ExpertOrder::serialize() const
{
    std::string out;
    if (!hasShape())
        return out;
    out.reserve(32 + m_order.size() * 2 + m_edgeCount.size() * (1 + kSavedEdgesPerRow * 6));
    out.append(kMagic, sizeof kMagic);
    putU32(out, kFileVersion);
    putU32(out, static_cast<uint32_t>(m_layers));
    putU32(out, static_cast<uint32_t>(m_experts));
    putU64(out, static_cast<uint64_t>(m_tokens));
    for (const uint16_t c : m_order)
        putU16(out, c);
    const size_t rows = static_cast<size_t>(std::max(0, m_layers - 1)) * static_cast<size_t>(m_experts);
    const float scale = static_cast<float>(1.0 / m_gain);
    float best[kSavedEdgesPerRow];
    uint16_t to[kSavedEdgesPerRow];
    for (size_t r = 0; r < rows; ++r) {
        const float* row = m_counts.data() + r * static_cast<size_t>(m_experts);
        int n = 0;
        for (int b = 0; b < m_experts; ++b) {
            const float v = row[b];
            if (v <= 0.0f || (n == kSavedEdgesPerRow && v <= best[n - 1]))
                continue;
            int at = n < kSavedEdgesPerRow ? n++ : n - 1;
            while (at > 0 && best[at - 1] < v) {
                best[at] = best[at - 1];
                to[at] = to[at - 1];
                --at;
            }
            best[at] = v;
            to[at] = static_cast<uint16_t>(b);
        }
        putU8(out, static_cast<uint8_t>(n));
        for (int k = 0; k < n; ++k) {
            putU16(out, to[k]);
            putF32(out, best[k] * scale);
        }
    }
    putU32(out, fnv1a(out));
    return out;
}

bool ExpertOrder::deserialize(std::string_view data)
{
    if (!hasShape() || data.size() < sizeof kMagic + 4 + 4 + 4 + 8 + 4)
        return false;
    const std::string_view body = data.substr(0, data.size() - 4);
    Reader trailer { data, data.size() - 4 };
    if (static_cast<uint32_t>(trailer.le(4)) != fnv1a(body))
        return false;
    if (std::memcmp(body.data(), kMagic, sizeof kMagic) != 0)
        return false;
    Reader in { body, sizeof kMagic };
    const uint32_t version = static_cast<uint32_t>(in.le(4));
    const uint32_t layers = static_cast<uint32_t>(in.le(4));
    const uint32_t experts = static_cast<uint32_t>(in.le(4));
    const uint64_t tokens = in.le(8);
    if (!in.good || version != kFileVersion || layers != static_cast<uint32_t>(m_layers)
        || experts != static_cast<uint32_t>(m_experts) || tokens > static_cast<uint64_t>(std::numeric_limits<int64_t>::max()))
        return false;

    // Read into the working space first: nothing changes unless all of it
    // is good.
    const size_t cells = m_order.size();
    std::vector<uint16_t> order(cells);
    std::vector<uint8_t> seen(static_cast<size_t>(m_experts));
    for (int layer = 0; layer < m_layers; ++layer) {
        std::fill(seen.begin(), seen.end(), uint8_t { 0 });
        for (int e = 0; e < m_experts; ++e) {
            const uint64_t c = in.le(2);
            if (!in.good || c >= static_cast<uint64_t>(m_experts) || seen[c])
                return false;
            seen[c] = 1;
            order[index(layer, e)] = static_cast<uint16_t>(c);
        }
    }
    const size_t rows = static_cast<size_t>(m_layers - 1) * static_cast<size_t>(m_experts);
    struct Edge {
        uint32_t cell;
        float weight;
    };
    std::vector<Edge> edges;
    edges.reserve(rows * 2);
    for (size_t r = 0; r < rows; ++r) {
        const uint64_t n = in.le(1);
        if (!in.good || n > static_cast<uint64_t>(kSavedEdgesPerRow))
            return false;
        for (uint64_t k = 0; k < n; ++k) {
            const uint64_t b = in.le(2);
            const float w = in.f32();
            if (!in.good || b >= static_cast<uint64_t>(m_experts) || !std::isfinite(w) || w < 0.0f)
                return false;
            edges.push_back({ static_cast<uint32_t>(r * static_cast<size_t>(m_experts) + b), w });
        }
    }
    if (!in.good || in.at != body.size())
        return false;

    std::fill(m_counts.begin(), m_counts.end(), 0.0f);
    for (const Edge& edge : edges)
        m_counts[edge.cell] = edge.weight;
    m_gain = 1.0;
    m_tokens = static_cast<int64_t>(tokens);
    m_sinceLayout = 0;
    m_recentHead = 0;
    m_recentCount = 0;
    m_fresh = false;
    m_order = std::move(order);
    for (int layer = 0; layer < m_layers; ++layer)
        for (int e = 0; e < m_experts; ++e)
            m_atColumn[index(layer, m_order[index(layer, e)])] = static_cast<uint16_t>(e);
    for (int layer = 0; layer < m_layers; ++layer)
        for (int e = 0; e < m_experts; ++e) {
            const size_t i = index(layer, e);
            m_shown[i] = m_from[i] = m_to[i] = static_cast<float>(m_sorted ? m_order[i] : e);
        }
    m_gliding = false;
    m_glide = 0.0;
    return true;
}

bool ExpertOrder::save(const std::string& path) const
{
    if (path.empty() || !hasShape())
        return false;
    Paths::makePath(Paths::parentDir(path));
    return Paths::writeFileAtomically(path, serialize());
}

bool ExpertOrder::load(const std::string& path)
{
    std::string data;
    if (path.empty() || !Paths::readFile(path, &data))
        return false;
    return deserialize(data);
}

} // namespace nibbler
