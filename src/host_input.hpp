#pragma once

#include <windows.h>

// Runners such as vodka (larp) and VIctory treat any foreground window of
// their own process as the game's: keyboard and mouse keep driving the pad
// emulation and the cursor is clipped to that window. The menu lives in the
// same process, so while it is in front the host's own GetForegroundWindow
// imports are redirected to report no foreground window, the same state the
// host sees after Alt+Tab.
namespace host_input {

// Patches the host executable's GetForegroundWindow import slots. Returns
// false when nothing was patched (the host does not import it).
bool install(HWND menu_window);

// Restores every patched slot and waits for calls in flight. Returns false
// when a call could still be inside this module.
bool uninstall();

} // namespace host_input
