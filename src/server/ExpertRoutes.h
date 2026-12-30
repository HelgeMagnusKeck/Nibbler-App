#pragma once

// The server's expert routes (GET /api/routes): which of the model's
// routed experts each token it writes goes through, read, counted and
// played out for the Model view page.

#include <array>
#include <cstdint>
#include <deque>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace nibbler {

// A token the server wrote and the experts it went through: for each MoE
// layer in turn, the `topK` experts the router chose (layer-major, as the
// server sends them).
struct RouteToken {
    int64_t seq = 0;
    int slot = 0;
    int id = 0;
    std::string text;
    std::vector<uint16_t> experts;
};

// One answer of /api/routes?since=<seq>:
//
//   {"model":"id","layers":L,"experts":E,"top_k":K,"next":<seq>,"dropped":<bool>,
//    "tokens":[{"seq":N,"slot":S,"id":T,"text":"...","experts":[L * K ints]}]}
struct RoutesReply {
    enum class Status {
        // Read; `tokens` may be empty.
        Ok,
        // No model is loaded that has routes to report.
        Unsupported,
        // No answer at all: nothing listens, or it timed out.
        Unreachable,
        // An answer that is not the route's: another status, or a body
        // without its fields. `error` says what.
        Invalid,
    };

    Status status = Status::Invalid;
    // The model whose routes they are.
    std::string model;
    int layers = 0;
    int experts = 0;
    // Experts per layer and token.
    int topK = 0;
    // The seq to ask with next time.
    int64_t next = 0;
    // The server let tokens go that were not asked for in time.
    bool dropped = false;
    std::vector<RouteToken> tokens;
    std::string error;

    bool ok() const { return status == Status::Ok; }
};

// Reads an answer of the route: `httpStatus` 0 for none. A token whose
// fields are missing or wrong -- its experts not `layers` lists of the
// same length as the first token's, or an expert past `experts` -- is
// left out; the reply's own fields missing make it Invalid.
RoutesReply parseRoutes(int httpStatus, std::string_view body);

// Tokens a second from the server's running count of tokens (the routes'
// `next`), sampled at each answer: the count's growth over the last
// second.
class TokenRate
{
public:
    // How far back the rate looks.
    static constexpr double kWindowSeconds = 1.0;

    // The count as it stood at `seconds` (any steady clock). The first
    // sample only sets where it stands. A count that goes back -- a server
    // started again -- starts over from it.
    void add(double seconds, int64_t count);
    void reset() { m_samples.clear(); }

    // Over the samples of the last kWindowSeconds; 0 before two samples,
    // and once the count has stood still for the window.
    double perSecond() const;

private:
    std::deque<std::pair<double, int64_t>> m_samples;
};

// The routes as the page shows them: each layer's experts' heat -- 1 when
// the latest token used it, fading over about a second -- how many of the
// last kWindow tokens used each, how many distinct experts each layer used
// over the last kShareWindow tokens, and the last tokens' text.
//
// Tokens arrive in bursts, one answer every 50 ms; push() queues them and
// advance() plays them out over the frames, so the grid moves token by
// token rather than in jumps. Everything is sized when the shape is set,
// so playing tokens out allocates nothing but the texts.
//
// A slot filter (setSlotFilter()) keeps only one request's tokens; the
// slots seen lately are kept either way, for the page's selector.
//
// The paths: the newest kTrailPaths played tokens make the trail, each
// path's strength falling with its age in tokens -- an age that glides to
// its whole number as tokens come rather than jumping -- and all of them
// fading once tokens stop. One of the recent tokens can be hovered and one
// pinned; the pinned one's experts are copied, so its path stays when it
// has left the recent tokens.
class ExpertActivity
{
public:
    // The tokens each expert's use is counted over (the tooltip's "of the
    // last 256 tokens").
    static constexpr int kWindow = 256;
    // The tokens each layer's share of distinct experts is taken over.
    static constexpr int kShareWindow = 32;
    // The tokens whose text is kept.
    static constexpr int kRecentTokens = 60;
    // Heat falls by e every this many seconds: from 1 to 3.6 % in a second.
    static constexpr double kFadeTau = 0.3;
    // How long a queue of tokens takes to play out: about an answer's
    // interval, so the grid keeps up with the server.
    static constexpr double kPlayoutSeconds = 0.08;
    // No token for this long: nothing is being written.
    static constexpr double kIdleSeconds = 1.5;
    // A slot not seen for this long leaves the selector.
    static constexpr double kSlotSeconds = 30.0;
    // The filter's "every slot".
    static constexpr int kAllSlots = -1;
    // The paths in the trail: the newest token's and the 8 before it.
    static constexpr int kTrailPaths = 9;
    // A path's age glides to its whole number by e every this many
    // seconds: a new token pushes the older paths back smoothly.
    static constexpr double kTrailGlideTau = 0.06;
    // The trail stays at full strength this long after the last token,
    // then fades as the heat does (kFadeTau).
    static constexpr double kTrailHoldSeconds = 0.3;
    // "No token" for hover and pin.
    static constexpr int64_t kNoToken = -1;

    // What heat falls to over `seconds`: exp(-seconds / kFadeTau), so a
    // second in one step fades as much as in sixty.
    static float fadeFactor(double seconds);

    // The grid's shape. A new shape clears everything; the same one keeps
    // it.
    void setShape(int layers, int experts, int topK);
    int layers() const { return m_layers; }
    int experts() const { return m_experts; }
    int topK() const { return m_topK; }
    bool hasShape() const { return m_layers > 0 && m_experts > 0 && m_topK > 0; }

