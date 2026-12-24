#include "body_controls.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace body_controls {
namespace {

constexpr float kLowest = -0.5f, kHighest = 1.5f;  // a control's value stays inside this
constexpr float kFatLess = 1.0f, kFatMore = 1.5f;        // what a slider at its end adds to a control
constexpr float kMuscleLess = 0.5f, kMuscleMore = 1.5f;
constexpr float kSideRoom = 1.0f;   // Control::room where the arms and hands hang against the body
constexpr float kFrontRoom = 1.5f;  // the belly grows forward; the arms themselves
constexpr float kFree = kFatMore + kMuscleMore;
constexpr float kSame = 1e-4f;
constexpr int kFights = 45;                        // times the game may set a control back within...
constexpr std::uint64_t kFightMs = 3000;           // ...this long before it is left to the game

constexpr std::uint32_t kBodyControl = 0x2DEEFADD;  // the type of a body control in the store
constexpr std::uint32_t kMostEntries = 50000;       // more is not a store

// The store's list has one of these per control; `slot` is its place in the values.
struct Entry {
    std::uint32_t id, type;
    std::uint16_t unknown, slot;
};
static_assert(sizeof(Entry) == 12 && offsetof(Entry, slot) == 10);

template<typename T>
T at(std::uintptr_t address) noexcept {
    T value;
    std::memcpy(&value, reinterpret_cast<const void*>(address), sizeof(value));
    return value;
}

// A component of an object by its type: six candidate slots per type, 0x1E for none, then the slot's pointer.
std::uintptr_t component(std::uintptr_t object, std::uint8_t type) noexcept {
    if (!object) return 0;
    for (std::size_t i = 0; i < 6; ++i) {
        const auto slot = at<std::uint8_t>(object + 0x18 + std::size_t{type} * 6 + i);
        if (slot != 0x1E) return at<std::uintptr_t>(object + 0xA0 + std::size_t{slot} * 8);
    }
    return 0;
}

struct Reading {
    float value{};
    bool present{}, known{};
};
using Readings = std::array<Reading, input_count>;

// What the sliders add to the fat and the muscle control of a body part with this much room.
struct Amounts {
    float fat{}, muscle{};
};
Amounts amounts(const Shape& shape, float room) noexcept {
    const auto scaled = [](int percent, float less, float more) {
        percent = std::clamp(percent, percent_min, percent_max);
        return static_cast<float>(percent) / 100.0f * (percent < 0 ? less : more);
    };
    Amounts add{scaled(shape.fat, kFatLess, kFatMore), scaled(shape.muscle, kMuscleLess, kMuscleMore)};
    // Less of one makes room for the other. What is too much is taken from both in proportion.
    if (const float over = add.fat + add.muscle - room; over > 0.0f) {
        const float grown = std::max(add.fat, 0.0f) + std::max(add.muscle, 0.0f);
        const float keep = (grown - over) / grown;
        if (add.fat > 0.0f) add.fat *= keep;
        if (add.muscle > 0.0f) add.muscle *= keep;
    }
    return add;
}

std::uint32_t input_id(std::size_t input) noexcept {
    const auto& control = controls[input / 2];
    return input % 2 ? control.less : control.more;
}

// What the store has now for each of our inputs. False when it has none of the values.
bool read(std::uintptr_t store, Readings& readings) noexcept {
    const auto list = at<std::uintptr_t>(store + 0x20);
    const auto count = at<std::uint32_t>(store + 0x50);
    const auto values = at<std::uintptr_t>(store + 0x68);
    if (!list || !values || !count || count > kMostEntries) return false;
    bool any = false;
    for (std::uint32_t i = 0; i < count; ++i) {
        const auto entry = at<Entry>(list + std::size_t{i} * sizeof(Entry));
        if (entry.type != kBodyControl || !entry.id) continue;
        for (std::size_t input = 0; input < input_count; ++input) {
            if (input_id(input) != entry.id) continue;
            auto& reading = readings[input];
            reading.present = true;
            reading.value = at<float>(values + std::size_t{entry.slot} * sizeof(float));
            reading.known = std::isfinite(reading.value);
            any = any || reading.known;
            break;
        }
    }
    return any;
}

} // namespace

