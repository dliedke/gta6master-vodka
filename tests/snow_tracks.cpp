// Footprints and tyre tracks: which marks a walk and a drive leave, and how they go away.
#include "snow_tracks.hpp"

#include <cmath>
#include <cstdio>

namespace {

using snow_tracks::Mark;
using snow_tracks::Point;
using snow_tracks::Tracks;

int g_failures{};
void check(bool passed, const char* what) {
    if (passed) return;
    std::printf("FAILED: %s\n", what);
    ++g_failures;
}
bool close(float a, float b, float slack = 0.02f) { return std::abs(a - b) <= slack; }

std::vector<Mark> all(const Tracks& tracks, double now, double lifetime = 100.0) {
    std::vector<Mark> marks;
    tracks.visible({}, 1e6f, now, lifetime, 1u << 20, marks);
    return marks;
}

// One foot of somebody who walks along +y: it stands for 0.6 s, then swings 1.4 m in 0.4 s.
double walk(Tracks& tracks, int steps, double step_time, bool grounded = true) {
    double now{1.0};
    for (int i = 0; i < steps; ++i) {
        const float from = 1.4f * i;
        for (double t = 0; t < 0.6; t += step_time, now += step_time)
            tracks.foot(1, {0, from, 0.09f}, {0, from + 0.14f, 0.03f}, grounded, now);
        for (double t = step_time; t < 0.4; t += step_time, now += step_time) {
            const float y = from + 1.4f * static_cast<float>(t / 0.4);
            tracks.foot(1, {0, y, 0.2f}, {0, y + 0.14f, 0.12f}, grounded, now);
        }
    }
    return now;
}

void feet() {
    for (const double step : {1.0 / 144, 1.0 / 60, 1.0 / 20}) {
        Tracks tracks;
        const double now = walk(tracks, 5, step);
        const auto marks = all(tracks, now);
        check(marks.size() == 5, "one print for each step");
        if (marks.size() != 5) continue;
        for (int i = 0; i < 5; ++i) {
            const auto& mark = marks[4 - i];  // newest first
            check(close(mark.from.y, 1.4f * i - 0.02f, 0.06f) && mark.to.y > mark.from.y, "the print is below the foot");
            check(close(mark.from.z, 0.01f), "the print is on the ground");
            check(mark.kind == 0.0f, "it is a footprint");
        }
    }
    Tracks air;
    const double now = walk(air, 5, 1.0 / 60, false);
    check(all(air, now).empty(), "feet in the air leave nothing");

    // Standing around for a while: one print, not one per frame.
    Tracks still;
    double t{};
    for (; t < 10.0; t += 1.0 / 60) still.foot(1, {0.001f * std::sin(static_cast<float>(t)), 0, 0.09f}, {0, 0.14f, 0.03f}, true, t);
    check(all(still, t).size() == 1, "standing still leaves one print");
    // A teleport leaves nothing in between.
    still.foot(1, {500, 500, 0.09f}, {500, 500.14f, 0.03f}, true, t);
    still.foot(1, {500, 500, 0.09f}, {500, 500.14f, 0.03f}, true, t + 0.02);
    const auto marks = all(still, t);
    check(marks.size() == 2 && close(marks[0].from.x, 500.0f), "a teleport starts anew");
}

void wheels() {
    // Straight on: a few long pieces that join.
    Tracks tracks;
    double now{1.0};
    for (int i = 0; i <= 200; ++i, now += 1.0 / 60) tracks.wheel(1, {0.1f * i, 0, 0}, 0.11f, true, now);
    auto marks = all(tracks, now);
    check(marks.size() >= 6 && marks.size() <= 9, "a straight track is made of long pieces");
    for (std::size_t i = 1; i < marks.size(); ++i)
        check(close(marks[i].to.x, marks[i - 1].from.x, 1e-4f), "the pieces join");
    check(close(marks.back().from.x, 0.0f) && marks.front().to.x > 19.7f, "the track is whole");
    check(marks.size() > 1 && close(marks[0].along - marks[1].along, marks[1].to.x - marks[1].from.x, 0.01f), "the tread goes on");

    // A curve with a 10 m radius stays close to the circle, also when seen only every 4th frame.
    Tracks curve;
    for (int i = 0; i <= 100; ++i, now += 1.0 / 15)
        curve.wheel(1, {10 * std::cos(0.05f * i), 10 * std::sin(0.05f * i), 0}, 0.11f, true, now);
    marks = all(curve, now);
    check(marks.size() > 20, "a curve needs many pieces");
    for (const auto& mark : marks) {
        const float middle = std::hypot((mark.from.x + mark.to.x) / 2, (mark.from.y + mark.to.y) / 2);
        check(close(middle, 10.0f, 0.05f), "the pieces follow the curve");
    }
    // A jump breaks the track, and so does a break in the news.
    Tracks jump;
    now = 1.0;
    for (int i = 0; i <= 60; ++i, now += 1.0 / 60) jump.wheel(1, {0.3f * i, 0, 0}, 0.11f, i < 20 || i > 40, now);
    for (const auto& mark : all(jump, now)) check(mark.to.x < 6.1f || mark.from.x > 11.9f, "no track in the air");
    jump.wheel(1, {100, 0, 0}, 0.11f, true, now);
    jump.wheel(1, {104, 0, 0}, 0.11f, true, now + 5.0);
    for (const auto& mark : all(jump, now)) check(mark.to.x < 19.0f, "no track across a gap");
    // Parked: nothing.
    Tracks parked;
    for (int i = 0; i < 600; ++i) parked.wheel(1, {0.01f * std::sin(0.1f * i), 0, 0}, 0.11f, true, i / 60.0);
    check(parked.count() == 0, "a parked car leaves nothing");
}

void lifetime() {
    Tracks tracks;
    tracks.wheel(1, {0, 0, 0}, 0.11f, true, 0.0);
    tracks.wheel(1, {1, 0, 0}, 0.11f, true, 0.1);
    std::vector<Mark> marks;
    const auto strength = [&](double now) {
        tracks.visible({}, 10, now, 100, 100, marks);
        return marks.empty() ? 0.0f : marks[0].strength;
    };
    check(strength(1) == 1.0f && strength(40) == 1.0f, "a young mark is whole");
    check(close(strength(75.1), 0.5f), "snow fills it");
    check(strength(101) == 0.0f, "an old mark is gone");
    tracks.visible({50, 0, 0}, 10, 1, 100, 100, marks);
    check(marks.empty(), "far marks are left out");

    // More marks than fit: the newest stay, and a growing track that lost its last piece starts another.
    Tracks full;
    double now{};
    for (int i = 0; i < 12000; ++i, now += 0.01) {
        full.wheel(1, {0.2f * i, 0, 0}, 0.11f, true, now);
        full.wheel(2 + i % 7, {0.0f, (i % 2 ? 3.0f : 0.0f) + i * 0.001f, 5}, 0.11f, true, now);
    }
    check(full.count() <= Tracks::kCapacity, "the store has a limit");
    full.visible({}, 1e6f, now, 1e6, 100, marks);
    check(marks.size() == 100, "the newest hundred");
    full.tidy(now + 10);
    full.clear();
    check(full.count() == 0, "cleared");
}

} // namespace

int main() {
    feet();
    wheels();
    lifetime();
    if (g_failures) return 1;
    std::puts("Tracks are made, join and fade.");
    return 0;
}
