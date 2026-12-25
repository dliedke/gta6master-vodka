#pragma once

#include <cstdint>

// The game's script lock: every Native handler holds it while it runs. The same thread can take it again.
// Code that works on what the scripts own (their arrays, an inventory transaction) holds it too. Destructors do
// not run on a fault, so faulting code goes under fault_guard inside the scope, never around it.
// player_progress::spend_available() checks the two functions: use this only when it is true.
namespace script_lock {

constexpr std::uint32_t object_rva = 0x0AAD44E0, enter_rva = 0x00004B40, leave_rva = 0x04D9DAB0;

class Hold {
public:
    explicit Hold(std::uintptr_t image_base) : base_(image_base) { call(enter_rva); }
    ~Hold() { call(leave_rva); }
    Hold(const Hold&) = delete;
    Hold& operator=(const Hold&) = delete;

private:
    void call(std::uint32_t rva) const {
        reinterpret_cast<void (*)(void*)>(base_ + rva)(reinterpret_cast<void*>(base_ + object_rva));
    }
    std::uintptr_t base_;
};

} // namespace script_lock
