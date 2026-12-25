#include "snow_contacts.hpp"

#include "fault_guard.hpp"
#include "logger.hpp"
#include "native_invoker.hpp"
#include "snow_render.hpp"
#include "snow_tracks.hpp"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace snow_contacts {
namespace {

using snow_tracks::Point;

// No Natives here. Each of them holds the game's script lock while it runs, and one that faults never
// gives it back: the game freezes a second later. GET_PED_BONE_COORDS does fault, for the simpler peds of
// a crowd. The functions below are what the Natives do inside the lock; they take none themselves.
constexpr std::uintptr_t kPedBone = 0x00A8D6A0;       // bool (entity, bone tag, matrix* out)
constexpr std::uintptr_t kFindBone = 0x000746E0;      // bool (skeleton, joaat of the name, int* index)
constexpr std::uintptr_t kBonePosition = 0x04FB4F10;  // void (skeleton, vector* out, int index)
struct Code {
    std::uintptr_t rva;
    std::array<std::uint8_t, 14> bytes;
};
constexpr std::array<Code, 3> kCode{{
    {kPedBone, {0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x28, 0x4C, 0x89, 0xC6, 0x89, 0xD3}},
    {kFindBone, {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83}},
    {kBonePosition, {0x56, 0x57, 0x48, 0x83, 0xEC, 0x68, 0xC5, 0xF8, 0x29, 0x74, 0x24, 0x50, 0x41, 0x83}},
}};
constexpr std::uintptr_t kGetSkeleton = 0xA8;         // in the entity's table of functions
constexpr std::uintptr_t kBoneCount = 0x1D4;          // in the skeleton
constexpr std::uintptr_t kImageSize = 0x10000000;     // no less than the game's

// The entity pools, as vehicle_spawn.cpp describes them.
constexpr std::uintptr_t kVehiclePool = 0x0ABBE8C8, kPedPool = 0x0ABB6918;  // pointers to the pools
constexpr std::uint8_t kVehicleType = 2, kPedType = 3;
constexpr std::uintptr_t kTypeOffset = 0x30;
constexpr std::uintptr_t kPlaceOffset = 0x70;
constexpr std::uintptr_t kIdOffset = 0x9C;
constexpr float kSectorSize = 32.0f;  // metres
// The parts of a ped by its id, and in the part with its state what IS_PED_ON_FOOT looks at.
constexpr std::uintptr_t kPartsPerPed = 0x0ABBEECC, kPartIndices = 0x0ABBEED8, kParts = 0x0ABBEEE8;
constexpr std::uintptr_t kStatePart = 0x47, kStateFlags = 0x10, kStateVehicle = 0x8E8;

constexpr std::int32_t kLeftFoot = 0xB18E, kRightFoot = 0x836E, kLeftToe = 0xCF59, kRightToe = 0xA139;
// joaat of wheel_lf, wheel_rf, wheel_lr, wheel_rr, wheel_lm1, wheel_rm1.
constexpr std::array<std::uint32_t, 6> kWheelNames{
    0xC5632281, 0x07F7A965, 0x6512E1D6, 0x638BE088, 0x65A722CD, 0xAD5C9421};

constexpr unsigned kScanFrames = 24;     // between two looks at the pools
constexpr float kNear = 45.0f;           // metres
constexpr float kClose = 12.0f;          // from the camera: looked at every frame
constexpr std::size_t kMaxPeds = 24, kMaxVehicles = 32;
constexpr float kReach = 32.0f;          // metres around the middle of the track map
constexpr float kAhead = 14.0f;          // where that middle is, seen from the camera
constexpr unsigned kTimedFrames = 300;
constexpr double kMostSpent = 0.6;       // seconds in so many frames: 2 ms each

struct alignas(16) Vector3 {
    float x{}, y{}, z{}, w{};
};
struct Pool {
    std::uintptr_t storage{};
    std::uint32_t stride{}, capacity{}, used{}, reserved{};
    std::uintptr_t pages{};
    std::uint64_t free_head{};
    std::uintptr_t slots{};
    std::uint32_t mask{}, padding{};
};
static_assert(sizeof(Pool) == 0x38);
// The position in the entity: metres from the middle of its 32 m sector, and the sector.
struct Place {
    float x{}, y{}, z{};
    std::int16_t sector_x{}, sector_y{};
};
static_assert(sizeof(Place) == 16);

struct Near {
    std::uintptr_t address{}, state_address{};
    std::uint32_t state{};
    float distance{};
};
struct Wheels {
    std::uint32_t state{};
    std::array<std::int32_t, 6> bones{};
    bool two_wheeler{};
    Point last{};
    double seen{};
};

snow_tracks::Tracks g_tracks;
std::vector<Near> g_peds, g_vehicles;
std::unordered_map<std::uintptr_t, Wheels> g_wheels;
std::vector<snow_tracks::Mark> g_visible;
unsigned g_frame{};
bool g_stopped{}, g_checked{}, g_feet_logged{}, g_wheels_logged{}, g_time_logged{};
double g_spent{}, g_longest{};  // seconds, in the last g_timed frames
unsigned g_timed{};

// Not process_memory::read: it asks Windows about the address first, which takes 1 to 11 ms in the game's
// heaps of a gigabyte. A few hundred of those in a frame made it last a second.
bool copy(std::uintptr_t address, void* out, std::size_t size) noexcept {
    return address && fault_guard::guarded([=] { std::memcpy(out, reinterpret_cast<const void*>(address), size); });
}
template <class T>
bool read(std::uintptr_t address, T& value) noexcept {
    static_assert(std::is_trivially_copyable_v<T>);
    return copy(address, &value, sizeof(value));
}
double seconds() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
Point world(const Place& place) {
    return {place.x + kSectorSize * place.sector_x, place.y + kSectorSize * place.sector_y, place.z};
}
float distance(const Point& a, const Point& b) { return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z); }
bool finite(const Point& p) { return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z); }

