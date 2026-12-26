#include "money_limits.hpp"

#include <cstdio>
#include <cstring>
#include <iterator>
#include <vector>

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            std::fprintf(stderr, "line %d: %s\n", __LINE__, #condition); \
            return 1; \
        } \
    } while (false)

namespace {

using money_limits::Row;

// The money item's rows that matter here, as the game has them.
const std::vector<Row> kGame{
    {20000, 0xF8248DC6, 0}, {5000, 0x5A709045, 0}, {15000, 0x006854CF, 0}, {85000, 0x81CC2559, 0},
    {400000, 0x9E5F7B71, 0}, {1500000, 0x33AFF5CF, 0}, {100000, 0x3F3827B5, 0}, {-1, 0x8CB0EE3F, 0},
    {5000, 0x937A1270, 0}, {95000, 0x788D0627, 0}, {400000, 0xA4373F43, 0}, {500000, 0x8D339A67, 0},
    {1000000, 0x3AFC3978, 0}, {-1, 0xCE548CF5, 0},
};

bool same(const std::vector<Row>& a, const std::vector<Row>& b) {
    return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(Row)) == 0;
}

int run() {
    constexpr int kRules = static_cast<int>(std::size(money_limits::rules));
    auto rows = kGame;

    // Switched off on an untouched game: nothing is written.
    auto result = money_limits::apply(rows, false);
    CHECK(result.changed == 0 && result.held == kRules && same(rows, kGame));

    result = money_limits::apply(rows, true);
    CHECK(result.changed == kRules && result.held == kRules);
    CHECK(rows[0].limit == 999999999);
    for (int i = 1; i <= 6; ++i) CHECK(rows[i].limit == 250000000);
    // The savings, the tier they share with BuckMe and what has no limit stay as they are.
    for (std::size_t i = 7; i < rows.size(); ++i) CHECK(rows[i].limit == kGame[i].limit);

    // Again, as every second: nothing left to write.
    result = money_limits::apply(rows, true);
    CHECK(result.changed == 0 && result.held == kRules);

    result = money_limits::apply(rows, false);
    CHECK(result.changed == kRules && result.held == kRules && same(rows, kGame));

    // A limit somebody else changed is neither raised nor put back.
    rows[0].limit = 123456;
    result = money_limits::apply(rows, true);
    CHECK(result.held == kRules - 1 && rows[0].limit == 123456);
    result = money_limits::apply(rows, false);
    CHECK(result.held == kRules - 1 && rows[0].limit == 123456);

    CHECK(money_limits::apply({}, true).held == 0);
    std::puts("money limits: ok");
    return 0;
}

} // namespace

int main() { return run(); }
