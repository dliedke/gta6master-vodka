#include "trainer_features.hpp"

#include "fault_guard.hpp"
#include "game_features.hpp"
#include "logger.hpp"
#include "process_memory.hpp"
#include "vehicle_spawn.hpp"
#include <Windows.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace trainer_features {
namespace {
using namespace native_invoker;
using i18n::Text;
constexpr std::uint64_t player = 0x2DFE46C8D8A0DAA1, exists = 0xD1F0E9882BD42914;
constexpr std::uint64_t current_vehicle = 0xE5D157829F6B52FE;
constexpr std::uint64_t get_entity_speed = 0x5ACC207E04945AEF;
constexpr std::uint64_t set_entity_invincible = 0x3BD903475A3C78C9;
constexpr std::uint64_t set_entity_can_be_damaged = 0x46F179E0F2F92ADD;
constexpr std::uint64_t set_entity_has_gravity = 0x5EF7C058F31248D7;
constexpr std::uint64_t get_entity_health = 0x158C3F087DC97878;
constexpr std::uint64_t get_entity_max_health = 0x92E8F3C3EA28A89F;
constexpr std::uint64_t set_entity_health = 0x742054EA53D89812;
constexpr std::uint64_t set_vehicle_strong = 0x36077FC254CEAAEA;
constexpr std::uint64_t set_vehicle_tyres_can_burst = 0xCAEF901A142F5B16;
constexpr std::uint64_t set_vehicle_can_be_visibly_damaged = 0x17EEABE3B407ECE5;
constexpr std::uint64_t set_vehicle_fixed = 0x562E51A9867EED7D;
constexpr std::uint64_t set_vehicle_dirt_level = 0x116EA2F58A73CB9F;
constexpr std::uint64_t get_vehicle_body_health = 0x81CC3E91BDEEC47A;
constexpr std::uint64_t set_entity_visible = 0x37B27ED0E86B4B03;
constexpr std::uint64_t ragdoll = 0xA95AB1D54ED7C88F;
constexpr std::uint64_t set_ped_max_time_underwater = 0xD7261ADD945BD73A;
constexpr std::uint64_t tyres = 0xCAEF901A142F5B16;
constexpr std::uint64_t armour_max = 0x9B2B5774602469A3, armour_set = 0xC3357AF4A6E5DEC9;
constexpr std::uint64_t focus = 0x99BABF1DDA091077, clear_focus = 0x1B6C104179335083;
constexpr std::uint64_t collision_request = 0xAF2E76B07C5728E9, collision_ready = 0xEC63BA54940423B9;
// The game's own way to stream a place in before a cut or a jump: buildings, textures and objects,
// not just the collision. Optional; without them a teleport only waits for the collision.
constexpr std::uint64_t scene_start_sphere = 0x40D0E830AEC0755A, scene_stop = 0x63C1863CA574FEE6;
constexpr std::uint64_t scene_active = 0x3888A0D530BA20AF, scene_loaded = 0xA3F8F868F6F608E4;
constexpr float scene_radius = 150.0f;
constexpr ULONGLONG scene_wait_limit = 5000;
// Whether the collision around an entity has loaded. Optional; asked only while one is held.
constexpr std::uint64_t collision_around = 0xAD4630A3414E9FF6;
// A known spot whose collision still has not come after this long: put the character there anyway,
// frozen, because the game streams around the player better than around a focus point.
constexpr ULONGLONG hold_after = 4000, hold_minimum = 500, hold_limit = 8000, hold_home_limit = 3000;
constexpr std::uint64_t ground_query = 0x9CE61954D5D63565;
constexpr std::uint64_t coordinates = 0x6C660BB25792A0F9, heading_get = 0x91D0AAF83DCF226A;
constexpr std::uint64_t move = 0xA3DF0FC3F6E71CA9;
constexpr std::uint64_t freeze = 0x294E68AB82610485;
constexpr std::uint64_t collision = 0xF6BAC47309907DF6;
constexpr std::uint64_t only_player_damage = 0xCF6A2BCFB8CA6797;
constexpr std::uint64_t model_is_ped = 0x292E82253C0F6216;
constexpr std::uint64_t model_get = 0x6DEF2C9A2589560C;
constexpr std::uint64_t model_request = 0x9DB903CF05D701C5;
// The 64-bit model-loaded check vehicle spawning uses (analysis/vehicle-spawn-scarlett.md);
// 0x8D3BF9249A7145EE, the GTA V-named guess, faults when given a Ped model key.
constexpr std::uint64_t model_loaded = 0x622A2E49ED7C4747;
constexpr std::uint64_t model_release = 0xD742B065B5269106;
constexpr std::uint64_t create_ped = 0xC3A8018F37C83A00;
constexpr std::uint64_t delete_entity = 0x18DF83E9A16B15F6;
constexpr std::uint64_t is_entity_a_ped = 0xD225B15A307E896E;
constexpr std::uint64_t mod_add = 0xF8D9720AB9633C40, mod_remove = 0xBAF45734DD937C4E;
constexpr std::uint64_t nitro_fill = 0xF8608BD96BB7A1E7;
constexpr std::uint32_t nitro_category = 0xCF237743, nitro_part = 0x587B20F4;
constexpr std::uint64_t tracker_burst_check = 0x0522993D57192214;
constexpr std::uint64_t tracker_tyre_fix = 0xE96DF8FD94B93678;
constexpr std::uint32_t tracker_category = 0x8C570222;
constexpr std::uint32_t known_trackers[]{0x8BC8BE8D, 0xBCD8A25F, 0x3A402C7E, 0x6CFDDD3E};

constexpr auto count = static_cast<std::size_t>(Toggle::Count);
std::array<std::atomic<bool>, count> desired{};
struct Applied {
    Entity entity{};
    bool active{};
    bool flag{};
    int state{};
    ULONGLONG last_apply{};
};
std::array<Applied, count> applied{};
struct PedSpawnWork {
    Ped player{};
    std::uint64_t model{};
    Vector3 position{};
    float heading{};
    ULONGLONG started{};
    ULONGLONG next_poll{};
    bool active{};
} ped_spawn_work;
std::vector<Ped> spawned_peds;
std::atomic<bool> ped_spawn_pending_state{};
// Set when CREATE_PED faulted inside the game. The handler stopped part-way, so the Ped pool or
// model state may be inconsistent; further creation attempts stay blocked for this session.
std::atomic<bool> ped_spawn_faulted_state{};
std::atomic<std::size_t> spawned_ped_count_state{};
constexpr std::size_t max_spawned_peds = 8;
std::atomic<HWND> menu_window{};
std::atomic<float> vehicle_speed_mps{std::numeric_limits<float>::quiet_NaN()};
std::atomic<float> vehicle_engine_current{std::numeric_limits<float>::quiet_NaN()};
std::atomic<float> vehicle_engine_maximum{std::numeric_limits<float>::quiet_NaN()};
ULONGLONG vehicle_speed_last_update{};
ULONGLONG vehicle_engine_last_update{};
Entity vehicle_engine_target{};
bool stopping{};
std::atomic<bool> teleport_active{};
std::uint32_t teleport_finished{};
Text teleport_last_result{Text::TeleportCancelled};
std::atomic<bool> tracker_is_pending{};
struct TrackerRemoval {
    Ped ped{};
    Entity vehicle{};
    std::uint32_t entity_id{};
    std::uint32_t part{};
    unsigned attempts{};
    ULONGLONG started{}, last_submit{}, last_check{};
} tracker_removal;
// "Remove tracker from spawned vehicles": watches a vehicle the trainer just spawned for a few
// seconds and removes its tracker, without needing the player to sit in it.
std::atomic<bool> spawn_tracker_enabled{};
struct SpawnTracker {
    Entity vehicle{};
    std::uint32_t entity_id{};
    std::uint32_t part{};
    unsigned attempts{};
    ULONGLONG started{}, last_submit{}, last_check{};
    bool active{};
} spawn_tracker;
Entity auto_repair_vehicle{};
ULONGLONG auto_repair_last_check{};
ULONGLONG auto_repair_last_repair{};
ULONGLONG vehicle_invincibility_last_apply{};
struct Teleport {
    Ped ped{};
    Entity entity{};
    Vector3 target{};
    Vector3 origin{};
    float heading{};
    float origin_heading{};
    bool ground{};
    float hint_z{}; // the waypoint's own height, NaN when there is none
    bool street_checked{};
    float approach{};
    bool approach_done{};
    bool moved{};
    bool origin_valid{};
    bool undo{};
    ULONGLONG started{}, placed{}, focused{};
    unsigned ready_samples{};
    bool ground_found{};
    enum class Scene { NotAsked, Loading, Done } scene{};
    bool scene_owned{}; // a scene load of ours is running; nothing but us ends it
    ULONGLONG scene_started{};
    ULONGLONG probed{}; // since when the ground probe answers at the target's height
    bool collision_logged{};
    // The entity is frozen in place until the ground there has loaded: at the target, or back at the
    // origin when it never did.
    enum class Hold { None, Target, Origin } hold{};
    ULONGLONG held{};
    Text hold_result{}; // what a hold at the origin ends with
    bool hold_refused{};
} teleport;
bool scene_faulted{}; // the start faulted inside the game; not tried again this session
struct TeleportUndo {
    Ped ped{};
    Entity entity{};
    Vector3 position{};
    float heading{};
    bool available{};
} last_teleport;
std::atomic<bool> has_teleport_undo{};
struct Nitro {
    Entity vehicle{};
    std::uint32_t original{};
    enum class Phase { Idle, Installing, Active, Restoring } phase{};
    ULONGLONG submitted{};
} nitro;

template<class T> bool read(std::uintptr_t address, T& value) noexcept {
    return address && !process_memory::read(address, {reinterpret_cast<char*>(&value), sizeof(value)});
}
bool handlers(std::initializer_list<std::uint64_t> hashes) noexcept {
    return ready() && std::all_of(hashes.begin(), hashes.end(), [](auto hash) { return find_handler(hash) != nullptr; });
}
bool executable(std::uintptr_t rva) noexcept {
    const auto base = game_image_base();
    MEMORY_BASIC_INFORMATION info{};
    return base && VirtualQuery(reinterpret_cast<void*>(base + rva), &info, sizeof(info)) &&
        info.State == MEM_COMMIT && info.AllocationBase == reinterpret_cast<void*>(base) &&
        !(info.Protect & (PAGE_GUARD | PAGE_NOACCESS)) &&
        (info.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY));
}
std::uintptr_t resolve(Entity guid) noexcept;
std::uintptr_t component(Entity guid, std::uintptr_t getter) noexcept;
void restore_one(Toggle feature);
void infinite_breath_tick(Ped ped) {
    constexpr auto index = static_cast<std::size_t>(Toggle::InfiniteBreath);
    auto& state = applied[index];
    if (!desired[index].load()) return;
    if (!ped.IsValid() || !invoke<bool>(exists, ped)) {
        restore_one(Toggle::InfiniteBreath);
        return;
    }
    if (state.active && !(state.entity == ped)) restore_one(Toggle::InfiniteBreath);
    const auto now = GetTickCount64();
    if (state.active && now - state.last_apply < 750) return;
    invoke<void>(set_ped_max_time_underwater, ped, 100000.0f);
    state.entity = ped;
    state.active = true;
    state.last_apply = now;
}
// These accessors and offsets were checked against Scarlett workers, not copied from PS5.
std::uintptr_t resolve(Entity guid) noexcept {
    if (!guid.IsValid() || !executable(0x007BA630)) return 0;
    std::uintptr_t entity{};
    fault_guard::guarded([&] {
        entity = reinterpret_cast<std::uintptr_t (*)(const Entity*)>(game_image_base() + 0x007BA630)(&guid);
    });
    return entity;
}
std::uintptr_t component(Entity guid, std::uintptr_t getter) noexcept {
    const auto entity = resolve(guid);
    std::uint32_t id{};
    if (!read(entity ? entity + 0x9C : 0, id) || !executable(getter)) return 0;
    std::uintptr_t result{};
    fault_guard::guarded([&] {
        result = reinterpret_cast<std::uintptr_t (*)(std::uint32_t)>(game_image_base() + getter)(id);
    });
    return result;
}
bool vehicle_part(Entity guid, std::uint32_t category, std::uint32_t& part) noexcept {
    const auto entity = resolve(guid);
    std::uint32_t id{};
    if (!read(entity ? entity + 0x9C : 0, id) || !component(guid, 0x04E681D0) ||
        !executable(0x01244DC0)) return false;
    return fault_guard::guarded([&] {
        // Scarlett's accessor reads the part at +0x20, unlike the PS5 menu's +0x1C.
        reinterpret_cast<void (*)(std::uint32_t*, std::uint32_t, std::uint32_t)>(
            game_image_base() + 0x01244DC0)(&part, id, category);
    });
}
enum class TrackerScan { Failed, Absent, Found, NotRemovable };
struct TrackerPart { std::uint32_t id{}; bool removable{}; };
TrackerScan scan_tracker(Entity guid, TrackerPart& tracker) noexcept {
    const auto entity = resolve(guid);
    std::uint32_t entity_id{}, count{};
    std::uintptr_t comp{}, entries{};
    if (!read(entity ? entity + 0x9C : 0, entity_id) || !(comp = component(guid, 0x04E681D0)) ||
        !read(comp + 0x304, count) || !read(comp + 0x308, entries) || count > 256 ||
        (count != 0 && !entries) || entries > std::numeric_limits<std::uintptr_t>::max() -
            static_cast<std::uintptr_t>(count) * sizeof(std::uintptr_t)) return TrackerScan::Failed;

    for (std::uint32_t i = 0; i < count; ++i) {
        std::uintptr_t entry{}, definition{};
        std::uint32_t category{}, part{};
        std::uint8_t removable{};
        if (!read(entries + static_cast<std::uintptr_t>(i) * sizeof(entry), entry) || !entry ||
            !read(entry + 0x10, definition)) return TrackerScan::Failed;
        if (!definition) continue;
        if (!read(definition + 0x0C, category)) return TrackerScan::Failed;
        if (category != tracker_category) continue;
        if (!read(entry + 0x20, part) || !read(entry + 0x19, removable)) return TrackerScan::Failed;
        if (std::find(std::begin(known_trackers), std::end(known_trackers), part) == std::end(known_trackers))
            continue;
        tracker = {part, removable == 1};
        return tracker.removable ? TrackerScan::Found : TrackerScan::NotRemovable;
    }
    return TrackerScan::Absent;
}
bool vehicle_entity_id(Entity vehicle, std::uint32_t& id) noexcept {
    const auto entity = resolve(vehicle);
    return entity && read(entity + 0x9C, id);
}
void auto_repair_tick(Entity vehicle) {
    auto& wanted = desired[static_cast<std::size_t>(Toggle::AutoRepair)];
    auto& state = applied[static_cast<std::size_t>(Toggle::AutoRepair)];
    if (!wanted.load() || !vehicle.IsValid() || !invoke<bool>(exists, vehicle)) {
        state = {};
        auto_repair_vehicle = {};
        auto_repair_last_check = 0;
        auto_repair_last_repair = 0;
        return;
    }
    if (!(auto_repair_vehicle == vehicle)) {
        auto_repair_vehicle = vehicle;
        auto_repair_last_check = 0;
        auto_repair_last_repair = 0;
    }
    if (!state.active) {
        state.entity = vehicle;
        state.active = true;
    }
    const auto now = GetTickCount64();
    if (auto_repair_last_check && now - auto_repair_last_check < 3000) return;
    // Keep it clean too. The game has no dirt getter, so the level is simply set on every check.
    if (native_invoker::find_handler(set_vehicle_dirt_level)) {
        invoke<void>(set_vehicle_dirt_level, vehicle, 0.0f);
        if (!auto_repair_last_check) gta6master_log::write("Auto-repair is keeping the current vehicle clean.");
    }
    auto_repair_last_check = now;
    std::array<bool, 6> burst{};
    std::uint32_t burst_tyres{};
    for (std::size_t tyre = 0; tyre < burst.size(); ++tyre) {
        burst[tyre] = invoke<bool>(tracker_burst_check, vehicle, static_cast<std::int32_t>(tyre), false);
        if (burst[tyre]) ++burst_tyres;
    }
    float engine_current{}, engine_maximum{};
    const bool engine_read = vehicle_spawn::engine_condition(vehicle, engine_current, engine_maximum);
    const bool engine_damaged = engine_read && engine_current < engine_maximum * 0.999f;
    // The reference trainer uses a legacy 900-point threshold. Its own repair callback
    // documents target vehicle health as 0..1, so compare against the target range.
    const float body_current = invoke<float>(get_vehicle_body_health, vehicle);
    const bool body_read = std::isfinite(body_current) && body_current >= 0.0f && body_current <= 1.0f;
    const bool body_damaged = body_read && body_current < 0.999f;
    const bool damage_detected = burst_tyres != 0 || engine_damaged || body_damaged;
    if (!damage_detected && !auto_repair_last_repair) return;
    if (!damage_detected && auto_repair_last_repair &&
        now - auto_repair_last_repair < 10000) return;
    if (!damage_detected) {
        auto_repair_last_repair = 0;
        return;
    }

    invoke<void>(set_vehicle_fixed, vehicle);
    for (std::size_t tyre = 0; tyre < burst.size(); ++tyre)
        if (burst[tyre]) invoke<void>(tracker_tyre_fix, vehicle, static_cast<std::int32_t>(tyre));
    auto_repair_last_repair = now;
    std::uint32_t burst_tyres_after{};
    for (std::size_t tyre = 0; tyre < burst.size(); ++tyre)
        if (invoke<bool>(tracker_burst_check, vehicle, static_cast<std::int32_t>(tyre), false))
            ++burst_tyres_after;
    float engine_current_after{}, engine_maximum_after{};
    const bool engine_read_after = vehicle_spawn::engine_condition(
        vehicle, engine_current_after, engine_maximum_after);
    const float body_current_after = invoke<float>(get_vehicle_body_health, vehicle);
    const bool body_read_after = std::isfinite(body_current_after) &&
        body_current_after >= 0.0f && body_current_after <= 1.0f;
    gta6master_log::write("Automatic vehicle repair submitted. burst tyres before repair=" +
        std::to_string(burst_tyres) + ", burst tyres after repair readback=" +
        std::to_string(burst_tyres_after) + ", engine read=" + (engine_read ? "yes" : "no") +
        (engine_read ? ", engine condition=" + std::to_string(engine_current) + "/" +
            std::to_string(engine_maximum) : "") + ", body read=" + (body_read ? "yes" : "no") +
        (body_read ? ", body condition=" + std::to_string(body_current) : "") +
        ", engine after read=" +
        (engine_read_after ? "yes" : "no") + (engine_read_after ? ", engine condition after=" +
            std::to_string(engine_current_after) + "/" + std::to_string(engine_maximum_after) : "") +
        ", body after read=" + (body_read_after ? "yes" : "no") +
        (body_read_after ? ", body condition after=" + std::to_string(body_current_after) : ""));
}
void vehicle_speed_tick(Entity vehicle) {
    const auto window = menu_window.load(std::memory_order_acquire);
    if (!window || !IsWindowVisible(window)) {
        vehicle_speed_mps.store(std::numeric_limits<float>::quiet_NaN(), std::memory_order_release);
        vehicle_engine_current.store(std::numeric_limits<float>::quiet_NaN(), std::memory_order_release);
        vehicle_engine_maximum.store(std::numeric_limits<float>::quiet_NaN(), std::memory_order_release);
        vehicle_speed_last_update = 0;
        vehicle_engine_last_update = 0;
        vehicle_engine_target = {};
        return;
    }

    const auto now = GetTickCount64();
    if (vehicle_speed_last_update && now - vehicle_speed_last_update < 100) return;
    vehicle_speed_last_update = now;
    if (!vehicle.IsValid()) {
        vehicle_speed_mps.store(std::numeric_limits<float>::quiet_NaN(), std::memory_order_release);
        vehicle_engine_current.store(std::numeric_limits<float>::quiet_NaN(), std::memory_order_release);
        vehicle_engine_maximum.store(std::numeric_limits<float>::quiet_NaN(), std::memory_order_release);
        vehicle_engine_last_update = 0;
        vehicle_engine_target = {};
        return;
    }

    if (handlers({get_entity_speed})) {
        const auto speed = invoke<float>(get_entity_speed, vehicle);
        vehicle_speed_mps.store(std::isfinite(speed) && speed >= 0.0f ? speed :
            std::numeric_limits<float>::quiet_NaN(), std::memory_order_release);
    } else {
        vehicle_speed_mps.store(std::numeric_limits<float>::quiet_NaN(), std::memory_order_release);
    }
    if (!(vehicle == vehicle_engine_target)) {
        vehicle_engine_target = vehicle;
        vehicle_engine_last_update = 0;
        vehicle_engine_current.store(std::numeric_limits<float>::quiet_NaN(), std::memory_order_release);
        vehicle_engine_maximum.store(std::numeric_limits<float>::quiet_NaN(), std::memory_order_release);
    }
    if (!vehicle_engine_last_update || now - vehicle_engine_last_update >= 500) {
        vehicle_engine_last_update = now;
        float current{}, maximum{};
        if (vehicle_spawn::engine_condition(vehicle, current, maximum) && maximum > 0.0f) {
            vehicle_engine_current.store(current, std::memory_order_release);
            vehicle_engine_maximum.store(maximum, std::memory_order_release);
        } else {
            vehicle_engine_current.store(std::numeric_limits<float>::quiet_NaN(), std::memory_order_release);
            vehicle_engine_maximum.store(std::numeric_limits<float>::quiet_NaN(), std::memory_order_release);
        }
    }
}
void finish_tracker_removal(Text result) {
    tracker_removal = {};
    tracker_is_pending.store(false, std::memory_order_release);
    game_features::report_status(result);
}
void tracker_tick(Ped ped, Entity vehicle) {
    if (!tracker_is_pending.load(std::memory_order_acquire)) return;
    const auto now = GetTickCount64();
    if (!(ped == tracker_removal.ped) || !(vehicle == tracker_removal.vehicle) ||
        !invoke<bool>(exists, vehicle)) {
        finish_tracker_removal(Text::TrackerCancelled);
        return;
    }
    std::uint32_t entity_id{};
    if (!vehicle_entity_id(vehicle, entity_id) || entity_id != tracker_removal.entity_id) {
        finish_tracker_removal(Text::TrackerCancelled);
        return;
    }
    if (now - tracker_removal.last_check < 100) return;
    tracker_removal.last_check = now;
    TrackerPart current{};
    const auto scan = scan_tracker(vehicle, current);
    if (scan == TrackerScan::Absent) {
        finish_tracker_removal(Text::TrackerRemoved);
        return;
    }
    if (scan == TrackerScan::NotRemovable) {
        finish_tracker_removal(Text::TrackerNotRemovable);
        return;
    }
    if (scan == TrackerScan::Failed) {
        if (now - tracker_removal.started >= 5000) finish_tracker_removal(Text::TrackerUnconfirmed);
        return;
    }
    if (current.id != tracker_removal.part) {
        finish_tracker_removal(Text::TrackerChanged);
        return;
    }
    if (now - tracker_removal.last_submit < 2000) return;
    if (tracker_removal.attempts >= 3) {
        finish_tracker_removal(Text::TrackerUnconfirmed);
        return;
    }
    tracker_removal.last_submit = now;
    ++tracker_removal.attempts;
    invoke<void>(mod_remove, vehicle, tracker_removal.part);
    gta6master_log::write("Tracker removal retry sent. attempt=" + std::to_string(tracker_removal.attempts));
}
void spawn_tracker_tick() {
    if (!spawn_tracker.active) return;
    const auto now = GetTickCount64();
    std::uint32_t entity_id{};
    if (!invoke<bool>(exists, spawn_tracker.vehicle) || !vehicle_entity_id(spawn_tracker.vehicle, entity_id) ||
        entity_id != spawn_tracker.entity_id) {
        gta6master_log::write("Spawned vehicle tracker removal stopped: the vehicle disappeared.");
        spawn_tracker = {};
        return;
    }
    if (now - spawn_tracker.last_check < 250) return;
    spawn_tracker.last_check = now;
    TrackerPart current{};
    const auto scan = scan_tracker(spawn_tracker.vehicle, current);
    if (scan == TrackerScan::Absent) {
        if (spawn_tracker.attempts) {
            gta6master_log::write("Spawned vehicle tracker removal confirmed. attempts=" +
                std::to_string(spawn_tracker.attempts));
            game_features::report_status(Text::TrackerRemoved);
            spawn_tracker = {};
        } else if (now - spawn_tracker.started >= 10000) {
            gta6master_log::write("Spawned vehicle has no supported tracker.");
            spawn_tracker = {};
        }
        return;
    }
    if (scan == TrackerScan::NotRemovable) {
        gta6master_log::write("Spawned vehicle tracker is marked as not removable. part=" +
            std::to_string(current.id));
        game_features::report_status(Text::TrackerNotRemovable);
        spawn_tracker = {};
        return;
    }
    if (scan == TrackerScan::Failed) {
        if (now - spawn_tracker.started >= 10000) {
            gta6master_log::write("Spawned vehicle tracker removal could not read the vehicle parts.");
            if (spawn_tracker.attempts) game_features::report_status(Text::TrackerUnconfirmed);
            spawn_tracker = {};
        }
        return;
    }
    if (spawn_tracker.attempts && current.id == spawn_tracker.part && now - spawn_tracker.last_submit < 2000) return;
    if (spawn_tracker.attempts >= 3) {
        gta6master_log::write("Spawned vehicle tracker removal could not be confirmed. part=" +
            std::to_string(current.id));
        game_features::report_status(Text::TrackerUnconfirmed);
        spawn_tracker = {};
        return;
    }
    spawn_tracker.part = current.id;
    spawn_tracker.last_submit = now;
    ++spawn_tracker.attempts;
    invoke<void>(mod_remove, spawn_tracker.vehicle, current.id);
    gta6master_log::write("Spawned vehicle tracker removal sent. part=" + std::to_string(current.id) +
        ", vehicle id=" + std::to_string(spawn_tracker.entity_id) + ", attempt=" +
        std::to_string(spawn_tracker.attempts));
}
void restore_nitro() {
    if (nitro.phase == Nitro::Phase::Idle || nitro.phase == Nitro::Phase::Restoring) return;
    if (!invoke<bool>(exists, nitro.vehicle) || nitro.original == nitro_part) { nitro = {}; return; }
    invoke<void>(mod_remove, nitro.vehicle, nitro_part);
    if (nitro.original) invoke<void>(mod_add, nitro.vehicle, nitro.original);
    nitro.phase = Nitro::Phase::Restoring;
    nitro.submitted = GetTickCount64();
    gta6master_log::write("Original nitro part restoration requested.");
}
void nitro_tick(Entity vehicle) {
    auto& wanted = desired[static_cast<std::size_t>(Toggle::Nitro)];
    const auto now = GetTickCount64();
    if (!wanted.load() || !(nitro.vehicle == vehicle)) restore_nitro();
    if (nitro.phase == Nitro::Phase::Restoring) {
        std::uint32_t actual{};
        if (!invoke<bool>(exists, nitro.vehicle) ||
            (now - nitro.submitted >= 100 && vehicle_part(nitro.vehicle, nitro_category, actual) && actual == nitro.original)) {
            nitro = {};
        } else if (now - nitro.submitted > 5000) {
            gta6master_log::write("Nitro part restoration could not be confirmed; no retry submitted.");
            game_features::report_status(Text::NitroFailed);
            wanted.store(false);
            nitro = {};
        }
        return;
    }
    if (!wanted.load() || !vehicle.IsValid() || !invoke<bool>(exists, vehicle)) return;
    if (nitro.phase == Nitro::Phase::Idle) {
        std::uint32_t original{};
        if (!vehicle_part(vehicle, nitro_category, original)) return;
        nitro = {vehicle, original, Nitro::Phase::Installing, now};
        if (original != nitro_part) {
            if (original) invoke<void>(mod_remove, vehicle, original);
            invoke<void>(mod_add, vehicle, nitro_part);
        }
        game_features::report_status(Text::NitroPending);
    }
    std::uint32_t actual{};
    if (vehicle_part(vehicle, nitro_category, actual) && actual == nitro_part) {
        if (nitro.phase == Nitro::Phase::Installing) {
            nitro.phase = Nitro::Phase::Active;
            game_features::report_status(Text::NitroApplied);
        }
        // Verified handler 0x04A907B0 -> worker 0x04AA0F10: current = capacity * ratio.
        invoke<void>(nitro_fill, vehicle, 1.0f);
    } else if (nitro.phase == Nitro::Phase::Active || now - nitro.submitted > 5000) {
        wanted.store(false);
        restore_nitro();
        game_features::report_status(Text::NitroFailed);
    }
}
void restore_one(Toggle feature) {
    auto& state = applied[static_cast<std::size_t>(feature)];
    if (!state.active) return;
    if (invoke<bool>(exists, state.entity)) {
        switch (feature) {
        case Toggle::Invisible: invoke<void>(set_entity_visible, state.entity, true); break;
        case Toggle::VehicleInvisible: invoke<void>(set_entity_visible, state.entity, true); break;
        case Toggle::EntityGravity: invoke<void>(set_entity_has_gravity, state.entity, true); break;
        case Toggle::NoRagdoll: invoke<void>(ragdoll, state.entity, true); break;
        case Toggle::BulletproofTyres: invoke<void>(tyres, state.entity, state.flag); break;
        case Toggle::VehicleInvincible:
            invoke<void>(set_entity_invincible, state.entity, false);
            invoke<void>(set_vehicle_strong, state.entity, false);
            invoke<void>(set_vehicle_tyres_can_burst, state.entity, true);
            invoke<void>(set_vehicle_can_be_visibly_damaged, state.entity, true);
            vehicle_invincibility_last_apply = 0;
            break;
        case Toggle::NoDamage: invoke<void>(set_entity_can_be_damaged, state.entity, true); break;
        case Toggle::FreezePosition: invoke<void>(freeze, state.entity, false); break;
        case Toggle::NoCollision: invoke<void>(collision, state.entity, true, false, false); break;
        case Toggle::OnlyPlayerDamage: invoke<void>(only_player_damage, state.entity, false); break;
        case Toggle::InfiniteBreath: invoke<void>(set_ped_max_time_underwater, state.entity, -1.0f); break;
        default: break;
        }
    }
    state = {};
}
bool capture(Toggle feature, Entity entity, Applied& state) {
    state.entity = entity;
    switch (feature) {
    case Toggle::Invisible:
    case Toggle::VehicleInvisible:
    case Toggle::EntityGravity:
    case Toggle::NoRagdoll:
    case Toggle::NoDamage:
    case Toggle::FreezePosition:
    case Toggle::NoCollision:
    case Toggle::OnlyPlayerDamage:
        break;
    case Toggle::AutoHeal:
        break;
    case Toggle::BulletproofTyres: {
        const auto comp = component(entity, 0x0515D910);
        std::uint32_t flags{};
        if (!read(comp ? comp + 0x10 : 0, flags)) return false;
        state.flag = !(flags & 0x20); // can burst
        break;
    }
    case Toggle::VehicleInvincible: break;
    case Toggle::AutoRepair:
        break;
    default: return false;
    }
    state.active = true;
    return true;
}
void stop_scene() {
    if (!teleport.scene_owned) return;
    teleport.scene_owned = false;
    invoke<void>(scene_stop);
}
// Unfreezes a held entity, back at the origin first when it is still at the target.
void let_go(bool go_back) {
    if (teleport.hold == Teleport::Hold::None) return;
    const bool at_target = teleport.hold == Teleport::Hold::Target;
    teleport.hold = Teleport::Hold::None;
    if (!invoke<bool>(exists, teleport.entity)) return;
    if (go_back && at_target)
        invoke<void>(move, teleport.entity, teleport.origin, teleport.origin_heading, false, std::int32_t{0}, 0.0f);
    const bool keep = teleport.entity == teleport.ped &&
        desired[static_cast<std::size_t>(Toggle::FreezePosition)].load();
    invoke<void>(freeze, teleport.entity, keep);
}
void finish_teleport(Text result) {
    let_go(false);
    stop_scene();
    if (result == Text::TeleportVerified) {
        if (teleport.undo) {
            last_teleport = {};
            has_teleport_undo.store(false, std::memory_order_release);
        } else if (teleport.origin_valid) {
            last_teleport = {teleport.ped, teleport.entity, teleport.origin, teleport.origin_heading, true};
            has_teleport_undo.store(true, std::memory_order_release);
        } else {
            last_teleport = {};
            has_teleport_undo.store(false, std::memory_order_release);
        }
    }
    invoke<void>(clear_focus);
    teleport = {};
    teleport_last_result = result;
    ++teleport_finished;
    teleport_active.store(false);
    game_features::report_status(result);
}
bool finite(Vector3 value) { return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z); }
bool parse_model_key(std::string_view input, std::uint64_t& model) noexcept {
    if (input.starts_with("0x") || input.starts_with("0X")) input.remove_prefix(2);
    if (input.empty() || input.size() > 16) return false;
    const auto [end, error] = std::from_chars(input.data(), input.data() + input.size(), model, 16);
    return error == std::errc{} && end == input.data() + input.size() && model != 0;
}
void release_ped_spawn_model() noexcept {
    if (ped_spawn_work.model && find_handler(model_release))
        invoke<void>(model_release, static_cast<std::uint64_t>(ped_spawn_work.model));
    ped_spawn_work = {};
    ped_spawn_pending_state.store(false, std::memory_order_release);
}
Text begin_ped_spawn(std::uint64_t model, Ped ped) {
    if (ped_spawn_faulted_state.load(std::memory_order_acquire)) return Text::PedSpawnFaulted;
    if (ped_spawn_pending_state.load(std::memory_order_acquire) || ped_spawn_work.active)
        return Text::PedSpawnBusy;
    spawned_peds.erase(std::remove_if(spawned_peds.begin(), spawned_peds.end(),
        [](Ped spawned) { return !invoke<bool>(exists, spawned); }), spawned_peds.end());
    spawned_ped_count_state.store(spawned_peds.size(), std::memory_order_release);
    if (spawned_peds.size() >= max_spawned_peds) return Text::PedSpawnLimitReached;
    if (!ped.IsValid() || !invoke<bool>(exists, ped)) return Text::LocalPlayerNotReady;
    if (!model || !invoke<bool>(model_is_ped, model)) return Text::PedSpawnInvalidModel;
    const auto position = invoke<Vector3>(coordinates, ped, true);
    const auto angle = invoke<float>(heading_get, ped);
    if (!finite(position) || !std::isfinite(angle)) return Text::ActionFailed;
    const float radians = angle * 0.01745329251994329577f;
    ped_spawn_work = {ped, model,
        {position.x - std::sin(radians) * 2.5f,
         position.y + std::cos(radians) * 2.5f, position.z},
        angle, GetTickCount64(), 0, true};
    ped_spawn_pending_state.store(true, std::memory_order_release);
    invoke<void>(model_request, model);
    gta6master_log::write("Requested Ped model key=" + std::to_string(model));
    return Text::PedSpawnLoading;
}
void remove_tracked_peds() noexcept {
    std::vector<Ped> remaining;
    remaining.reserve(spawned_peds.size());
    std::size_t removed{};
    // The Peds belong to the script thread that created them; delete them from a script context.
    native_invoker::ScriptThreadScope script;
    for (const auto ped : spawned_peds) {
        if (!invoke<bool>(exists, ped)) {
            ++removed;
            continue;
        }
        invoke<void>(delete_entity, ped);
        if (invoke<bool>(exists, ped)) remaining.push_back(ped);
        else ++removed;
    }
    spawned_peds = std::move(remaining);
    spawned_ped_count_state.store(spawned_peds.size(), std::memory_order_release);
    gta6master_log::write("Cleanup of tool-spawned Peds. removed=" + std::to_string(removed) +
        ", still present=" + std::to_string(spawned_peds.size()));
}
void ped_spawn_tick() {
    if (!ped_spawn_work.active) return;
    const auto now = GetTickCount64();
    if (!(invoke<Ped>(player, 0) == ped_spawn_work.player) || !invoke<bool>(exists, ped_spawn_work.player)) {
        release_ped_spawn_model();
        game_features::report_status(Text::PedSpawnPlayerChanged);
        return;
    }
    if (now - ped_spawn_work.started > 20000) {
        release_ped_spawn_model();
        game_features::report_status(Text::PedSpawnLoadTimeout);
        return;
    }
    if (now < ped_spawn_work.next_poll) return;
    ped_spawn_work.next_poll = now + 100;
    if (!invoke<bool>(model_loaded, static_cast<std::uint64_t>(ped_spawn_work.model))) return;

    const auto model = ped_spawn_work.model;
    {
        char details[192];
        std::snprintf(details, sizeof(details),
            "Submitting CREATE_PED. model=0x%016llX position=(%.2f, %.2f, %.2f) heading=%.2f",
            static_cast<unsigned long long>(model), ped_spawn_work.position.x,
            ped_spawn_work.position.y, ped_spawn_work.position.z, ped_spawn_work.heading);
        gta6master_log::write(details);
    }
    Ped ped{};
    std::uint32_t create_fault{};
    {
        // CREATE_PED registers the Ped with the active script thread; outside one it faults.
        native_invoker::ScriptThreadScope script;
        if (!script.active()) {
            release_ped_spawn_model();
            game_features::report_status(Text::PedSpawnNoScriptThread);
            return;
        }
        gta6master_log::write("CREATE_PED runs as script thread " + std::to_string(script.thread_id()) + ".");
        ped = invoke<Ped>(create_ped, static_cast<std::uint64_t>(model),
            ped_spawn_work.position, ped_spawn_work.heading);
        create_fault = native_invoker::last_call_fault();
    }
    if (create_fault) {
        ped_spawn_faulted_state.store(true, std::memory_order_release);
        ped_spawn_work = {};
        ped_spawn_pending_state.store(false, std::memory_order_release);
        gta6master_log::write("CREATE_PED faulted inside the game. The model was not released, "
            "and person spawning is blocked until the trainer is injected into a restarted game.");
        game_features::report_status(Text::PedSpawnFaulted);
        return;
    }
    release_ped_spawn_model();
    if (!ped.IsValid() || !invoke<bool>(exists, ped)) {
        game_features::report_status(Text::PedSpawnUnconfirmed);
        gta6master_log::write("CREATE_PED returned no existing entity. model=" + std::to_string(model));
        return;
    }
    if (!invoke<bool>(is_entity_a_ped, ped)) {
        {
            native_invoker::ScriptThreadScope script;
            invoke<void>(delete_entity, ped);
        }
        gta6master_log::write("CREATE_PED returned an entity that failed the Ped-type check. model=" +
            std::to_string(model) + ", deleted=" +
            (invoke<bool>(exists, ped) ? "not confirmed" : "yes"));
        game_features::report_status(Text::PedSpawnUnconfirmed);
        return;
    }
    spawned_peds.push_back(ped);
    spawned_ped_count_state.store(spawned_peds.size(), std::memory_order_release);
    gta6master_log::write("Created and tracked Ped. model=" + std::to_string(model) +
        ", guid_low=" + std::to_string(ped.Low) + ", guid_high=" + std::to_string(ped.High));
    game_features::report_status(Text::PedSpawnCreated);
}
// The probe starts high above the point, so it returns the highest surface: a roof when the
// point is on a building.
std::optional<float> ground_height(float x, float y) {
    float z{};
    Vector3 normal{};
    Vector3 probe{};
    probe.x = x;
    probe.y = y;
    probe.z = 1000.0f;
    if (!invoke<bool>(ground_query, probe, &z, &normal) || !std::isfinite(z)) return std::nullopt;
    return z;
}
// There is no known water Native in this build. Sea level is about 0, every street seen in the logs
// is 1.2 m or higher, and the probe ignores water, so ground below this is the sea or river bed.
constexpr float dry_land = 0.5f;
struct LandingSpot {
    Vector3 position{};
    float distance{};
};
// Map waypoints on buildings would land the player on the roof. Walk outward from the target
// along 16 rays; on a ray that drops sharply (a building edge) and then levels out, the level
// part is the street. The nearest such point wins, the higher one on ties so a pier edge does
// not beat the street. Ordinary ground and hills have no sharp drop, so the target is kept.
// The waypoint's own height (`hint_z`, about a metre above the street at map icons) tells the
// street from a lower roof, porch or awning: a level part more than a metre above it is walked
// over, and a point near it wins over every other one. It also lets a street at sea level
// through, which `dry_land` would otherwise take for water (the Yasmani icon: marker 1.37 m,
// street 0.1 m, a porch at 3.3 m that the player should not land on).
std::optional<LandingSpot> street_level_near(Vector3 center, float center_z, float hint_z) {
    constexpr int rays = 16;
    // Map icons sit in the middle of the building (at roof height), not at the door, so the
    // street next to the wall is the closest the player can land to the entrance. 2 m samples
    // land on the pavement by the wall instead of up to 4 m past it.
    constexpr int steps = 24;
    constexpr float step = 2.0f;      // metres between samples, up to 48 m out
    constexpr float edge_drop = 2.5f; // drop over one step that counts as a building edge
    constexpr float level = 2.0f;     // height change that still counts as level ground
    constexpr float min_drop = 2.5f;  // the street must be this far below the target
    constexpr float hint_above = 1.0f; // the street is at most this far above the waypoint
    constexpr float hint_below = 2.5f; // and at most this far below it
    const bool hinted = std::isfinite(hint_z) && center_z - hint_z >= min_drop;
    std::optional<LandingSpot> best;
    bool best_hinted = false;
    for (int ray = 0; ray < rays; ++ray) {
        const float angle = static_cast<float>(ray) * 6.28318531f / rays;
        // `previous` is the last sample; once the ray has dropped it is the first point past the
        // edge, which is where the player lands when the next sample shows it is level ground.
        Vector3 previous{center.x, center.y, center_z};
        float previous_radius = 0.0f;
        bool dropped = false;
        for (int i = 1; i <= steps; ++i) {
            const float radius = static_cast<float>(i) * step;
            const float x = center.x + std::cos(angle) * radius;
            const float y = center.y + std::sin(angle) * radius;
            const auto z = ground_height(x, y);
            if (!z) break; // Collision there is not loaded.
            if (previous.z - *z >= edge_drop) {
                dropped = true; // Keep walking down stepped roofs and ledges.
            } else if (dropped) {
                // Steps and ramps down are fine; rising ground or a point too high to be the street
                // ends the ray.
                if (*z - previous.z > level || center_z - previous.z < min_drop) break;
                const bool near_hint = hinted && previous.z <= hint_z + hint_above &&
                    previous.z >= hint_z - hint_below;
                if (previous.z < dry_land && !near_hint) break;
                const bool better = !best || (near_hint && !best_hinted) ||
                    (near_hint == best_hinted && (previous_radius < best->distance ||
                        (previous_radius == best->distance && previous.z > best->position.z)));
                if (better) {
                    LandingSpot found{};
                    found.position = previous;
                    found.distance = previous_radius;
                    best = found;
                    best_hinted = near_hint;
                }
                // Above the waypoint it is a porch or a lower roof: walk on towards the street.
                if (!hinted || near_hint || previous.z < hint_z) break;
            }
            previous = {x, y, *z};
            previous_radius = radius;
        }
    }
    return best;
}
// A waypoint in the water: use the nearest dry ground, up to 96 m away.
std::optional<LandingSpot> dry_land_near(Vector3 center) {
    constexpr int rays = 16;
    constexpr int steps = 24;
    constexpr float step = 4.0f;
    std::optional<LandingSpot> best;
    for (int ray = 0; ray < rays; ++ray) {
        const float angle = static_cast<float>(ray) * 6.28318531f / rays;
        for (int i = 1; i <= steps; ++i) {
            const float radius = static_cast<float>(i) * step;
            if (best && radius >= best->distance) break;
            const float x = center.x + std::cos(angle) * radius;
            const float y = center.y + std::sin(angle) * radius;
            const auto z = ground_height(x, y);
            if (!z) break;
            if (*z < dry_land) continue;
            LandingSpot found{};
            found.position.x = x;
            found.position.y = y;
            found.position.z = *z;
            found.distance = radius;
            best = found;
            break;
        }
    }
    return best;
}
// Picks a dry spot `distance` metres from an activity, starting on the side the player comes from
// and fanning out to both sides, so the game sees the player arrive instead of appear on it.
LandingSpot approach_point(Vector3 center, Vector3 origin, bool origin_valid, float distance) {
    constexpr float pi = 3.14159265f;
    const float dx = origin.x - center.x;
    const float dy = origin.y - center.y;
    const float base = origin_valid && std::hypot(dx, dy) > 1.0f ? std::atan2(dy, dx) : -pi / 2.0f;
    LandingSpot fallback{};
    fallback.position.x = center.x + std::cos(base) * distance;
    fallback.position.y = center.y + std::sin(base) * distance;
    fallback.position.z = center.z;
    fallback.distance = distance;
    for (int i = 0; i < 16; ++i) {
        const float side = (i % 2 == 0) ? 1.0f : -1.0f;
        const float angle = base + side * static_cast<float>((i + 1) / 2) * (pi / 8.0f);
        const float x = center.x + std::cos(angle) * distance;
        const float y = center.y + std::sin(angle) * distance;
        const auto z = ground_height(x, y);
        if (!z || *z < dry_land) continue;
        LandingSpot spot{};
        spot.position.x = x;
        spot.position.y = y;
        spot.position.z = *z;
        spot.distance = distance;
        return spot;
    }
    return fallback; // Collision there is not loaded yet; the ground and water checks still run.
}
// What says there is something to stand on at the target, or null while nothing does. For a known spot
// the game's own answer can take over 11 s (Tyrone), so the ground probe counts too once it has
// answered for 0.6 s, as in Kerosene's teleport. It finds the highest surface: below a roof only the
// game's answer counts.
const char* collision_source(ULONGLONG now) {
    if (invoke<bool>(collision_ready, teleport.target)) return "reported by the game";
    if (teleport.ground) return nullptr;
    if (teleport.hold == Teleport::Hold::Target && now - teleport.held >= hold_minimum &&
        find_handler(collision_around) && invoke<bool>(collision_around, teleport.entity))
        return "reported around the character";
    const auto z = ground_height(teleport.target.x, teleport.target.y);
    if (!z || *z > teleport.target.z + 0.5f || *z < teleport.target.z - 3.0f) {
        teleport.probed = 0;
        return nullptr;
    }
    if (!teleport.probed) teleport.probed = now;
    return now - teleport.probed < 600 ? nullptr : "found by the ground probe";
}
bool collision_there(ULONGLONG now) {
    const char* source = collision_source(now);
    if (!source) return false;
    if (!teleport.ground && !teleport.collision_logged) {
        teleport.collision_logged = true;
        char details[160];
        std::snprintf(details, sizeof(details), "Teleport collision at (%.2f, %.2f, %.2f): %s after %llu ms.",
            teleport.target.x, teleport.target.y, teleport.target.z, source,
            static_cast<unsigned long long>(now - teleport.started));
        gta6master_log::write(details);
    }
    return true;
}
// Asks the game to load everything around the final target. False when there is nothing to wait for.
bool begin_scene(ULONGLONG now) {
    teleport.scene = Teleport::Scene::Done;
    if (scene_faulted || !handlers({scene_start_sphere, scene_stop, scene_active, scene_loaded})) return false;
    // Starting one replaces whatever is loading, so leave the game's own alone.
    if (invoke<bool>(scene_active)) {
        gta6master_log::write("Teleport scene: the game is loading a scene of its own; not preloading.");
        return false;
    }
    const bool accepted = invoke<bool>(scene_start_sphere, teleport.target, scene_radius, std::int32_t{0});
    if (native_invoker::last_call_fault()) {
        scene_faulted = true;
        gta6master_log::write("Teleport scene: the preload failed inside the game; off for this session.");
        return false;
    }
    if (!accepted) {
        gta6master_log::write("Teleport scene: the game refused the preload.");
        return false;
    }
    teleport.scene = Teleport::Scene::Loading;
    teleport.scene_owned = true;
    teleport.scene_started = now;
    return true;
}
// True while the teleport should keep waiting for the scene.
bool scene_loading(Entity entity, ULONGLONG now) {
    const auto elapsed = now - teleport.scene_started;
    const char* outcome{};
    if (!invoke<bool>(scene_active)) {
        teleport.scene_owned = false;
        outcome = "ended by the game";
    } else if (invoke<bool>(scene_loaded)) {
        outcome = "ready";
    } else if (elapsed >= scene_wait_limit) {
        outcome = "not ready, no longer waiting for it";
    } else if (teleport.origin_valid) {
        // With the streaming focus away the ground under the character can unload.
        const auto position = invoke<Vector3>(coordinates, entity, true);
        if (finite(position) && position.z < teleport.origin.z - 5.0f) outcome = "cut short, the character is falling";
    }
    if (!outcome) return true;
    teleport.scene = Teleport::Scene::Done;
    char details[192];
    std::snprintf(details, sizeof(details),
        "Teleport scene at (%.2f, %.2f, %.2f), radius %.0f m: %s after %llu ms (%llu ms since the request).",
        teleport.target.x, teleport.target.y, teleport.target.z, scene_radius, outcome,
        static_cast<unsigned long long>(elapsed), static_cast<unsigned long long>(now - teleport.started));
    gta6master_log::write(details);
    return false;
}
void move_to_target(Entity entity, ULONGLONG now) {
    invoke<void>(move, entity, teleport.target, teleport.heading, false, std::int32_t{0}, 0.0f);
    teleport.moved = true;
    teleport.placed = now;
}
// Freezes the entity at the target, or back at the origin. False when the game does not take the freeze.
bool begin_hold(Entity entity, Teleport::Hold where, ULONGLONG now) {
    const bool home = where == Teleport::Hold::Origin;
    invoke<void>(freeze, entity, true);
    if (native_invoker::last_call_fault()) return false;
    stop_scene();
    invoke<void>(clear_focus); // from here on the game streams around the player
    const auto& spot = home ? teleport.origin : teleport.target;
    invoke<void>(collision_request, spot);
    invoke<void>(move, entity, spot, home ? teleport.origin_heading : teleport.heading, false, std::int32_t{0}, 0.0f);
    teleport.hold = where;
    teleport.held = now;
    teleport.probed = 0;
    teleport.ready_samples = 0;
    return true;
}
// Takes a held entity back to where the teleport started, to end there with `result`.
void go_home(Entity entity, Text result, ULONGLONG now) {
    teleport.hold_result = result;
    if (begin_hold(entity, Teleport::Hold::Origin, now)) return;
    let_go(true);
    finish_teleport(result);
}
void hold_tick(Entity entity, ULONGLONG now) {
    const bool home = teleport.hold == Teleport::Hold::Origin;
    const auto spot = home ? teleport.origin : teleport.target;
    const auto elapsed = now - teleport.held;
    invoke<void>(freeze, entity, true); // noclip uses the same request: switched off meanwhile, it took it back
    if (elapsed >= 100) {
        const auto at = invoke<Vector3>(coordinates, entity, true);
        const float drift = finite(at) ? std::hypot(at.x - spot.x, at.y - spot.y, at.z - spot.z) : 0.0f;
        if (drift > 50.0f) { // a respawn or a mission: the character is the game's again
            gta6master_log::write("Teleport hold: the game moved the character away; letting go.");
            finish_teleport(home ? teleport.hold_result : Text::TeleportCancelled);
            return;
        }
        if (drift > 0.5f)
            invoke<void>(move, entity, spot, home ? teleport.origin_heading : teleport.heading, false,
                std::int32_t{0}, 0.0f);
    }
    invoke<void>(collision_request, spot);
    if (home) {
        const bool loaded = invoke<bool>(collision_ready, spot) ||
            (find_handler(collision_around) && invoke<bool>(collision_around, entity));
        if ((loaded && elapsed >= hold_minimum) || elapsed >= hold_home_limit) finish_teleport(teleport.hold_result);
        return;
    }
    if (collision_there(now)) {
        if (++teleport.ready_samples < 3 || elapsed < hold_minimum) return;
        char details[96];
        std::snprintf(details, sizeof(details), "Teleport hold: let go after %llu ms.",
            static_cast<unsigned long long>(elapsed));
        gta6master_log::write(details);
        let_go(false);
        teleport.moved = true;
        teleport.placed = now;
        return;
    }
    teleport.ready_samples = 0;
    if (elapsed < hold_limit) return;
    gta6master_log::write("Teleport hold: the ground there never loaded; going back to where the teleport started.");
    go_home(entity, Text::TeleportTimedOut, now);
}
void teleport_tick() {
    if (!teleport_active.load()) return;
    const auto ped = invoke<Ped>(player, 0);
    const auto vehicle = ped.IsValid() ? invoke<Entity>(current_vehicle, ped, false) : Entity{};
    const auto target = vehicle.IsValid() ? vehicle : ped;
    if (!(ped == teleport.ped) || !(target == teleport.entity) || !invoke<bool>(exists, target)) {
        finish_teleport(Text::TeleportCancelled); return;
    }
    const auto now = GetTickCount64();
    if (teleport.hold != Teleport::Hold::None) { hold_tick(target, now); return; }
    // The scene wait has a limit of its own.
    if (!teleport.moved && teleport.scene != Teleport::Scene::Loading && now - teleport.started > 12000) {
        char details[192];
        std::snprintf(details, sizeof(details),
            "Teleport to (%.2f, %.2f, %.2f) timed out: ground %s, collision ready samples %u.",
            teleport.target.x, teleport.target.y, teleport.target.z,
            !teleport.ground ? "not needed" : teleport.ground_found ? "found" : "never found",
            teleport.ready_samples);
        gta6master_log::write(details);
        finish_teleport(Text::TeleportTimedOut);
        return;
    }
    if (teleport.moved) {
        if (now - teleport.placed < 100) return;
        const auto after = invoke<Vector3>(coordinates, target, true);
        finish_teleport(finite(after) && std::hypot(after.x - teleport.target.x, after.y - teleport.target.y,
            after.z - teleport.target.z) < 5.0f ? Text::TeleportVerified : Text::TeleportCheckLogs);
        return;
    }
    // The game can move the streaming focus back to the player while we wait (seen on the first
    // teleport after loading a save, which then never loaded); keep pointing it at the target.
    if (now - teleport.focused >= 1000) {
        invoke<void>(focus, teleport.target, Vector3{});
        teleport.focused = now;
    }
    invoke<void>(collision_request, teleport.target);
    // A standing character's position is about 1 m above its feet; any less and it arrives waist-deep
    // in the ground and stays there until it moves.
    constexpr float clearance = 1.0f;
    // A known spot loads its scene right away, next to the collision. A ground search has to find the
    // final target first, so there the scene comes last and the move follows it.
    if (!teleport.ground && teleport.scene == Teleport::Scene::NotAsked) begin_scene(now);
    const bool waiting_for_scene = teleport.scene == Teleport::Scene::Loading && scene_loading(target, now);
    if (teleport.ground && teleport.scene != Teleport::Scene::NotAsked) {
        if (waiting_for_scene) return;
        if (const auto z = ground_height(teleport.target.x, teleport.target.y))
            teleport.target.z = *z + clearance;
        move_to_target(target, now);
        return;
    }
    float ground_z{};
    if (teleport.ground) {
        const auto z = ground_height(teleport.target.x, teleport.target.y);
        if (!z) return;
        teleport.ground_found = true;
        ground_z = *z;
        teleport.target.z = ground_z + clearance;
    }
    if (!collision_there(now)) {
        teleport.ready_samples = 0;
        if (teleport.ground || waiting_for_scene || teleport.hold_refused || !teleport.origin_valid ||
            now - teleport.started < hold_after || !find_handler(freeze)) return;
        const auto z = ground_height(teleport.target.x, teleport.target.y);
        const bool held = begin_hold(target, Teleport::Hold::Target, now);
        teleport.hold_refused = !held;
        char probe[32] = "nothing";
        if (z) std::snprintf(probe, sizeof(probe), "%.2f", *z);
        char details[224];
        std::snprintf(details, sizeof(details),
            "Teleport collision at (%.2f, %.2f, %.2f): none after %llu ms (ground probe: %s); %s.",
            teleport.target.x, teleport.target.y, teleport.target.z,
            static_cast<unsigned long long>(now - teleport.started), probe,
            held ? "holding the character there while it loads" : "the character cannot be held there");
        gta6master_log::write(details);
        return;
    }
    if (++teleport.ready_samples < 3 || now - teleport.started < 200 || waiting_for_scene) return;
    if (teleport.approach > 0.0f && !teleport.approach_done) {
        teleport.approach_done = true;
        const Vector3 activity = teleport.target;
        const auto spot = approach_point(activity, teleport.origin, teleport.origin_valid, teleport.approach);
        const float dx = activity.x - spot.position.x;
        const float dy = activity.y - spot.position.y;
        // Game headings are degrees counter-clockwise from north (+Y).
        teleport.heading = std::atan2(-dx, dy) * 57.2957795f;
        if (teleport.heading < 0.0f) teleport.heading += 360.0f;
        char details[224];
        std::snprintf(details, sizeof(details),
            "Waypoint is on a map activity at (%.2f, %.2f); landing %.0f m away at (%.2f, %.2f) so the game "
            "can start it as the player arrives.", activity.x, activity.y, spot.distance,
            spot.position.x, spot.position.y);
        gta6master_log::write(details);
        teleport.target = spot.position;
        teleport.ready_samples = 0;
        invoke<void>(focus, teleport.target, Vector3{});
        invoke<void>(collision_request, teleport.target);
        return;
    }
    if (teleport.ground && !teleport.street_checked) {
        teleport.street_checked = true;
        const bool in_water = ground_z < dry_land;
        const auto spot = in_water ? dry_land_near(teleport.target)
                                   : street_level_near(teleport.target, ground_z, teleport.hint_z);
        char details[288];
        std::snprintf(details, sizeof(details),
            "Ground teleport (%s) target (%.2f, %.2f, ground %.2f, waypoint height %.2f) %s",
            target == ped ? "on foot" : "in a vehicle", teleport.target.x, teleport.target.y, ground_z,
            teleport.hint_z, in_water ? "looks like water; " : "");
        std::string message = details;
        if (spot) {
            std::snprintf(details, sizeof(details), "%susing %s %.1f m away at (%.2f, %.2f, %.2f).",
                in_water ? "" : "is raised; ", in_water ? "the nearest dry ground" : "the street level",
                spot->distance, spot->position.x, spot->position.y, spot->position.z);
        } else {
            std::snprintf(details, sizeof(details), "%s; keeping it.",
                in_water ? "has no dry ground within 96 m" : "has no lower street level nearby");
        }
        gta6master_log::write(message + details);
        if (spot) {
            teleport.target = spot->position;
            teleport.target.z += clearance;
            teleport.ready_samples = 0;
            invoke<void>(focus, teleport.target, Vector3{});
            invoke<void>(collision_request, teleport.target);
            return;
        }
    }
    if (teleport.ground && begin_scene(now)) return;
    move_to_target(target, now);
}
} // namespace