void stop(const char* reason) {
    g_stopped = true;
    snow_render::set_tracks({});
    gta6trainer_log::write(std::string("Snow tracks stopped: ") + reason);
}
// Runs one of the game's own functions. They are not expected to fault: the first time is the last.
template <class Call>
bool guarded(Call&& call) {
    if (g_stopped) return false;
    std::uint32_t fault{};
    if (fault_guard::guarded(call, &fault)) return true;
    char line[80];
    std::snprintf(line, sizeof(line), "a game function faulted (0x%08X).", fault);
    stop(line);
    return false;
}

// The nearest entities of a pool, the nearest first.
void scan(std::uintptr_t pointer, std::uint8_t type, const Point& centre, std::size_t limit, std::vector<Near>& out) {
    out.clear();
    const auto base = native_invoker::game_image_base();
    std::uintptr_t address{};
    Pool pool{};
    if (!base || !read(base + pointer, address) || !read(address, pool) || !pool.storage || !pool.slots ||
        pool.stride < 0x80 || pool.stride > 0x1000 || !pool.capacity || pool.capacity > 4096 || !pool.mask)
        return;
    static std::vector<std::uint32_t> states;
    static std::vector<char> storage;
    states.resize(pool.capacity);
    storage.resize(std::size_t{pool.capacity} * pool.stride);
    if (!copy(pool.slots, states.data(), states.size() * sizeof(std::uint32_t)) ||
        !copy(pool.storage, storage.data(), storage.size()))
        return;
    for (std::uint32_t i = 0; i < pool.capacity; ++i) {
        if ((states[i] & pool.mask) != pool.mask) continue;
        const char* entity = storage.data() + std::size_t{i} * pool.stride;
        if (static_cast<std::uint8_t>(entity[kTypeOffset]) != type) continue;
        Place place;
        std::memcpy(&place, entity + kPlaceOffset, sizeof(place));
        const auto at = world(place);
        if (!finite(at)) continue;
        const float away = distance(at, centre);
        if (away > kNear) continue;
        out.push_back({pool.storage + std::uintptr_t{i} * pool.stride, pool.slots + std::uintptr_t{i} * 4,
            states[i], away});
    }
    std::sort(out.begin(), out.end(), [](const Near& a, const Near& b) { return a.distance < b.distance; });
    if (out.size() > limit) out.resize(limit);
}

// Whether the slot still holds the entity that the scan found, and where it is now.
bool still_there(const Near& one, Point& at) {
    std::uint32_t state{};
    Place place;
    if (!read(one.state_address, state) || state != one.state || !read(one.address + kPlaceOffset, place)) return false;
    at = world(place);
    return finite(at);
}

// The entity's table of functions, 0 when it has none.
std::uintptr_t functions(std::uintptr_t entity) {
    const auto base = native_invoker::game_image_base();
    std::uintptr_t table{};
    return read(entity, table) && table > base && table < base + kImageSize ? table : 0;
}

