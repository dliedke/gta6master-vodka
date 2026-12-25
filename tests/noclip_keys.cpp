#include "noclip_keys.hpp"

#include <cmath>
#include <cstdio>

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            std::fprintf(stderr, "line %d: %s\n", __LINE__, #condition); \
            return 1; \
        } \
    } while (false)

namespace {

using noclip::VerticalKeys;
constexpr VerticalKeys::Down kNone{};
constexpr VerticalKeys::Down kSpace{true, false, false, false};
constexpr VerticalKeys::Down kCtrl{false, false, true, false};
constexpr VerticalKeys::Down kQ{false, false, false, true};
constexpr VerticalKeys::Down kCtrlSpace{true, false, true, false};
constexpr float kFrame = 1.0f / 60.0f;
constexpr float kStep = 100.0f * kFrame;  // 100 m/s

// Runs some frames the way noclip does; how far it went.
float hold(VerticalKeys& keys, const VerticalKeys::Down& down, int frames) {
    float height{};
    for (int i = 0; i < frames; ++i) {
        const float step = keys.read(down) * kStep;
        keys.moved(step, kFrame);
        height += step;
    }
    return height;
}

bool near(float a, float b) { return std::fabs(a - b) < 0.01f; }

int run() {
    VerticalKeys keys;

    // Switched on with Ctrl+F6: the Ctrl that is still down does not count, the next press does.
    keys.start(kCtrl);
    CHECK(hold(keys, kCtrl, 30) == 0.0f && keys.hotkey_descent() == 0.0f);
    CHECK(hold(keys, kCtrlSpace, 6) > 0.0f);  // another key counts at once
    CHECK(hold(keys, kNone, 1) == 0.0f);
    CHECK(near(hold(keys, kCtrl, 6), -6 * kStep));

    // Any of the keys can be the hotkey.
    keys.start(kSpace);
    CHECK(hold(keys, kSpace, 10) == 0.0f && hold(keys, kNone, 1) == 0.0f && hold(keys, kSpace, 1) > 0.0f);

    // Switched off with Ctrl+F6: exactly what that press went down comes back.
    keys.start(kNone);
    CHECK(near(hold(keys, kCtrl, 12), -12 * kStep));
    CHECK(hold(keys, kNone, 1) == 0.0f && keys.hotkey_descent() == 0.0f);  // an earlier press stays
    const float went = hold(keys, kCtrl, 20);
    CHECK(went < 0.0f && near(keys.hotkey_descent(), -went));

    // Down on purpose for longer, or with Q: it stays where it is.
    CHECK(hold(keys, kCtrl, 60) < 0.0f && keys.hotkey_descent() == 0.0f);
    keys.start(kNone);
    CHECK(hold(keys, kQ, 10) < 0.0f && keys.hotkey_descent() == 0.0f);

    // Up and down together stand still.
    keys.start(kNone);
    CHECK(hold(keys, kCtrlSpace, 10) == 0.0f && keys.hotkey_descent() == 0.0f);
    return 0;
}

} // namespace

int main() {
    const int result = run();
    if (!result) std::puts("noclip keys: ok");
    return result;
}
