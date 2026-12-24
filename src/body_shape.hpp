#pragma once

#include "body_controls.hpp"

// Body shape: more or less fat and muscle for Lucia and Jason, each on their own, seen at once. It drives the game's
// own body controls (body_controls, ported from Kerosene) on the character being played, and on the other one while they
// are in the world too. It writes nothing to the save: switched off, or when the trainer leaves, the character's own body
// comes back.
namespace body_shape {

constexpr int character_count = 2;  // 0 Lucia, 1 Jason

[[nodiscard]] bool available() noexcept;
[[nodiscard]] bool enabled() noexcept;
bool set_enabled(bool enabled) noexcept;
[[nodiscard]] body_controls::Shape shape(int character) noexcept;
void set_shape(int character, body_controls::Shape shape) noexcept;  // clamped; shows while enabled

// Game script thread, every frame (game_features::tick).
void tick() noexcept;
// Game script thread: gives both characters their own body back.
void shutdown() noexcept;

} // namespace body_shape