const std::array<Control, 26> controls{{
    {Kind::Fat, 0xFBC18785, 0x47164EB7, kSideRoom},     // chest
    {Kind::Fat, 0xEFC858C0, 0x74A5940E, kFrontRoom},    // belly
    {Kind::Fat, 0xB0C81E7F, 0x9FFEC641, kSideRoom},     // love handles
    {Kind::Fat, 0x0978BF99, 0x596B89F1, kSideRoom},     // hips
    {Kind::Fat, 0xB65F7951, 0x1D70BFC2, kSideRoom},     // butt
    {Kind::Fat, 0x525A6395, 0x7636CA63, kSideRoom},     // thighs
    {Kind::Fat, 0x4C92B04A, 0xB3925C52, kFree},         // calves
    {Kind::Fat, 0x6D8264CA, 0xFB039566, kFree},         // shoulders
    {Kind::Fat, 0xC8A41369, 0x5A7029E5, kFrontRoom},    // upper arms
    {Kind::Fat, 0x7E5F130B, 0x49C5AC98, kFrontRoom},    // forearms
    {Kind::Fat, 0x722B3991, 0xE79422CF, kSideRoom},     // back
    {Kind::Fat, 0x334633C1, 0xEFC4DBFF, kFree},         // neck
    {Kind::Muscle, 0xF8CA1901, 0, kSideRoom},           // chest
    {Kind::Muscle, 0x860A629A, 0, kFrontRoom},          // belly
    {Kind::Muscle, 0x3F088CD7, 0, kSideRoom},           // love handles
    {Kind::Muscle, 0xFC1AAED3, 0, kSideRoom},           // hips
    {Kind::Muscle, 0x2267FEEB, 0, kSideRoom},           // butt
    {Kind::Muscle, 0x9E37DC2E, 0, kSideRoom},           // thighs
    {Kind::Muscle, 0x798AA11F, 0, kFree},               // calves
    {Kind::Muscle, 0xAB82DA7B, 0, kFree},               // shoulders
    {Kind::Muscle, 0x37657A6B, 0, kFrontRoom},          // upper arms
    {Kind::Muscle, 0xC0FD5915, 0, kFree},               // biceps
    {Kind::Muscle, 0xA981E727, 0, kFree},               // triceps
    {Kind::Muscle, 0x33C4E1EA, 0, kFrontRoom},          // forearms
    {Kind::Muscle, 0x083E8443, 0, kSideRoom},           // back
    {Kind::Muscle, 0x97D111CF, 0, kFree},               // neck
}};

std::uintptr_t store_of(std::uintptr_t entity, const ComponentTypes& types) noexcept {
    const auto holder = component(entity, types.entity);
    if (!holder) return 0;
    const auto animated = component(at<std::uintptr_t>(holder + 8), types.object);
    if (!animated) return 0;
    const auto stores = at<std::uintptr_t>(animated + 0x18);
    if (!stores) return 0;
    const auto index = at<std::uint8_t>(stores + 0xC0 + types.store);
    return index == 0xFF ? 0 : at<std::uintptr_t>(stores + 0x10 + std::size_t{index} * 8);
}

bool Holder::hold(std::uintptr_t store, const Shape& shape, Setter set, std::uint64_t now) noexcept {
    if (!store) return false;
    Readings readings{};
    if (!read(store, readings)) return false;
    if (!(shape == shape_)) {  // the controls the game took back are tried again
        shape_ = shape;
        for (auto& input : inputs_) input.let_go = false, input.fights = 0;
    }
    for (std::size_t i = 0; i < input_count; ++i)
        if (!inputs_[i].known && readings[i].known) {
            inputs_[i].own = std::clamp(readings[i].value, kLowest, kHighest);
            inputs_[i].known = true;
        }
    held_ = 0;
    for (std::size_t i = 0; i < input_count; ++i) {
        auto& input = inputs_[i];
        const auto& reading = readings[i];
        if (!reading.present || !input.known || input.let_go) continue;
        const auto& control = controls[i / 2];
        const bool fat = control.kind == Kind::Fat;
        const int percent = fat ? shape.fat : shape.muscle;
        if (!percent && !input.written) continue;  // the game's own
        const auto part = amounts(shape, control.room);
        float add = fat ? part.fat : part.muscle;
        if (i % 2) add = std::max(-add, 0.0f);
        else if (control.less && readings[i + 1].present) add = std::max(add, 0.0f);
        // Back at the character's own value the control is the game's again.
        const float want = percent ? std::clamp(input.own + add, kLowest, kHighest) : input.own;
        if (!percent) input.written = false;
        if (reading.known && std::fabs(reading.value - want) <= kSame) {
            input.written = input.written || percent != 0;
            ++held_;
            continue;
        }
        if (now - input.fights_since > kFightMs) {
            input.fights = 0;
            input.fights_since = now;
        }
        if (++input.fights > kFights) {
            input.let_go = true;
            continue;
        }
        set(store, input_id(i), want);
        input.written = percent != 0;
    }
    return true;
}

bool Holder::restore(std::uintptr_t store, Setter set) noexcept {
    Readings readings{};
    if (!store || !read(store, readings)) return false;
    for (std::size_t i = 0; i < input_count; ++i)
        if (inputs_[i].written && inputs_[i].known && readings[i].present) set(store, input_id(i), inputs_[i].own);
    forget();
    return true;
}

void Holder::new_body() noexcept {
    for (auto& input : inputs_) {
        input.written = input.let_go = false;
        input.fights = 0;
    }
}

bool Holder::holding() const noexcept {
    return std::any_of(inputs_.begin(), inputs_.end(), [](const Input& input) { return input.written; });
}
int Holder::known() const noexcept {
    return static_cast<int>(std::count_if(inputs_.begin(), inputs_.end(), [](const Input& input) { return input.known; }));
}
int Holder::let_go() const noexcept {
    return static_cast<int>(std::count_if(inputs_.begin(), inputs_.end(), [](const Input& input) { return input.let_go; }));
}

} // namespace body_controls
