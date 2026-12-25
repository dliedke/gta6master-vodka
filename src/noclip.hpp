#pragma once

// Noclip, ported from Kerosene (https://github.com/ACDevkit/Kerosene, src/noclip.cpp, MIT, see
// LICENSE-Kerosene.txt): fly the character, or the vehicle it is in, through walls and the ground.
// It turns see-through while flying and can't be hurt until it lands after switching it off.
//
// Everything that touches the entity runs from inside a game script (script_hook), as in Kerosene.
// The trainer's own tick runs after the scripts, and noclip on foot crashed the game from there
// (issue #9).
namespace noclip {

[[nodiscard]] bool available() noexcept;
[[nodiscard]] bool enabled() noexcept;
bool set_enabled(bool enabled) noexcept;
[[nodiscard]] float speed() noexcept;        // times 10 m/s, 0.1-10 (default 10)
void set_speed(float factor) noexcept;
[[nodiscard]] int transparency() noexcept;   // percent, 0-100
void set_transparency(int percent) noexcept;

// A hotkey pressed with Ctrl is about to switch noclip off. Ctrl also means down, so what it went
// down since that key press is undone. Any thread.
void ctrl_was_for_hotkey() noexcept;

// The menu has the keyboard: hold still. Any thread.
void set_menu_open(bool open) noexcept;

// Game script thread, every frame (game_features::tick): puts the script hook in place when noclip
// is first used and looks after it.
void tick() noexcept;

// Unloading. The menu thread asks a game script to let go and waits up to a second for it; the
// cleanup on the script thread does it itself if no script came by.
void stop_and_wait() noexcept;
void shutdown() noexcept;

} // namespace noclip
