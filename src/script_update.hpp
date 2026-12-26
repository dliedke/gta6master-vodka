#pragma once

#include "process_memory.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

// Where the game's script update function starts, by its code: the trainer runs from a hook on it.
//
// Tequila's native build of the game comes with a hook of its own there: a jump over the first 12 bytes,
// to code that calls Tequila, runs those 12 bytes and goes on behind them. The function is then known by
// what follows. MinHook moves the jump into its trampoline, so both hooks run, and taking the trainer's
// out leaves Tequila's as it was. Only for the native build: elsewhere a jump there is unknown code.
namespace script_update {

struct Found {
    std::size_t matches{};  // Only 1 is an answer.
    std::size_t offset{};   // In `text`.
    bool hooked{};
};

inline Found find(std::span<const std::uint8_t> text, bool native_build) {
    constexpr std::size_t start_size = 12;
    const auto whole = process_memory::parse_pattern("41 57 41 56 56 57 55 53 48 83 EC 28 48 8D B1 10 07 00 00");
    const auto rest = process_memory::parse_pattern(
        "48 8D B1 10 07 00 00 48 89 CF 48 89 F1 E8 ?? ?? ?? ?? 8B AF 00 1A 00 00 85 ED");
    if (!whole || !rest) return {};
    const auto untouched = process_memory::find_matches(text, *whole);
    if (untouched.count || !native_build) return {untouched.count, untouched.first, false};
    const auto behind = process_memory::find_matches(text, *rest);
    if (behind.count != 1) return {behind.count, 0, false};
    constexpr std::uint8_t jump = 0xE9;
    if (behind.first < start_size || text[behind.first - start_size] != jump) return {};
    return {1, behind.first - start_size, true};
}

} // namespace script_update
