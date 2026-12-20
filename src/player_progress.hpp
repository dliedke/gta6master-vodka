#pragma once
#include <cstdint>

namespace player_progress {
bool attributes_available() noexcept;
bool set_attributes(int character, const int* ranks); // character: 0 Lucia, 1 Jason; four ranks.
bool relationship_available() noexcept;
bool set_relationship(int points);
bool criminal_record_available() noexcept;
bool set_criminal_record(int character, int level);
bool cash_transactions_available() noexcept;
bool add_cash(std::int64_t amount);
bool cash_busy() noexcept; // A cash or BuckMe transaction is waiting for the game.
// BuckMe, the bank account. The balance is refreshed once a second; -1 while it can't be read.
bool bank_available() noexcept;
std::int64_t bank_balance() noexcept;
std::int64_t bank_limit() noexcept;
bool add_bank(std::int64_t amount);
bool set_bank(std::int64_t target); // Only raises the balance: the game takes money out only when it's spent.
void tick();
void shutdown();
}
