#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

// The game's body controls: the named values that shape a character's body (fat and muscle per body part). No game
// dependency beyond the memory layout, so tests/body_controls.cpp can check it on a store of its own.
//
// Ported from Kerosene (https://github.com/ACDevkit/Kerosene, src/bodyshape.cpp, MIT, see LICENSE-Kerosene.txt).
// Kerosene credits the method to the Modmee Character Editor by Modmee, the research behind it (the way to the store and
// the setter) to KLVS and Z-ROX, and the names of the controls to SixNG by holdmysocks.
//
// Nothing here checks a pointer: call store_of(), Holder::hold() and Holder::restore() under fault_guard.
namespace body_controls {

enum class Kind : std::uint8_t { Fat, Muscle };
// `more` takes values above the character's own. `less` takes those below; 0 when `more` does both.
// `room` is how much fat and muscle together may add to this body part, in the control's own units. The arms follow the
// animation and don't know how wide the body is, so where they hang, both at the top would swallow the hands.
struct Control {
    Kind kind;
    std::uint32_t more, less;
    float room;
};
extern const std::array<Control, 26> controls;
constexpr std::size_t input_count = 26 * 2;  // [2 * i] is controls[i].more, [2 * i + 1] its less

// Percent of the way to the least and the most a control takes. 0 is the character's own body, and the middle.
constexpr int percent_min = -100, percent_max = 100;
struct Shape {
    int fat{}, muscle{};
    [[nodiscard]] bool own() const noexcept { return fat == 0 && muscle == 0; }
    bool operator==(const Shape&) const noexcept = default;
};

// Three component types the game numbers at startup; they lead from a character's entity to its store.
struct ComponentTypes {
    std::uint8_t entity{}, object{}, store{};
};
[[nodiscard]] std::uintptr_t store_of(std::uintptr_t entity, const ComponentTypes& types) noexcept;

// The game's setter: (store, control id, value).
using Setter = void (*)(std::uintptr_t, std::uint32_t, float);

// Holds one character's body at a shape, over the values the character had before.
class Holder {
public:
    // Call it every frame: the game puts its own values back now and then. A control the game keeps setting is driven by
    // an animation and would make the body twitch, so it is left to the game until the shape changes. Returns false
    // while the store has no values yet (the character is loading).
    bool hold(std::uintptr_t store, const Shape& shape, Setter set, std::uint64_t now) noexcept;
    // Puts the character's own values back and forgets them. False, with nothing changed, while the store has no values.
    bool restore(std::uintptr_t store, Setter set) noexcept;
    // The game built the character anew: its values are the game's again. The character's own are kept, because the new
    // body can start from the ones the trainer wrote.
    void new_body() noexcept;
    // The character is gone and with it everything that was written.
    void forget() noexcept { *this = Holder{}; }

    [[nodiscard]] bool holding() const noexcept;
    [[nodiscard]] int known() const noexcept;   // controls whose own value was read
    [[nodiscard]] int let_go() const noexcept;  // controls left to the game
    [[nodiscard]] int held() const noexcept { return held_; }  // controls that had the wanted value at the last hold()

private:
    struct Input {
        float own{};
        bool known{}, written{}, let_go{};
        int fights{};
        std::uint64_t fights_since{};
    };
    std::array<Input, input_count> inputs_{};
    Shape shape_{};
    int held_{};
};

} // namespace body_controls
