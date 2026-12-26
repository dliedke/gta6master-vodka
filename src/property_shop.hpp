#pragma once

#include "i18n.hpp"
#include "player_progress.hpp"
#include "property_book.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

// What the player owns from property_catalog, bought with the game's cash in the Shop tab or in the phone
// (phone_shop). It is kept in %LOCALAPPDATA%\gta6master\properties.txt, never in the game's save, and is the same
// for every save. A good is an index into property_catalog::goods().
namespace property_shop {

bool available() noexcept;  // properties.txt was read, and paying with cash works with this game
bool unreadable() noexcept; // properties.txt is there but is not a file of this trainer: it is left alone
bool owned(std::size_t good) noexcept;

// Menu thread. false: not possible right now, or the request could not be queued.
bool buy(std::size_t good);
bool sell(std::size_t good);  // half of what was paid goes into the safe
bool collect();               // from the safe into the cash, at most $10,000,000 at a time
void set_auto_collect(bool enabled) noexcept;
bool set_address_here(std::size_t good);
std::optional<property_book::Address> saved_address(std::size_t good);
bool has_address(std::size_t good);  // the catalog's or the player's
bool can_visit(std::size_t good);     // owned or not
bool visit(std::size_t good);
[[nodiscard]] std::int64_t sale_value(std::size_t good);
struct Income { double safe{}, hourly{}; };
[[nodiscard]] Income income();
[[nodiscard]] std::string name(std::size_t good, i18n::Language language);  // "Penthouse, Vice City"

// For the phone: a thread that runs game scripts. The transaction is the game's own, see player_progress.
player_progress::Spend purchase(std::size_t good, bool from_phone, std::uint32_t& transaction);
struct PhonePurchase { std::size_t good{}; bool paid{}; };
[[nodiscard]] std::optional<PhonePurchase> take_phone_purchase() noexcept;  // once, when the cash has left or not

void tick();      // Script thread: income.
void sync();      // Menu thread, every loop: reads and writes the file.
void shutdown();  // Menu thread, after player_progress::shutdown().

} // namespace property_shop
