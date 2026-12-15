#pragma once

// The Model view's column order: for each layer its own arrangement of the
// experts, learned from the tokens the server writes, so that experts the
// router often chooses one after the other, layer to layer, sit in nearby
// columns and a token's path runs down the grid instead of zigzagging.

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace nibbler {

// An expert's number says nothing about where it belongs: expert 17 of
// layer 3 has nothing to do with expert 17 of layer 4. The order is
// learned instead.
//
// The counts. Each token adds, for every two layers in a row, a weight to
// each pair (its expert of rank a in the upper layer, its expert of rank b
// in the lower): transitionWeight() -- 1 for the two rank-0 experts, the
// ones a path is drawn through, and kOtherRanks / ((1 + a)(1 + b)) for the
// other 63 pairs. Measured on 7,700 tokens the server wrote (code, prose,
// lists; 2026-12-14), laid out every 500 tokens and judged on the next
// 500: the paths step 29.6 columns a layer (87 in number order), a
// token's other experts sit 40 columns from its path's; the rank-0 pairs
// alone 30.0 and 43, all 64 pairs at 1/((1+a)(1+b)) 31.7 and 40, the same
// cubed 29.5 and 41. Weighting the other ranks fully makes every expert
// count and pulls the many with little evidence to the middle, where
// ranking them shuffles the rest. The counts are a dense float array, layers - 1
// times experts squared (10 MB for 40 x 256), decayed with a half-life of
// kHalfLifeTokens tokens: by a gain that grows instead, so a token costs
// its 64 x 39 additions and nothing else.
//
// The layout is the layered-graph barycentre method (Sugiyama's crossing
// reduction). From each pair of layers the kEdgesPerRow strongest
// transitions of each upper expert are taken; then a sweep down places
// every layer's experts at the weighted mean column of their predecessors
// in the layer above, and a sweep up at their successors' in the layer
// below, which also places layer 0. Each layer's means are then ranked into
// columns 0 to experts - 1. Until kSettleTokens tokens a layout runs
// kFirstSweeps sweeps freely; after that a single sweep pulled back to the
// order shown, with the weight of an average expert's transitions
// (kAnchor): an expert with little evidence stays where it is, the order
// settles rather than reshuffles. A layout that comes out mirrored against
// the order shown is turned round. And a layout is taken only
// where it lays the last kRecentTokens tokens' paths out at least kBetter
// straighter than the order shown: the barycentres of experts with little
// evidence wander a little with every token, and re-ranked they would
// shuffle the columns for nothing (seen in the tests: 2 to 3 places a
// layout, every layout, with nothing new learned). Measured on the same
// tokens, laid out every 500 as the page does: the next tokens' paths step
// 29 columns a layer, and a layout moves a column 6 places on average at
// first, under 2 after a dozen; the tests' planted highways stand still
// under a few more tokens.
//
// The order shown glides: setSorted() and a layout that moves columns move
// them over kGlideSeconds, eased, as a function of the time passed alone
// (advance()), so alike at any frame rate.
//
// It persists: serialize() writes the order and each row's kSavedEdgesPerRow
// strongest transitions, a few hundred kilobytes; deserialize() takes them
// back only where the format, version, shape and checksum all fit.
class ExpertOrder
{
public:
    // The weight of the other ranks' pairs against the rank-0 pair's 1.
    static constexpr float kOtherRanks = 0.1f;
    // Each upper expert's transitions the layout uses.
    static constexpr int kEdgesPerRow = 16;
    // And the file keeps.
    static constexpr int kSavedEdgesPerRow = 8;
    // The counts halve every this many tokens.
    static constexpr double kHalfLifeTokens = 100000.0;
    // The pull back to the order shown, in average experts' weights.
    static constexpr float kAnchor = 1.0f;
    // A layout is free, of kFirstSweeps sweeps unheld, until this many
    // tokens are counted.
    static constexpr int64_t kSettleTokens = 2000;
    // The sweeps of a free layout.
    static constexpr int kFirstSweeps = 4;
    // The tokens a layout from nothing waits for; and a later one, among
    // the recent tokens it is judged by.
    static constexpr int kLeastTokens = 64;
    // The last tokens a layout is judged by, and how much straighter it
    // has to lay their paths out to be taken: 5 %.
    static constexpr int kRecentTokens = 512;
    static constexpr double kBetter = 0.05;
    // How long columns take to glide to their new place.
    static constexpr double kGlideSeconds = 0.5;
    // The file's format.
    static constexpr uint32_t kFileVersion = 1;

    // A transition's weight, from an expert of rank `rankFrom` to one of
    // rank `rankTo` in the next layer.
    static float transitionWeight(int rankFrom, int rankTo);

    // The shape. A new one starts from nothing, every column in number
    // order; the same keeps everything.
    void setShape(int layers, int experts, int topK);
    int layers() const { return m_layers; }
    int experts() const { return m_experts; }
    int topK() const { return m_topK; }
    bool hasShape() const { return m_layers > 0 && m_experts > 0 && m_topK > 0; }

    // A token: its experts, layer-major, layers() * topK() of them, each
    // layer's by rank.
    void observe(const uint16_t* experts);
    // Tokens observed since the start from nothing, and since the last
    // layout.
    int64_t observedTokens() const { return m_tokens; }
    int64_t tokensSinceLayout() const { return m_sinceLayout; }

    // Lays the columns out again from the counts. Returns whether any
    // column moved; those glide to their place where the order is shown.
    // Nothing happens before kLeastTokens tokens, nor where the new layout
    // is not kBetter straighter for the recent tokens than the one shown.
    bool relayout();
    // Takes the strongest transitions of the next `pairs` pairs of layers,
    // in turn, for the next layout: the costly part of it, 10 ms for all
    // 39 pairs of a 40-layer model (measured, release build), so the page
    // spreads it over the answers between layouts, a pair each.
    void prepare(int pairs);

    // Forgets the counts and the order: every column back to its number.
    void reset();

    // The learned order shown, or the experts by number.
    void setSorted(bool sorted);
    bool sorted() const { return m_sorted; }

    // Lets `seconds` pass for the glide.
    void advance(double seconds);
    // Lets the glide run on to `clockSeconds`, a steady clock's reading:
    // by the time since the last reading, none on the first. What the
    // grids call each frame, so an order two grids show at once (the Model
    // view's and the tray flyout's) glides by the time passed, not twice
    // as fast.
    void advanceTo(double clockSeconds);
    bool animating() const { return m_gliding; }

    // The column an expert is drawn at now, gliding: 0 to experts() - 1,
    // fractional while it moves.
    float column(int layer, int expert) const { return m_shown[index(layer, expert)]; }
    // Its column in the learned order.
    int sortedColumn(int layer, int expert) const { return m_order[index(layer, expert)]; }
    // The expert drawn over `column` (fractional) in `layer`: the one
    // whose cell's centre is nearest; -1 outside the grid.
    int expertAt(int layer, float column) const;

    // The file: the order, the strongest transitions, the tokens counted.
    std::string serialize() const;
    // False, and nothing changed, where `data` is not a file of this
    // version and shape, or is damaged.
    bool deserialize(std::string_view data);
    bool save(const std::string& path) const;
    bool load(const std::string& path);

    // How far, in columns, a path steps from layer to layer on average in
    // the order shown: the token's rank-0 experts. For the tests and for
    // telling whether a layout reads.
    double meanStep(const uint16_t* experts) const;

private:
    size_t index(int layer, int expert) const
    {
        return static_cast<size_t>(layer) * static_cast<size_t>(m_experts) + static_cast<size_t>(expert);
    }
    size_t rowIndex(int pair, int from) const
    {
        return static_cast<size_t>(pair) * static_cast<size_t>(m_experts) + static_cast<size_t>(from);
    }
    // The column each expert is going to: its learned one, or its number.
    void startGlide();
    void extractPair(int pair);
    void place(int layer, float anchor);
    void identityOrder();
    // The recent tokens' mean path step with each expert at `columns`.
    double recentStep(const float* columns) const;

    int m_layers = 0;
    int m_experts = 0;
    int m_topK = 0;
    bool m_sorted = true;

    // [pair][from][to], scaled by m_gain.
    std::vector<float> m_counts;
    double m_gain = 1.0;
    int64_t m_tokens = 0;
    int64_t m_sinceLayout = 0;
    // The recent tokens' rank-0 experts, a ring of kRecentTokens paths.
    std::vector<uint16_t> m_recent;
    int m_recentHead = 0;
    int m_recentCount = 0;
    // Whether the next layout starts from nothing.
    bool m_fresh = true;

    // Each expert's column in the learned order; and which expert is in
    // each column, per layer.
    std::vector<uint16_t> m_order;
    std::vector<uint16_t> m_atColumn;

    // The glide: from, to and now, per expert.
    std::vector<float> m_from;
    std::vector<float> m_to;
    std::vector<float> m_shown;
    double m_glide = 0.0;
    bool m_gliding = false;
    // advanceTo()'s last reading; below zero, none yet.
    double m_clock = -1.0;

    // The layout's working space, sized with the shape.
    std::vector<uint16_t> m_edgeTo;
    std::vector<float> m_edgeWeight;
    std::vector<uint8_t> m_edgeCount;
    // Which pairs prepare() has taken since the last layout, and its next.
    std::vector<uint8_t> m_extracted;
    int m_nextPair = 0;
    std::vector<float> m_x;
    std::vector<float> m_anchorX;
    std::vector<float> m_num;
    std::vector<float> m_den;
    std::vector<float> m_key;
    std::vector<uint16_t> m_rank;
};

} // namespace nibbler
