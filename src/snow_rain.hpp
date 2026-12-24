#pragma once

#include <cstdint>

// Keeps the rain away while there is snow: the weather asks the game's effect list for the rain effect,
// and is told that there is none.
namespace snow_rain {

// Menu thread. False when the game's code is not the expected one; it then rains as before.
bool install(std::uintptr_t image_base) noexcept;
[[nodiscard]] bool installed() noexcept;
// How often the weather asked for the rain since the installation.
[[nodiscard]] unsigned refused() noexcept;
// Menu thread, before the shared MinHook runtime is torn down. False: the DLL must stay loaded.
bool remove() noexcept;

} // namespace snow_rain
