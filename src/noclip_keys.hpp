#pragma once

#include <algorithm>
#include <array>
#include <cstddef>

namespace noclip {

// The keys that take noclip up and down. Ctrl is also what a hotkey such as Ctrl+F6 is pressed with:
// at 100 m/s the moment it stays down took the character far below the street, both when noclip was
// switched on and when it was switched off.
class VerticalKeys {
public:
    enum Key : std::size_t { Space, E, Ctrl, Q, Count };
    using Down = std::array<bool, Count>;

    // Noclip starts: a key that is already held does nothing until it has been released.
    void start(const Down& down) noexcept {
        waiting_ = down;
        descent_ = held_ = 0.0f;
    }

    // Every frame, also while the keys do not count. 1 up, -1 down, 0 neither or both.
    [[nodiscard]] float read(const Down& down) noexcept {
        for (std::size_t i = 0; i < Count; ++i) waiting_[i] = waiting_[i] && down[i];
        const auto on = [&](Key key) { return down[key] && !waiting_[key]; };
        const float up = on(Space) || on(E) ? 1.0f : 0.0f;
        const float sinking = on(Ctrl) || on(Q) ? 1.0f : 0.0f;
        ctrl_ = on(Ctrl);
        if (!ctrl_) descent_ = held_ = 0.0f;
        return up - sinking;
    }

    // After read(): how far the entity went up or down for these keys in `seconds`.
    void moved(float height, float seconds) noexcept {
        if (!ctrl_) return;
        descent_ = std::max(0.0f, descent_ - height);
        held_ += seconds;
    }

    // Noclip was switched off by a hotkey with Ctrl: how far to go back up. A Ctrl that has been
    // down for longer was meant to go down.
    [[nodiscard]] float hotkey_descent() const noexcept { return ctrl_ && held_ < kHotkeySeconds ? descent_ : 0.0f; }

private:
    static constexpr float kHotkeySeconds = 1.0f;
    Down waiting_{};
    bool ctrl_{};
    float descent_{}, held_{};
};

} // namespace noclip
