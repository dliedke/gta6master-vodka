#include "snow_tracks.hpp"

#include <algorithm>
#include <cmath>

namespace snow_tracks {
namespace {

constexpr double kGap = 0.7;            // seconds without news: the foot or wheel starts anew
constexpr float kSwing = 0.9f;          // m/s, faster than a foot that stands
constexpr float kStand = 0.45f;         // m/s, slower than a foot in the air
constexpr float kFootJump = 2.0f;       // metres between two updates: teleported
constexpr float kWheelJump = 9.0f;
constexpr float kWheelStep = 0.12f;     // metres before a tyre mark grows
constexpr float kSegment = 3.0f;        // the longest straight piece
constexpr float kStraight = 0.9996f;    // cosine of 1.6 degrees

float flat_distance(const Point& a, const Point& b) { return std::hypot(b.x - a.x, b.y - a.y); }
float distance(const Point& a, const Point& b) { return std::hypot(b.x - a.x, b.y - a.y, b.z - a.z); }
bool finite(const Point& p) { return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z); }

} // namespace

std::uint64_t Tracks::add(const Mark& mark, double now) {
    if (entries_.empty()) entries_.resize(kCapacity);
    entries_[next_] = {mark, now, ++serial_};
    next_ = (next_ + 1) % kCapacity;
    used_ = std::min(used_ + 1, kCapacity);
    return serial_;
}

void Tracks::foot(std::uint64_t key, const Point& ankle, const Point& ball, bool grounded, double now) {
    if (!finite(ankle) || !finite(ball)) return;
    const auto [found, fresh] = contacts_.try_emplace(key);
    auto& contact = found->second;
    const double step = now - contact.seen;
    const float moved = distance(contact.last, ankle);
    if (!fresh && step <= 0.0) return;
    contact.last = ankle;
    contact.seen = now;
    if (fresh || step > kGap || moved > kFootJump) {
        contact.armed = true;
        return;
    }
    const float speed = moved / static_cast<float>(step);
    if (speed > kSwing || !grounded) contact.armed = true;
    if (!contact.armed || !grounded || speed > kStand) return;
    contact.armed = false;
    // The sole reaches a little behind the ankle and past the ball of the foot; the shader rounds the ends.
    const float length = std::max(flat_distance(ankle, ball), 0.01f);
    const float dx = (ball.x - ankle.x) / length, dy = (ball.y - ankle.y) / length;
    const float ground = std::min(ankle.z - 0.08f, ball.z - 0.02f);
    Mark mark;
    mark.from = {ankle.x - dx * 0.02f, ankle.y - dy * 0.02f, ground};
    mark.to = {ball.x + dx * 0.03f, ball.y + dy * 0.03f, ground};
    mark.half_width = 0.05f;
    mark.strength = 1.0f;
    add(mark, now);
}

void Tracks::wheel(std::uint64_t key, const Point& ground, float half_width, bool grounded, double now) {
    if (!finite(ground)) return;
    const auto [found, fresh] = contacts_.try_emplace(key);
    auto& contact = found->second;
    const float moved = flat_distance(contact.last, ground);
    if (fresh || !grounded || now - contact.seen > kGap || moved > kWheelJump) {
        contact.last = ground;
        contact.seen = now;
        contact.serial = 0;
        contact.along = 0.0f;
        return;
    }
    contact.seen = now;
    if (moved < kWheelStep) return;

    // Straight on: the last piece grows.
    if (contact.serial && serial_ - contact.serial < used_) {
        auto& entry = entries_[(next_ + kCapacity - 1 - static_cast<std::size_t>(serial_ - contact.serial)) % kCapacity];
        auto& mark = entry.mark;
        const float length = flat_distance(mark.from, mark.to);
        const float cosine = ((mark.to.x - mark.from.x) * (ground.x - contact.last.x) +
            (mark.to.y - mark.from.y) * (ground.y - contact.last.y)) / std::max(length * moved, 1e-6f);
        if (entry.serial == contact.serial && length + moved < kSegment && cosine > kStraight) {
            mark.to = ground;
            entry.made = now;
            contact.along += moved;
            contact.last = ground;
            return;
        }
    }
    Mark mark;
    mark.from = contact.last;
    mark.to = ground;
    mark.half_width = half_width;
    mark.strength = 1.0f;
    mark.kind = 1.0f;
    mark.along = std::fmod(contact.along, 1000.0f);
    contact.serial = add(mark, now);
    contact.along += moved;
    contact.last = ground;
}

void Tracks::visible(const Point& centre, float reach, double now, double lifetime, std::size_t limit,
                     std::vector<Mark>& out) const {
    out.clear();
    for (std::size_t i = 0; i < used_ && out.size() < limit; ++i) {
        const auto& entry = entries_[(next_ + kCapacity - 1 - i) % kCapacity];
        const auto& mark = entry.mark;
        if (std::min(mark.from.x, mark.to.x) > centre.x + reach || std::max(mark.from.x, mark.to.x) < centre.x - reach ||
            std::min(mark.from.y, mark.to.y) > centre.y + reach || std::max(mark.from.y, mark.to.y) < centre.y - reach)
            continue;
        // New snow fills it slowly, from half its life on.
        const double age = lifetime > 0.0 ? (now - entry.made) / lifetime : 1.0;
        if (age >= 1.0) continue;
        out.push_back(mark);
        out.back().strength = static_cast<float>(std::min(1.0, 2.0 - 2.0 * age));
    }
}

void Tracks::tidy(double now) {
    std::erase_if(contacts_, [now](const auto& item) { return now - item.second.seen > 5.0; });
}

void Tracks::clear() {
    entries_.clear();
    contacts_.clear();
    next_ = used_ = 0;
}

} // namespace snow_tracks
