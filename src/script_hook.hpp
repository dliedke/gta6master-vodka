#pragma once

#include <cstdint>

// Runs a callback once a frame while a game script is executing.
//
// The trainer's normal tick (native_invoker's UpdateAll hook) runs outside every script: the game
// runs its scripts on several worker threads of its own, not inside UpdateAll. Some work, noclip on
// foot above all, only proved stable when it runs from inside a script, the way Kerosene's engine
// does it: from the handler of a Native the scripts call every frame (PLAYER_PED_ID), always in the
// same script, the one that calls it on the most frames. This hooks that handler.
//
// Kerosene hooks the same handler, before or after the trainer. The jump written here therefore
// leads to a small page the DLL never frees: whoever else kept a copy of the jump can go on using it
// after the DLL has left, and it then leads straight to the function that was there before.
namespace script_hook {

using Callback = void (*)() noexcept;
// Identifies the script that is executing on the calling thread; 0 when none is.
using CurrentScript = std::uintptr_t (*)() noexcept;

// Hooks `handler`. Does nothing when already in place. False when the code there is not what is
// expected. Always call it from the same thread at a time (the trainer's tick).
bool install(void* handler, Callback callback, CurrentScript current_script);

// A new frame: the callback runs at most once until the next call, on whichever thread the chosen
// script is.
void next_frame() noexcept;

[[nodiscard]] bool installed() noexcept;
// How often the hooked Native was called, and by a script (for the log).
[[nodiscard]] unsigned long long calls() noexcept;
[[nodiscard]] unsigned long long script_calls() noexcept;

// Takes the hook out again; safe from any thread. When another mod hooked the handler after the
// trainer, its calls now pass straight through. Wait for idle() before the DLL leaves.
void remove() noexcept;
[[nodiscard]] bool idle() noexcept;

} // namespace script_hook
