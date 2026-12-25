#pragma once

#include "i18n.hpp"

// Puts property_catalog into the phone's Vice City Real Estate app, which by itself only sells garages. Buying there
// goes through property_shop::purchase.
namespace phone_shop {

bool available() noexcept;
bool enabled() noexcept;
bool set_enabled(bool enabled) noexcept;
void set_page(int filter, int page) noexcept;
void set_language(i18n::Language language) noexcept;
// Menu thread, every loop: puts the hooks in and takes them out. False once when they had to go.
bool sync();
bool shutdown();  // Menu thread. False: a hook is still in place, so the DLL must stay loaded.

} // namespace phone_shop
