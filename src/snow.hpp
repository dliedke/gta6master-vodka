#pragma once

// Snow: large soft flakes and a white cover on everything that faces the sky. The game has no snow
// of its own, so src/snow_render.cpp adds it to the picture; this file feeds it the camera.
namespace snow {

// False in Tequila's native mode: it draws its frames in another way, and the renderer finds none.
[[nodiscard]] bool supported() noexcept;
[[nodiscard]] bool available() noexcept;
[[nodiscard]] bool enabled() noexcept;
// Any thread; the hooks follow in sync().
bool set_enabled(bool value) noexcept;
// How much snow falls and how much lies on the ground, 0.1 to 1.
void set_falling(float amount) noexcept;
void set_ground(float amount) noexcept;

// Game script thread, every frame (game_features::tick).
void tick() noexcept;
// Menu thread, every loop iteration. False once when snow could not be switched on.
bool sync() noexcept;
// Menu thread, before native_invoker::shutdown. False: the DLL must stay loaded.
bool shutdown() noexcept;

} // namespace snow
