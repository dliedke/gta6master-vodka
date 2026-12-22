#pragma once

// Controller navigation of the menu. ImGui itself only moves the focus in jumps, with the D-pad.
// Mover turns the D-pad and both analog sticks into steps at a pace that follows how far the stick
// is pushed and how long it is held. The rest makes the page glide after the focused widget
// instead of jumping, and scrolls on where a page goes on after its last widget.
namespace pad_navigation {

enum class Direction { None, Left, Right, Up, Down };

struct Pad {
    bool left{}, right{}, up{}, down{};  // D-pad.
    float left_x{}, left_y{};            // Sticks, -1 to 1; up and right are positive.
    float right_x{}, right_y{};
};

class Mover {
public:
    // The step to make now, or None. `now_ms` needs a finer clock than GetTickCount64, whose
    // 16 ms steps would make the pace uneven.
    Direction update(const Pad& pad, double now_ms);
    // Ignores what is held now until it is let go.
    void hold() noexcept;
    // A direction is held.
    [[nodiscard]] bool moving() const noexcept { return direction_ != Direction::None; }

private:
    Direction direction_{Direction::None};
    bool waiting_{true};  // Held while the trainer loads: not a move.
    bool repeating_{};
    double started_{};
    double last_{};
    double phase_{};  // Part of the next step already covered.
};

enum class Step {
    Send,  // Give the step to ImGui as a D-pad press.
    Used,  // The step scrolled the page instead.
    Wait,  // The page is still gliding to the focused widget: ask again in the next frame.
};

// Asks what to do with a step, before ImGui::NewFrame.
[[nodiscard]] Step step(Direction direction);

// Call every frame right after ImGui::NewFrame: replaces the scroll jump of a controller move by a
// glide that also keeps a few rows visible around the focused widget. Any other scrolling (mouse
// wheel, a search jump, a new tab) ends the glide.
void glide();
// Glides to the focused widget although ImGui did not move the focus itself.
void follow_focus();
// A page is moving: draw at a higher rate.
[[nodiscard]] bool gliding() noexcept;

} // namespace pad_navigation
