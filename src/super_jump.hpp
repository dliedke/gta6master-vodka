#pragma once

// Super jump, ported from Kerosene (https://github.com/ACDevkit/Kerosene, src/player.cpp, MIT, see
// LICENSE-Kerosene.txt). A normal jump is lifted to the chosen height and keeps the run's speed; the
// character can't be hurt or knocked down by the jump or the landing. Explosive landing sets off a
// blast at the feet when a super jump comes down.
namespace super_jump {

[[nodiscard]] bool available() noexcept;
[[nodiscard]] bool enabled() noexcept;
bool set_enabled(bool enabled) noexcept;
[[nodiscard]] bool explosive_landing() noexcept;
bool set_explosive_landing(bool enabled) noexcept;
[[nodiscard]] float height() noexcept;       // metres, 2-50
void set_height(float metres) noexcept;

// Game script thread, every frame (game_features::tick).
void tick() noexcept;
// Game script thread: ends a jump in progress and gives the character back its protection state.
void shutdown() noexcept;

} // namespace super_jump