    // Only `slot`'s tokens from now on, or every slot's (kAllSlots).
    // Changing it starts the grid, the counts and the text over.
    void setSlotFilter(int slot);
    int slotFilter() const { return m_filter; }
    // Whether a token of `slot` passes the filter.
    bool accepts(int slot) const { return m_filter == kAllSlots || slot == m_filter; }

    // A token the server wrote, in seq order. Queued for advance() where it
    // passes the filter and matches the shape; its slot is noted anyway.
    void push(const RouteToken& token);
    // Lets `seconds` pass: heat fades, and queued tokens play out -- each
    // played token's experts at full heat, counted, its text kept.
    void advance(double seconds);
    // Plays every queued token out at once, without time passing.
    void flush();

    // ---- what the page draws ----
    float heat(int layer, int expert) const { return m_heat[index(layer, expert)]; }
    const std::vector<float>& heatGrid() const { return m_heat; }
    // The latest played token's experts, layer-major; empty before one.
    const std::vector<uint16_t>& currentExperts() const { return m_current; }
    // How many of the last windowTokens() tokens used the expert.
    int uses(int layer, int expert) const { return m_uses[index(layer, expert)]; }
    // The tokens the uses are counted over: kWindow, fewer at the start.
    int windowTokens() const { return m_ringCount; }
    // The share of the layer's experts the last kShareWindow tokens (or
    // fewer, at the start) used, 0 to 1.
    double distinctShare(int layer) const;
    // The last kRecentTokens tokens' texts, oldest first, made fit for one
    // line: a line break as a pilcrow, tabs and other controls as spaces.
    const std::deque<std::string>& recentText() const { return m_recent; }
    // Tokens waiting to be played.
    int queued() const { return static_cast<int>(m_queue.size()); }
    // Whether no token has been played for kIdleSeconds -- or none ever.
    bool idle() const;
    // Whether the grid still moves: tokens queued, or heat still fading.
    bool animating() const;
    // The slots seen in the last kSlotSeconds, in order.
    std::vector<int> recentSlots() const;

    // A token's text made fit for one line, as recentText() keeps it.
    static std::string lineText(std::string_view text);

    // ---- the paths ----
    // The recent token at `index` (0 the oldest, as recentText()): its seq
    // and its experts, layer-major, layers() * topK() of them.
    int64_t recentSeq(int index) const;
    const uint16_t* recentExperts(int index) const;
    // The recent token with `seq`'s index; -1 where it is not among them.
    int recentIndexOf(int64_t seq) const;
    // A path's expert in `layer`: the router's first choice, rank 0.
    int rankZero(const uint16_t* experts, int layer) const { return experts[static_cast<size_t>(layer) * static_cast<size_t>(m_topK)]; }

    // The paths in the trail now: kTrailPaths, fewer at the start.
    int trailCount() const;
    // The trail's path `age` tokens old (0 the newest): its experts, its
    // seq, and its strength, 0 to 1 -- falling with its gliding age, and
    // with the time since the last token.
    const uint16_t* trailExperts(int age) const;
    int64_t trailSeq(int age) const;
    float trailStrength(int age) const;
    // The gliding age itself.
    float trailAge(int age) const { return m_trailAge[static_cast<size_t>(age)]; }
    // What every path's strength is multiplied by: 1 while tokens come,
    // falling once they stop.
    float trailFade() const;

    // The recent token the pointer is over (its seq), or kNoToken.
    void setHovered(int64_t seq) { m_hovered = seq; }
    int64_t hoveredSeq() const { return m_hovered; }
    // The hovered token's experts; null with none, or where it has left
    // the recent tokens.
    const uint16_t* hoveredExperts() const;

    // A click on the recent token at `index`: pins it, or unpins it where
    // it is the one pinned. Returns whether a token is pinned after.
    bool togglePin(int index);
    // Pins the recent token at `index` (its experts and text copied).
    void pin(int index);
    void clearPin();
    bool hasPin() const { return m_pinnedSeq != kNoToken; }
    int64_t pinnedSeq() const { return m_pinnedSeq; }
    const std::string& pinnedText() const { return m_pinnedText; }
    // The pinned token's experts; null with none.
    const uint16_t* pinnedExperts() const { return hasPin() ? m_pinned.data() : nullptr; }

private:
    size_t index(int layer, int expert) const
    {
        return static_cast<size_t>(layer) * static_cast<size_t>(m_experts) + static_cast<size_t>(expert);
    }
    void clear();
    void play(const RouteToken& token);

    int m_layers = 0;
    int m_experts = 0;
    int m_topK = 0;
    int m_filter = kAllSlots;
    double m_clock = 0.0;
    // When the last token was played; below zero before the first.
    double m_lastPlayed = -1.0;

    std::vector<float> m_heat;
    std::vector<uint16_t> m_current;
    // How many tokens of the window used each expert, and of the share's
    // window; and each layer's distinct experts in the share's window.
    std::vector<uint16_t> m_uses;
    std::vector<uint16_t> m_shareUses;
    std::vector<int> m_distinct;
    // The window's tokens' experts, kWindow of them in a ring.
    std::vector<uint16_t> m_ring;
    int m_ringHead = 0;
    int m_ringCount = 0;

    std::deque<RouteToken> m_queue;
    std::deque<std::string> m_recent;
    // The recent tokens' seqs, alongside m_recent. Their experts are the
    // ring's newest: kRecentTokens is well inside kWindow.
    std::deque<int64_t> m_recentSeq;
    // Each trail path's gliding age, the newest first.
    std::array<float, kTrailPaths> m_trailAge {};
    int64_t m_hovered = kNoToken;
    int64_t m_pinnedSeq = kNoToken;
    std::string m_pinnedText;
    std::vector<uint16_t> m_pinned;
    // Each slot seen and when it was last.
    std::vector<std::pair<int, double>> m_slots;
};

} // namespace nibbler