// What IS_PED_ON_FOOT tells, from memory.
bool on_foot(std::uintptr_t ped) {
    const auto base = native_invoker::game_image_base();
    std::uint32_t id{}, width{}, flags{};
    std::uintptr_t indices{}, parts{}, storage{}, stride{}, vehicle{};
    std::uint16_t index{};
    if (!read(ped + kIdOffset, id) || (id & 0x3E0000) != 0x60000 || !read(base + kPartsPerPed, width) ||
        !read(base + kPartIndices, indices) || !read(base + kParts, parts) ||
        !read(indices + (std::uintptr_t{id & 0x1FFFF} * width + kStatePart) * 2, index))
        return false;
    if (index == 0xFFFF) return true;
    if (!read(parts + kStatePart * 16, storage) || !read(parts + kStatePart * 16 + 8, stride) || !storage) return false;
    const auto state = storage + index * stride;
    if (!read(state + kStateFlags, flags) || !read(state + kStateVehicle, vehicle)) return false;
    return !(flags & 0x20) && !((flags & 0x800) && vehicle);
}

// False when the ped has no such bone: animals.
bool bone(const Near& ped, std::int32_t tag, const Point& at, Point& result) {
    alignas(32) float matrix[16]{};
    bool found{};
    const auto look = reinterpret_cast<bool (*)(std::uintptr_t, std::int32_t, float*)>(
        native_invoker::game_image_base() + kPedBone);
    if (!guarded([&] { found = look(ped.address, tag, matrix); }) || !found) return false;
    result = {matrix[12], matrix[13], matrix[14]};
    return finite(result) && distance(result, at) < 4.0f;
}

void feet(const Near& ped, const Point& at, double now) {
    if (!functions(ped.address)) return;
    const bool grounded = on_foot(ped.address);
    const auto one = [&](std::int32_t foot, std::int32_t toe, std::uint64_t key) {
        Point ankle, ball;
        if (!bone(ped, foot, at, ankle) || !bone(ped, toe, at, ball)) return;
        const float length = distance(ankle, ball);
        if (length < 0.04f || length > 0.35f) return;
        g_tracks.foot(key, ankle, ball, grounded, now);
        if (g_feet_logged || !grounded) return;
        g_feet_logged = true;
        char line[200];
        std::snprintf(line, sizeof(line), "Snow tracks: feet found, ankle at %.2f, %.2f, %.2f, %.2f m to the toes.",
            ankle.x, ankle.y, ankle.z, length);
        gta6trainer_log::write(line);
    };
    one(kLeftFoot, kLeftToe, ped.address * 8);
    one(kRightFoot, kRightToe, ped.address * 8 + 1);
}

// 0 while the entity has none.
std::uintptr_t skeleton_of(const Near& vehicle) {
    const auto base = native_invoker::game_image_base();
    const auto table = functions(vehicle.address);
    std::uintptr_t getter{}, skeleton{};
    if (!table || !read(table + kGetSkeleton, getter) || getter <= base || getter >= base + kImageSize) return 0;
    if (!guarded([&] { skeleton = reinterpret_cast<std::uintptr_t (*)(std::uintptr_t)>(getter)(vehicle.address); }))
        return 0;
    return skeleton;
}

bool hub_of(std::uintptr_t skeleton, std::int32_t index, const Point& at, Point& result) {
    std::int32_t count{};
    if (index < 0 || !read(skeleton + kBoneCount, count) || index >= count) return false;
    Vector3 place;
    const auto look = reinterpret_cast<void (*)(std::uintptr_t, Vector3*, std::int32_t)>(
        native_invoker::game_image_base() + kBonePosition);
    if (!guarded([&] { look(skeleton, &place, index); })) return false;
    result = {place.x, place.y, place.z};
    return finite(result) && distance(result, at) < 15.0f;
}

// Boats and the like have no wheels: all bones stay -1.
bool find_wheels(const Near& vehicle, std::uintptr_t skeleton, const Point& at, Wheels& wheels) {
    wheels = {};
    wheels.state = vehicle.state;
    const auto find = reinterpret_cast<bool (*)(std::uintptr_t, std::uint32_t, std::int32_t*)>(
        native_invoker::game_image_base() + kFindBone);
    int found = 0;
    for (std::size_t i = 0; i < kWheelNames.size(); ++i) {
        std::int32_t index = -1;
        bool there{};
        if (!guarded([&] { there = find(skeleton, kWheelNames[i], &index); })) return false;
        wheels.bones[i] = there ? index : -1;
        found += wheels.bones[i] >= 0;
    }
    wheels.two_wheeler = found == 2 && wheels.bones[1] < 0 && wheels.bones[3] < 0;
    Point hub;
    if (found && !g_wheels_logged && hub_of(skeleton, *std::find_if(wheels.bones.begin(), wheels.bones.end(),
            [](std::int32_t index) { return index >= 0; }), at, hub)) {
        g_wheels_logged = true;
        char line[200];
        std::snprintf(line, sizeof(line), "Snow tracks: %d wheels found, the first %.2f m from the middle of the vehicle.",
            found, distance(hub, at));
        gta6trainer_log::write(line);
    }
    return true;
}