bool available(Toggle feature) noexcept {
    if (!handlers({player, exists})) return false;
    switch (feature) {
    case Toggle::NoRagdoll: return handlers({ragdoll});
    case Toggle::Invisible: return handlers({set_entity_visible});
    case Toggle::VehicleInvisible: return handlers({current_vehicle, set_entity_visible});
    case Toggle::EntityGravity: return handlers({set_entity_has_gravity});
    case Toggle::AutoHeal: return handlers({get_entity_health, get_entity_max_health, set_entity_health});
    case Toggle::NoDamage: return handlers({set_entity_can_be_damaged});
    case Toggle::FreezePosition: return handlers({freeze});
    case Toggle::NoCollision: return handlers({collision});
    case Toggle::OnlyPlayerDamage: return handlers({only_player_damage});
    case Toggle::InfiniteBreath: return handlers({set_ped_max_time_underwater});
    case Toggle::BulletproofTyres: return handlers({current_vehicle, tyres}) && executable(0x0515D910);
    case Toggle::VehicleInvincible:
        return handlers({current_vehicle, set_entity_invincible, set_vehicle_strong,
            set_vehicle_tyres_can_burst, set_vehicle_can_be_visibly_damaged});
    case Toggle::AutoRepair:
        return handlers({current_vehicle, set_vehicle_fixed, get_vehicle_body_health,
            tracker_burst_check, tracker_tyre_fix});
    case Toggle::Nitro: return handlers({current_vehicle, mod_add, mod_remove, nitro_fill}) &&
        executable(0x007BA630) && executable(0x04E681D0) && executable(0x01244DC0);
    default: return false;
    }
}
bool enabled(Toggle feature) noexcept {
    const auto index = static_cast<std::size_t>(feature);
    return index < count && desired[index].load();
}
bool set_enabled(Toggle feature, bool value) {
    if (!available(feature)) return false;
    auto action = [feature, value] {
        const auto index = static_cast<std::size_t>(feature);
        desired[index].store(value);
        if (!value) restore_one(feature);
        tick();
        if (feature == Toggle::Nitro) return value ? (!desired[index].load() ? Text::NitroFailed :
            nitro.phase == Nitro::Phase::Active ? Text::NitroApplied : Text::NitroPending) : Text::VehicleActionSent;
        if (feature == Toggle::InfiniteBreath && value)
            return applied[index].active ? Text::ModifiersApplied : Text::ModifierWaiting;
        return !value || applied[index].active ? Text::ModifiersApplied :
            ((feature == Toggle::BulletproofTyres || feature == Toggle::VehicleInvincible) ?
                Text::VehicleRequired : Text::ModifierWaiting);
    };
    // Turning off a temporary modifier must remain possible during a teleport/cash operation.
    if (!value) return queue([action] { game_features::report_status(action()); });
    return game_features::queue_action(Text::ActionQueued, std::move(action));
}
bool armour_available() noexcept { return handlers({player, armour_max, armour_set}); }
bool refill_armour() {
    if (!armour_available()) return false;
    return game_features::queue_action(Text::ActionQueued, [] {
        const auto ped = invoke<Ped>(player, 0);
        if (!ped.IsValid()) return Text::LocalPlayerNotReady;
        int parts{};
        for (int part = 0; part < 6; ++part) {
            const auto maximum = invoke<float>(armour_max, ped, part);
            if (!std::isfinite(maximum) || maximum <= 0) continue;
            invoke<void>(armour_set, ped, maximum, part);
            ++parts;
        }
        gta6master_log::write("Armour refill requested for " + std::to_string(parts) + " body parts.");
        return parts ? Text::ArmourSent : Text::ArmourUnavailable;
    });
}
bool tracker_available() noexcept {
    return handlers({player, current_vehicle, exists, mod_remove}) &&
        executable(0x007BA630) && executable(0x04E681D0);
}
bool tracker_pending() noexcept { return tracker_is_pending.load(std::memory_order_acquire); }
bool remove_vehicle_tracker() {
    if (!tracker_available() || tracker_pending()) return false;
    return game_features::queue_action(Text::TrackerQueued, [] {
        if (tracker_is_pending.load(std::memory_order_acquire)) return Text::TrackerBusy;
        const auto ped = invoke<Ped>(player, std::int32_t{0});
        if (!ped.IsValid() || !invoke<bool>(exists, ped)) return Text::LocalPlayerNotReady;
        const auto vehicle = invoke<Entity>(current_vehicle, ped, false);
        if (!vehicle.IsValid() || !invoke<bool>(exists, vehicle)) return Text::VehicleRequired;
        TrackerPart part{};
        const auto scan = scan_tracker(vehicle, part);
        if (scan == TrackerScan::Absent) return Text::TrackerNotPresent;
        if (scan == TrackerScan::NotRemovable) return Text::TrackerNotRemovable;
        if (scan != TrackerScan::Found) return Text::TrackerUnconfirmed;
        std::uint32_t id{};
        if (!vehicle_entity_id(vehicle, id)) return Text::TrackerUnconfirmed;
        const auto now = GetTickCount64();
        tracker_removal = {ped, vehicle, id, part.id, 1, now, now, now};
        invoke<void>(mod_remove, vehicle, part.id);
        tracker_is_pending.store(true, std::memory_order_release);
        gta6master_log::write("Tracker removal submitted. part=" + std::to_string(part.id) +
            ", vehicle id=" + std::to_string(id));
        return Text::TrackerPending;
    });
}
void set_remove_tracker_on_spawn(bool enabled) noexcept {
    spawn_tracker_enabled.store(enabled, std::memory_order_release);
}
void vehicle_spawned(Entity vehicle) {
    if (stopping || !spawn_tracker_enabled.load(std::memory_order_acquire) || !tracker_available() ||
        !vehicle.IsValid() || !invoke<bool>(exists, vehicle)) return;
    std::uint32_t id{};
    if (!vehicle_entity_id(vehicle, id)) {
        gta6master_log::write("Spawned vehicle tracker removal skipped: the vehicle id could not be read.");
        return;
    }
    const auto now = GetTickCount64();
    spawn_tracker = {vehicle, id, 0, 0, now, 0, 0, true};
    gta6master_log::write("Watching the spawned vehicle for a tracker. vehicle id=" + std::to_string(id));
}
bool ped_spawn_available() noexcept {
    return handlers({player, exists, coordinates, heading_get, model_is_ped, model_request,
        model_loaded, model_release, create_ped, delete_entity, is_entity_a_ped});
}
bool ped_spawn_blocked() noexcept {
    return ped_spawn_faulted_state.load(std::memory_order_acquire);
}
bool ped_spawn_pending() noexcept {
    return ped_spawn_pending_state.load(std::memory_order_acquire);
}
std::size_t spawned_ped_count() noexcept {
    return spawned_ped_count_state.load(std::memory_order_acquire);
}
bool spawn_ped(std::string_view model_key_hex) {
    std::uint64_t model{};
    if (!parse_model_key(model_key_hex, model)) {
        game_features::report_status(Text::PedSpawnInvalidModelKey);
        return false;
    }
    if (ped_spawn_blocked()) {
        game_features::report_status(Text::PedSpawnFaulted);
        return false;
    }
    if (!ped_spawn_available() || ped_spawn_pending()) return false;
    return game_features::queue_action(Text::ActionQueued, [model] {
        const auto ped = invoke<Ped>(player, 0);
        return begin_ped_spawn(model, ped);
    });
}
bool spawn_player_clone_available() noexcept {
    return ped_spawn_available() && handlers({model_get});
}
bool spawn_player_clone() {
    if (ped_spawn_blocked()) {
        game_features::report_status(Text::PedSpawnFaulted);
        return false;
    }
    if (!spawn_player_clone_available() || ped_spawn_pending()) return false;
    return game_features::queue_action(Text::ActionQueued, [] {
        const auto ped = invoke<Ped>(player, 0);
        if (!ped.IsValid() || !invoke<bool>(exists, ped)) return Text::LocalPlayerNotReady;
        // The reference trainer reads this model key as a raw 64-bit Native result.
        // The SDK convenience wrapper returns only the low 32-bit Hash.
        const auto model = invoke<std::uint64_t>(model_get, ped);
        return begin_ped_spawn(model, ped);
    });
}
bool delete_spawned_peds() {
    if (!ped_spawn_available()) return false;
    return game_features::queue_action(Text::ActionQueued, [] {
        const bool cancelled_pending_spawn = ped_spawn_work.active;
        if (cancelled_pending_spawn) release_ped_spawn_model();
        if (spawned_peds.empty())
            return cancelled_pending_spawn ? Text::PedSpawnCancelled : Text::PedSpawnNothingToDelete;
        remove_tracked_peds();
        return spawned_peds.empty() ? Text::PedSpawnCleanupDone : Text::PedSpawnCleanupUnconfirmed;
    });
}
std::optional<float> current_vehicle_speed_kmh() noexcept {
    const auto speed_mps = vehicle_speed_mps.load(std::memory_order_acquire);
    if (!std::isfinite(speed_mps) || speed_mps < 0.0f) return std::nullopt;
    return speed_mps * 3.6f;
}
std::optional<VehicleEngineCondition> current_vehicle_engine_condition() noexcept {
    const auto current = vehicle_engine_current.load(std::memory_order_acquire);
    const auto maximum = vehicle_engine_maximum.load(std::memory_order_acquire);
    if (!std::isfinite(current) || !std::isfinite(maximum) || maximum <= 0.0f || current < 0.0f)
        return std::nullopt;
    return VehicleEngineCondition{current, maximum};
}
void set_menu_window(void* window) noexcept { menu_window.store(static_cast<HWND>(window)); }
void tick() {
    if (stopping) return;
    ped_spawn_tick();
    teleport_tick();
    const auto menu = menu_window.load(std::memory_order_acquire);
    const bool menu_visible = menu && IsWindowVisible(menu);
    Ped ped{};
    Entity vehicle{};
    if (menu_visible) {
        ped = invoke<Ped>(player, 0);
        vehicle = ped.IsValid() ? invoke<Entity>(current_vehicle, ped, false) : Entity{};
    }
    vehicle_speed_tick(vehicle);

    bool needed = false;
    for (std::size_t i = 0; i < count; ++i) needed |= desired[i].load() || applied[i].active;
    needed |= nitro.phase != Nitro::Phase::Idle;
    needed |= tracker_is_pending.load(std::memory_order_acquire);
    spawn_tracker_tick();
    if (!needed) return;
    if (!ped.IsValid()) ped = invoke<Ped>(player, 0);
    if (ped.IsValid() && !vehicle.IsValid()) vehicle = invoke<Entity>(current_vehicle, ped, false);
    tracker_tick(ped, vehicle);
    auto_repair_tick(vehicle);
    nitro_tick(vehicle);
    infinite_breath_tick(ped);
    for (std::size_t i = 0; i < count; ++i) {
        const auto feature = static_cast<Toggle>(i);
        if (feature == Toggle::Nitro || feature == Toggle::InfiniteBreath) continue;
        const auto target = (feature == Toggle::BulletproofTyres || feature == Toggle::VehicleInvincible ||
            feature == Toggle::VehicleInvisible) ? vehicle : ped;
        auto& state = applied[i];
        if (!desired[i].load() || !(state.entity == target)) restore_one(feature);
        if (!desired[i].load() || !target.IsValid() || !invoke<bool>(exists, target)) continue;
        if (!state.active && !capture(feature, target, state)) continue;
        if (feature != Toggle::Nitro && feature != Toggle::InfiniteBreath) {
            const auto now = GetTickCount64();
            if (state.last_apply && now - state.last_apply < 750) continue;
            state.last_apply = now;
        }
        switch (feature) {
        case Toggle::NoRagdoll: invoke<void>(ragdoll, target, false); break;
        case Toggle::Invisible: invoke<void>(set_entity_visible, target, false); break;
        case Toggle::VehicleInvisible: invoke<void>(set_entity_visible, target, false); break;
        case Toggle::EntityGravity: invoke<void>(set_entity_has_gravity, target, false); break;
        case Toggle::AutoHeal: {
            const auto current = invoke<std::int32_t>(get_entity_health, target);
            const auto maximum = invoke<std::int32_t>(get_entity_max_health, target, false);
            if (maximum > 0 && current < maximum)
                invoke<void>(set_entity_health, target, maximum, native_invoker::Entity{}, false, false);
            break;
        }
        case Toggle::NoDamage: invoke<void>(set_entity_can_be_damaged, target, false); break;
        case Toggle::FreezePosition: invoke<void>(freeze, target, true); break;
        // keepPhysics must be true: for a character, false makes the collision worker (0x020833E0)
        // remove its physics (vfunc +0x2A8) whenever it is active, and doing that every few frames
        // crashed game worker threads (issue #9: game+0xC473E5, game+0x2125477).
        case Toggle::NoCollision: invoke<void>(collision, target, false, true, false); break;
        case Toggle::OnlyPlayerDamage: invoke<void>(only_player_damage, target, true); break;
        case Toggle::BulletproofTyres: invoke<void>(tyres, target, false); break;
        case Toggle::VehicleInvincible: {
            const auto now = GetTickCount64();
            if (!vehicle_invincibility_last_apply || now - vehicle_invincibility_last_apply >= 750) {
                invoke<void>(set_entity_invincible, target, true);
                invoke<void>(set_vehicle_strong, target, true);
                invoke<void>(set_vehicle_tyres_can_burst, target, false);
                invoke<void>(set_vehicle_can_be_visibly_damaged, target, false);
                vehicle_invincibility_last_apply = now;
            }
            break;
        }
        case Toggle::AutoRepair: break;
        default: break;
        }
    }
}
void restore() {
    spawn_tracker = {};
    if (ped_spawn_work.active) release_ped_spawn_model();
    if (!spawned_peds.empty() && handlers({exists, delete_entity})) remove_tracked_peds();
    restore_nitro(); // Requests are game-owned; they can finish after this DLL unloads.
    if (teleport_active.load()) {
        let_go(true);
        finish_teleport(Text::TeleportCancelled);
    }
    for (std::size_t i = 0; i < count; ++i) {
        desired[i].store(false);
        restore_one(static_cast<Toggle>(i));
    }
    stopping = true;
}
bool teleport_available() noexcept {
    return handlers({player, exists, current_vehicle, coordinates, move, focus, clear_focus,
        collision_request, collision_ready, ground_query});
}
bool teleport_busy() noexcept { return teleport_active.load(); }
bool teleport_undo_available() noexcept { return has_teleport_undo.load(std::memory_order_acquire); }
bool undo_teleport(Ped ped, Entity entity) {
    if (!last_teleport.available || teleport_active.load() || !(ped == last_teleport.ped) ||
        !(entity == last_teleport.entity) || !invoke<bool>(exists, entity)) return false;
    const auto destination = last_teleport;
    auto result = Teleport{};
    result.ped = ped;
    result.entity = entity;
    result.target = destination.position;
    result.heading = destination.heading;
    result.ground = false;
    result.undo = true;
    result.started = GetTickCount64();
    result.focused = result.started;
    result.origin = invoke<Vector3>(coordinates, entity, true);
    result.origin_heading = invoke<float>(heading_get, entity);
    result.origin_valid = finite(result.origin) && std::isfinite(result.origin_heading);
    teleport = result;
    invoke<void>(focus, result.target, Vector3{});
    invoke<void>(collision_request, result.target);
    teleport_active.store(true);
    game_features::report_status(Text::TeleportLoading);
    return true;
}
Text begin_teleport(Ped ped, Entity entity, Vector3 position, float heading, bool ground, float approach) {
    if (teleport_active.load()) return Text::TeleportBusy;
    if (!teleport_available() || !ped.IsValid() || !entity.IsValid() || !finite(position) || !std::isfinite(heading))
        return Text::ActionFailed;
    teleport = {};
    teleport.ped = ped;
    teleport.entity = entity;
    teleport.target = position;
    teleport.heading = heading;
    teleport.ground = ground;
    teleport.hint_z = ground ? position.z : std::numeric_limits<float>::quiet_NaN();
    teleport.approach = ground && std::isfinite(approach) ? std::max(approach, 0.0f) : 0.0f;
    teleport.started = GetTickCount64();
    teleport.focused = teleport.started;
    teleport.origin = invoke<Vector3>(coordinates, entity, true);
    teleport.origin_heading = invoke<float>(heading_get, entity);
    teleport.origin_valid = finite(teleport.origin) && std::isfinite(teleport.origin_heading);
    invoke<void>(focus, position, Vector3{});
    invoke<void>(collision_request, position);
    teleport_active.store(true);
    return Text::TeleportLoading;
}
bool cancel_teleport() {
    if (!ready() || !teleport_active.load()) return false;
    return queue([] {
        if (!teleport_active.load()) return;
        if (teleport.hold == Teleport::Hold::Target)
            go_home(teleport.entity, Text::TeleportCancelled, GetTickCount64());
        else if (teleport.hold == Teleport::Hold::None) finish_teleport(Text::TeleportCancelled);
    });
}
std::uint32_t teleport_finish_count() noexcept { return teleport_finished; }
Text last_teleport_result() noexcept { return teleport_last_result; }
} // namespace trainer_features
