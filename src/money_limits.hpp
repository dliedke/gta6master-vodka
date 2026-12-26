#pragma once
#include <cstdint>
#include <span>

// The game's limits for money, as they are in its item catalog: the money item has one row per slot money can lie in, and
// the pocket and every BuckMe tier the story unlocks are such slots. No game dependency (tests/money_limits.cpp).
namespace money_limits {
struct Row {
    std::int64_t limit;  // -1: none
    std::uint32_t slot, unused;
};
static_assert(sizeof(Row) == 16);
struct Rule {
    std::uint32_t slot;
    std::int64_t game, raised;
};
// Pocket and bank stay below 2^31 together, for scripts that count in 32 bits. Any four tiers hold the most the trainer
// pays in (999,999,999), and they are finite because the game's own tiers are.
constexpr std::int64_t pocket_raised = 999999999, tier_raised = 250000000;
constexpr Rule rules[]{
    {0xF8248DC6, 20000, pocket_raised},
    {0x5A709045, 5000, tier_raised},
    {0x006854CF, 15000, tier_raised},
    {0x81CC2559, 85000, tier_raised},
    {0x3F3827B5, 100000, tier_raised},
    {0x9E5F7B71, 400000, tier_raised},
    {0x33AFF5CF, 1500000, tier_raised},
    // Not 0x937A1270 (5,000): BuckMe shares it with the family savings, whose $2,000,000 are a goal of the story.
};
struct Result {
    int changed{};  // rows written now
    int held{};     // rows that have the wanted limit, those included
};
// Writes the raised limits, or the game's own. A row with any other value is somebody else's and stays as it is.
inline Result apply(std::span<Row> rows, bool raise) noexcept {
    Result result;
    for (auto& row : rows)
        for (const auto& rule : rules) {
            if (row.slot != rule.slot) continue;
            const auto wanted = raise ? rule.raised : rule.game;
            if (row.limit == (raise ? rule.game : rule.raised)) {
                row.limit = wanted;
                ++result.changed;
            }
            if (row.limit == wanted) ++result.held;
        }
    return result;
}
} // namespace money_limits