void wheels_of(const Near& vehicle, const Point& at, double now) {
    auto entry = g_wheels.find(vehicle.address);
    const bool known = entry != g_wheels.end() && entry->second.state == vehicle.state;
    if (known) {
        entry->second.seen = now;
        // Most are parked.
        if (distance(at, entry->second.last) < 0.05f) return;
    }
    const auto skeleton = skeleton_of(vehicle);
    if (!skeleton) return;
    if (!known) {
        Wheels wheels;
        if (!find_wheels(vehicle, skeleton, at, wheels)) return;
        wheels.seen = now;
        entry = g_wheels.insert_or_assign(vehicle.address, wheels).first;
    }
    auto& wheels = entry->second;
    wheels.last = at;
    for (std::size_t i = 0; i < wheels.bones.size() && !g_stopped; ++i) {
        Point hub;
        if (!hub_of(skeleton, wheels.bones[i], at, hub)) continue;
        hub.z -= 0.35f;
        // One in the air leaves marks up there, which the ground below does not show.
        g_tracks.wheel(vehicle.address * 8 + 2 + i, hub, wheels.two_wheeler ? 0.055f : 0.11f, true, now);
    }
}

// Adds up what the tracks cost the game's frames and ends them when it is too much.
void spent(double time) {
    g_spent += time;
    g_longest = std::max(g_longest, time);
    const bool enough = ++g_timed == kTimedFrames;
    if (!enough && g_spent < kMostSpent) return;
    char line[120];
    std::snprintf(line, sizeof(line), "%.2f ms a frame, %.2f ms at most, over %u frames.", g_spent / g_timed * 1000.0,
        g_longest * 1000.0, g_timed);
    if (g_spent >= kMostSpent) stop((std::string("too slow, ") + line).c_str());
    else if (!g_time_logged) gta6trainer_log::write(std::string("Snow tracks take ") + line);
    g_time_logged = true;
    g_spent = g_longest = 0.0;
    g_timed = 0;
}

bool check() {
    g_checked = true;
    const auto base = native_invoker::game_image_base();
    for (const auto& code : kCode) {
        std::array<std::uint8_t, 14> bytes{};
        if (base && read(base + code.rva, bytes) && bytes == code.bytes) continue;
        stop("a game function is not where it was expected.");
        return false;
    }
    return true;
}

} // namespace

void tick(const float (&camera)[3], const float (&forward)[3], float falling) noexcept try {
    if (g_stopped || (!g_checked && !check())) return;
    const double now = seconds();
    const Point centre{camera[0] + forward[0] * kAhead, camera[1] + forward[1] * kAhead, camera[2]};
    const unsigned phase = g_frame++ % kScanFrames;
    if (phase == 0) scan(kPedPool, kPedType, centre, kMaxPeds, g_peds);
    if (phase == kScanFrames / 2) {
        scan(kVehiclePool, kVehicleType, centre, kMaxVehicles, g_vehicles);
        g_tracks.tidy(now);
        std::erase_if(g_wheels, [now](const auto& entry) { return now - entry.second.seen > 30.0; });
    }
    const Point eye{camera[0], camera[1], camera[2]};
    Point at;
    for (std::size_t i = 0; i < g_peds.size() && !g_stopped; ++i) {
        // Those close by every frame, the others in turn.
        if (still_there(g_peds[i], at) && (distance(at, eye) < kClose || (g_frame + i) % 3 == 0)) feet(g_peds[i], at, now);
    }
    for (std::size_t i = 0; i < g_vehicles.size() && !g_stopped; ++i) {
        if ((g_frame + i) % (g_vehicles[i].distance < 20.0f ? 2 : 4)) continue;
        if (still_there(g_vehicles[i], at)) wheels_of(g_vehicles[i], at, now);
    }
    if (g_stopped) return;
    if (g_frame % 2 == 0) {
        const double lifetime = 600.0 - 450.0 * std::clamp(static_cast<double>(falling), 0.0, 1.0);
        g_tracks.visible(centre, kReach, now, lifetime, snow_render::kMaxMarks, g_visible);
        snow_render::set_tracks(g_visible);
    }
    spent(seconds() - now);
} catch (...) {
    stop("out of memory.");
}

void reset() noexcept {
    g_tracks.clear();
    g_peds.clear();
    g_vehicles.clear();
    g_wheels.clear();
    g_visible.clear();
}

} // namespace snow_contacts
