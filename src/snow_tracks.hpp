#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

// Footprints and tyre tracks in the snow. No game dependency: it is told where feet and wheels are, and
// answers with the marks they left. src/snow_contacts.cpp feeds it, src/snow_render.cpp draws them.
namespace snow_tracks {

struct Point {
    float x{}, y{}, z{};
};

// As the shader reads it (mark_vs in src/snow_shaders.hpp).
struct Mark {
    Point from;
    float half_width{};
    Point to;
    float strength{};  // 1 fresh, 0 filled with new snow
    float kind{};      // 0 foot, 1 tyre
    float along{};     // metres of the same track before `from`, so the tread goes on
    float unused[2]{};
};
static_assert(sizeof(Mark) == 48);

class Tracks {
public:
    static constexpr std::size_t kCapacity = 8192;

    // Where a foot is now: its ankle and the ball of the foot. A foot that moved and stands still again
    // leaves a print. `key` tells feet and wheels apart; `now` is in seconds.
    void foot(std::uint64_t key, const Point& ankle, const Point& ball, bool grounded, double now);
    // Where a wheel touches the ground now.
    void wheel(std::uint64_t key, const Point& ground, float half_width, bool grounded, double now);
    // The marks within `reach` metres of `centre` along both axes, the newest first. A mark is gone after
    // `lifetime` seconds.
    void visible(const Point& centre, float reach, double now, double lifetime, std::size_t limit,
                 std::vector<Mark>& out) const;
    // Forgets feet and wheels that were not seen for a while.
    void tidy(double now);
    void clear();
    [[nodiscard]] std::size_t count() const noexcept { return used_; }

private:
    struct Entry {
        Mark mark;
        double made{};
        std::uint64_t serial{};
    };
    struct Contact {
        Point last;
        double seen{};
        float along{};
        std::uint64_t serial{};  // of the tyre mark that still grows, 0 none
        bool armed{true};        // the foot has moved since its last print
    };
    std::uint64_t add(const Mark& mark, double now);

    std::vector<Entry> entries_;
    std::size_t next_{}, used_{};
    std::uint64_t serial_{};
    std::unordered_map<std::uint64_t, Contact> contacts_;
};

} // namespace snow_tracks
