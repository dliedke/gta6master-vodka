#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// What the player bought in the shop, as it is kept in properties.txt. No game dependency.
namespace property_book {

struct Address { float x{}, y{}, z{}, heading{}; };

struct Deed {
    std::string id;           // property_catalog::Entry::id
    std::int64_t price{};     // what was paid
    std::optional<Address> address{};  // chosen by the player
};

struct Book {
    std::vector<Deed> deeds;
    double safe{};                     // income not collected yet
    std::vector<std::string> unknown;  // lines of a newer version, written back as they were

    [[nodiscard]] const Deed* find(std::string_view id) const noexcept;
    [[nodiscard]] Deed* find(std::string_view id) noexcept;
};

// False when this is not such a file; the book is then unchanged.
bool parse(std::string_view text, Book& book);
[[nodiscard]] std::string serialize(const Book& book);

// Per hour of play, from everything in the book.
[[nodiscard]] double hourly_income(const Book& book) noexcept;
// Adds the income of `seconds` of play. The safe holds safe_hours of income; what is in it already stays.
constexpr double safe_hours = 5.0;
void earn(Book& book, double seconds) noexcept;

// Menu thread. The clock advances with the safe's income, including when the safe is full.
struct AutoCollect {
    static constexpr std::uint64_t interval_ms = 5 * 60 * 1000;
    std::uint64_t next{};

    void enable(bool enabled, std::uint64_t played) noexcept {
        next = enabled ? played + interval_ms : 0;
    }
    bool due(std::uint64_t played) const noexcept { return next && played >= next; }
    void retry(std::uint64_t played) noexcept { next = played + 1000; }
};

} // namespace property_book
