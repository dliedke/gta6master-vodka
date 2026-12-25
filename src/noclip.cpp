#include "noclip.hpp"

#include "game_features.hpp"
#include "key_state.hpp"
#include "logger.hpp"
#include "native_invoker.hpp"
#include "noclip_keys.hpp"
#include "pad_filter.hpp"
#include "script_hook.hpp"
#include "trainer_features.hpp"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include <mutex>
#include <string>

// Ported from Kerosene's src/noclip.cpp (grab, fly, letGo, endLanding; MIT, see
// LICENSE-Kerosene.txt). The movement, its keys and the calls that place the entity are Kerosene's,
// proven in the game; do not reorder them.
namespace noclip {
namespace {

using native_invoker::Entity;
using native_invoker::Ped;
using native_invoker::invoke;
using trainer_features::Toggle;

constexpr std::uint64_t kPlayerPedId = 0x6471F11FF69D8A77;  // every script asks this each frame
constexpr std::uint64_t kGetPlayerPed = 0x2DFE46C8D8A0DAA1;
constexpr std::uint64_t kGetVehiclePedIsIn = 0xE5D157829F6B52FE;
constexpr std::uint64_t kDoesEntityExist = 0xD1F0E9882BD42914;
constexpr std::uint64_t kIsPedDeadOrDying = 0x7736AFC7CCE82124;
constexpr std::uint64_t kIsEntityInAir = 0xB68DFF497791C813;
constexpr std::uint64_t kGetEntityCoords = 0x6C660BB25792A0F9;
constexpr std::uint64_t kSetEntityCoords = 0xF9F5FD94F97BC258;
constexpr std::uint64_t kSetEntityHeading = 0xBA3B9AE430D463F9;  // radians
constexpr std::uint64_t kSetEntityVelocity = 0x91692E90E3664484;
constexpr std::uint64_t kFreezeEntityPosition = 0x294E68AB82610485;
constexpr std::uint64_t kIsEntityFrozen = 0xA848BFF0F7C2B682;  // only for the log
constexpr std::uint64_t kSetEntityCollision = 0xF6BAC47309907DF6;
constexpr std::uint64_t kSetEntityInvincible = 0x3BD903475A3C78C9;
constexpr std::uint64_t kSetEntityAlpha = 0xE2618458F20896D4;
constexpr std::uint64_t kResetEntityAlpha = 0xB88626548BB4610B;
constexpr std::uint64_t kGetPedWeaponEntity = 0x650F4A03C4C6F56C;  // ped, attach point; only reads
constexpr std::uint64_t kGetGameplayCamRot = 0xA7D6A859FDAD2D4A;  // radians in this build
constexpr std::uint64_t kGetGroundZAndNormal = 0x9CE61954D5D63565;

struct alignas(16) Vec {
    float x{}, y{}, z{}, w{};
};
static_assert(sizeof(Vec) == 16);

// The attach points the game's worker (RVA 0x213CE40, mask 0x60F) accepts: weapons in the hands and
// the ones worn on the body. They are entities of their own, with their own alpha.
constexpr std::array<std::int32_t, 6> kWeaponPoints{0, 1, 2, 3, 9, 10};

constexpr float kBaseSpeed = 10.0f;            // m/s
constexpr ULONGLONG kKeepUpMs = 500;           // game scripts can reset the alpha and the protection
constexpr ULONGLONG kLandingMs = 60000;         // at most; a fall from 600 m takes 11 s
constexpr ULONGLONG kFallStartsMs = 500;        // until then the game may not call it a fall yet
constexpr ULONGLONG kScriptSilentMs = 2000;    // no script came by for this long

std::atomic<bool> g_enabled{};
std::atomic<bool> g_active{};      // an entity is held, or still protected until it lands
std::atomic<bool> g_unloading{};
std::atomic<bool> g_menu_open{};
std::atomic<float> g_speed{10.0f};
std::atomic<int> g_transparency{60};
std::atomic<bool> g_refresh_alpha{};
std::atomic<bool> g_ctrl_for_hotkey{};

// The rest is guarded by g_lock: the callback runs on the thread of the script it is in, while the
// trainer's tick and cleanup run on the thread of UpdateAll.
std::mutex g_lock;
struct Flight {
    bool on{};
    Entity entity{};      // what flies: the vehicle the player is in, or the character
    Ped ped{};            // the character, when `entity` is a vehicle (made see-through too)
    Vec wanted{}, last{}; // where it should be / where the game said it was after the last move
    std::array<Entity, kWeaponPoints.size()> weapons{};  // made see-through with the character
    ULONGLONG next_keep_up{};
};
Flight g_flight;
// After switching off: what flew last can't be hurt until it lands.
struct Landing {
    Entity entity{};
    Ped ped{};
    ULONGLONG from{}, until{};
};
Landing g_landing;
bool g_logged_move{};
LARGE_INTEGER g_last_frame{};
VerticalKeys g_keys;
bool g_started{};  // the first frame after switching on is done
std::atomic<ULONGLONG> g_last_script_tick{};
// Only the trainer's tick.
ULONGLONG g_waiting_since{};
ULONGLONG g_next_install{};
bool g_logged_hook{};
bool g_logged_silence{};

bool handlers(std::initializer_list<std::uint64_t> hashes) noexcept {
    for (const auto hash : hashes)
        if (!native_invoker::find_handler(hash)) return false;
    return true;
}

bool exists(const Entity& entity) noexcept {
    return entity.IsValid() && invoke<bool>(kDoesEntityExist, entity);
}

bool finite(const Vec& v) noexcept { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
Vec coords(const Entity& entity) noexcept { return invoke<Vec>(kGetEntityCoords, entity, false); }
void place(const Entity& entity, const Vec& at) noexcept {
    invoke<void>(kSetEntityCoords, entity, at, false, false, false, false, -1.0f);
}

// The game keeps these three per script, and noclip is not always in the same one: after a pause, for
// example, another script takes over. Asked for in one script and given back in another, the
// character stayed frozen in the air, without collision. Outside the scripts there is one request,
// the one the trainer's own switches (Freeze position, No collision, God mode) use too.
void freeze(const Entity& entity, bool on) noexcept {
    const native_invoker::OutsideScripts scope;
    invoke<void>(kFreezeEntityPosition, entity, on);
}
void collide(const Entity& entity, bool on, bool keep_physics) noexcept {
    const native_invoker::OutsideScripts scope;
    invoke<void>(kSetEntityCollision, entity, on, keep_physics, false);
}
void protect(const Entity& entity, bool on) noexcept {
    const native_invoker::OutsideScripts scope;
    invoke<void>(kSetEntityInvincible, entity, on);
}

bool surface_below(Vec from, float* z) noexcept {
    alignas(16) float found[4]{};
    alignas(16) float normal[4]{};
    if (!invoke<bool>(kGetGroundZAndNormal, from, reinterpret_cast<std::uint64_t>(found),
            reinterpret_cast<std::uint64_t>(normal))) return false;
    *z = found[0];
    return std::isfinite(*z);
}

void see_through(const Entity& entity, bool player) noexcept {
    if (!exists(entity)) return;
    const int percent = g_transparency.load(std::memory_order_acquire);
    const int own = player ? game_features::player_opacity() : 255;
    const int alpha = percent <= 0 ? own :
        std::min(own, static_cast<int>(255.0f * (1.0f - static_cast<float>(percent) / 100.0f) + 0.5f));
    if (alpha >= 255) invoke<void>(kResetEntityAlpha, entity);
    else invoke<void>(kSetEntityAlpha, entity, alpha, false);
}

void solid(const Entity& entity, bool player) noexcept {
    const int own = player ? game_features::player_opacity() : 255;
    if (own >= 255) invoke<void>(kResetEntityAlpha, entity);
    else invoke<void>(kSetEntityAlpha, entity, own, false);
}

// The character's weapons follow its transparency: at once when one appears, all of them again when
// `all` is set. One the character no longer has (dropped, swapped) goes back to normal.
void see_through_weapons(const Entity& character, bool all) noexcept {
    if (!native_invoker::find_handler(kGetPedWeaponEntity)) return;
    std::array<Entity, kWeaponPoints.size()> now{};
    for (std::size_t i = 0; i < now.size(); ++i)
        now[i] = invoke<Entity>(kGetPedWeaponEntity, character, kWeaponPoints[i]);
    const auto has = [](const auto& list, const Entity& weapon) {
        return std::any_of(list.begin(), list.end(), [&](const Entity& other) { return other == weapon; });
    };
    for (const auto& weapon : g_flight.weapons)
        if (weapon.IsValid() && !has(now, weapon) && exists(weapon)) solid(weapon, false);
    for (const auto& weapon : now)
        if (weapon.IsValid() && (all || !has(g_flight.weapons, weapon))) see_through(weapon, false);
    g_flight.weapons = now;
}

// Collision that comes back below the map drops the entity forever, so one that has no surface
// under it is put on top of the ground. The probe starts at the entity, so a character inside a
// building keeps its floor. When the trainer unloads, nothing is left to protect a fall: then it
// is put down on whatever is below it.
void find_footing(const Entity& entity, bool put_down) noexcept {
    const auto at = coords(entity);
    if (!finite(at)) return;
    float z{};
    if (surface_below(Vec{at.x, at.y, at.z + 1.0f, 0.0f}, &z)) {
        if (put_down && at.z - z > 3.0f) place(entity, Vec{at.x, at.y, z + 0.2f, 0.0f});
        return;
    }
    if (!surface_below(Vec{at.x, at.y, 1000.0f, 0.0f}, &z) || z <= at.z) return;
    place(entity, Vec{at.x, at.y, z + 0.2f, 0.0f});
    char line[160];
    std::snprintf(line, sizeof(line), "Noclip: off below the ground at (%.1f, %.1f, %.1f); placed on it at z=%.1f.",
        at.x, at.y, at.z, z);
    gta6master_log::write(line);
}

// Undo everything noclip did to one entity, except what the trainer's other options want kept.
void release(const Entity& entity, bool player) noexcept {
    if (!exists(entity)) return;
    solid(entity, player);
    if (player && trainer_features::enabled(Toggle::NoCollision))
        collide(entity, false, true);
    else collide(entity, true, true);
    if (!player || !trainer_features::enabled(Toggle::FreezePosition))
        freeze(entity, false);
    invoke<void>(kSetEntityVelocity, entity, Vec{});
}

void grab(const Entity& entity, const Ped& ped_inside) noexcept {
    g_flight.on = true;
    g_flight.entity = entity;
    g_flight.ped = ped_inside;
    g_flight.wanted = g_flight.last = coords(entity);
    collide(entity, false, false);
    freeze(entity, true);
    protect(entity, true);
    see_through(entity, !ped_inside.IsValid());
    if (ped_inside.IsValid()) {
        protect(ped_inside, true);
        see_through(ped_inside, true);
    }
    see_through_weapons(ped_inside.IsValid() ? ped_inside : entity, true);
    g_flight.next_keep_up = GetTickCount64() + kKeepUpMs;
}

bool flying(const Entity& entity) noexcept {
    return g_flight.on && (entity == g_flight.entity || entity == g_flight.ped);
}

// Back to normal damage, except where the trainer's own options want it kept.
void end_landing() noexcept {
    if (!g_landing.until) return;
    const bool vehicle = g_landing.ped.IsValid();
    const bool god = game_features::invincibility_enabled();
    const bool keep = vehicle ? trainer_features::enabled(Toggle::VehicleInvincible) : god;
    if (!keep && !flying(g_landing.entity) && exists(g_landing.entity))
        protect(g_landing.entity, false);
    if (vehicle && !god && !flying(g_landing.ped) && exists(g_landing.ped))
        protect(g_landing.ped, false);
    g_landing = {};
}

// Let go of the current entity; it can't be hurt until it lands.
void let_go() noexcept {
    const auto entity = g_flight.entity;
    const auto ped = g_flight.ped;
    release(entity, !ped.IsValid());
    if (ped.IsValid() && exists(ped)) solid(ped, true);
    for (const auto& weapon : g_flight.weapons)
        if (exists(weapon)) solid(weapon, false);
    g_flight = {};
    end_landing();  // an earlier one that is still pending
    const auto now = GetTickCount64();
    g_landing = {entity, ped, now + kFallStartsMs, now + kLandingMs};
}

void stop(bool put_down) noexcept {
    if (!g_flight.on) return;
    if (exists(g_flight.entity)) find_footing(g_flight.entity, put_down);
    let_go();
    g_started = false;
    pad_filter::hold_movement(false);
}

// Switched off with a hotkey that has Ctrl in it: back up to where that Ctrl found it.
void undo_hotkey_descent() noexcept {
    const float descent = g_keys.hotkey_descent();
    if (!g_ctrl_for_hotkey.exchange(false, std::memory_order_acq_rel) || !g_flight.on || descent < 0.1f ||
        !exists(g_flight.entity)) return;
    const auto at = coords(g_flight.entity);
    if (!finite(at)) return;
    place(g_flight.entity, Vec{at.x, at.y, at.z + descent, 0.0f});
    char line[128];
    std::snprintf(line, sizeof(line), "Noclip: the hotkey's Ctrl took it down %.1f m from z=%.1f; undone.",
        descent, at.z + descent);
    gta6master_log::write(line);
}

struct Input {
    float forward{}, side{}, up{};
    float keys_up{};  // the part of `up` that comes from the keyboard
    float factor{1.0f};
};

VerticalKeys::Down vertical_keys() noexcept {
    return {key_down(VK_SPACE), key_down('E'), key_down(VK_CONTROL), key_down('Q')};
}

Input read_input() noexcept {
    Input input;
    const float vertical = g_keys.read(vertical_keys());
    DWORD process{};
    GetWindowThreadProcessId(GetForegroundWindow(), &process);
    if (process != GetCurrentProcessId() || g_menu_open.load(std::memory_order_acquire) ||
        trainer_features::teleport_busy()) return input;
    const auto key = [](int vk) { return key_down(vk) ? 1.0f : 0.0f; };
    input.forward = key('W') - key('S');
    input.side = key('D') - key('A');
    input.up = input.keys_up = vertical;
    bool fast = key_down(VK_SHIFT);
    // The runner turns the keyboard into a pad too (WASD the left stick, Shift A), so this adds
    // the same direction again; the clamp takes care of it. Its mouse buttons become the triggers.
    XINPUT_GAMEPAD pad{};
    if (pad_filter::latest(pad)) {
        const auto stick = [](SHORT value) {
            const float axis = static_cast<float>(value) / 32767.0f;
            return std::fabs(axis) < 0.18f ? 0.0f : axis;
        };
        input.forward += stick(pad.sThumbLY);
        input.side += stick(pad.sThumbLX);
        if (!key_down(VK_LBUTTON) && !key_down(VK_RBUTTON))
            input.up += (static_cast<float>(pad.bRightTrigger) - static_cast<float>(pad.bLeftTrigger)) / 255.0f;
        // The keyboard's Space presses a pad button too, and it only means up.
        fast = fast || ((pad.wButtons & XINPUT_GAMEPAD_A) != 0 && !key_down(VK_SPACE));
    }
    input.forward = std::clamp(input.forward, -1.0f, 1.0f);
    input.side = std::clamp(input.side, -1.0f, 1.0f);
    input.up = std::clamp(input.up, -1.0f, 1.0f);
    input.factor = (fast ? 4.0f : 1.0f) * (key_down(VK_MENU) ? 0.25f : 1.0f);
    return input;
}

void fly(float dt) noexcept {
    auto& f = g_flight;
    const auto at = coords(f.entity);
    if (!finite(at)) return;
    // Something else moved it (a teleport, a script): carry on from there.
    if (std::hypot(at.x - f.last.x, at.y - f.last.y, at.z - f.last.z) > 3.0f) f.wanted = at;

    const auto rotation = invoke<Vec>(kGetGameplayCamRot, std::int32_t{2});
    if (!finite(rotation)) return;
    const float yaw = rotation.z, pitch = rotation.x;
    const auto input = read_input();
    const float step = kBaseSpeed * g_speed.load(std::memory_order_acquire) * input.factor * dt;
    // Forward follows where the camera looks (pitch included), strafing stays level.
    f.wanted.x += (-std::sin(yaw) * std::cos(pitch) * input.forward + std::cos(yaw) * input.side) * step;
    f.wanted.y += (std::cos(yaw) * std::cos(pitch) * input.forward + std::sin(yaw) * input.side) * step;
    f.wanted.z += (std::sin(pitch) * input.forward + input.up) * step;
    g_keys.moved(input.keys_up * step, dt);

    freeze(f.entity, true);
    collide(f.entity, false, false);
    place(f.entity, f.wanted);
    invoke<void>(kSetEntityHeading, f.entity, yaw);
    // Where the game says it is now, so a pivot offset isn't taken for a teleport.
    const auto now_at = coords(f.entity);
    f.last = finite(now_at) ? now_at : f.wanted;
    if (!g_logged_move && (input.forward != 0.0f || input.side != 0.0f || input.up != 0.0f)) {
        g_logged_move = true;
        char line[224];
        std::snprintf(line, sizeof(line),
            "Noclip: moving %s: wanted (%.1f, %.1f, %.1f), now at (%.1f, %.1f, %.1f), was (%.1f, %.1f, %.1f).",
            f.ped.IsValid() ? "in a vehicle" : "on foot", f.wanted.x, f.wanted.y, f.wanted.z,
            f.last.x, f.last.y, f.last.z, at.x, at.y, at.z);
        gta6master_log::write(line);
    }
    const auto now = GetTickCount64();
    const bool keep_up = now >= f.next_keep_up || g_refresh_alpha.exchange(false, std::memory_order_acq_rel);
    see_through_weapons(f.ped.IsValid() ? f.ped : f.entity, keep_up);
    if (keep_up) {
        f.next_keep_up = now + kKeepUpMs;
        see_through(f.entity, !f.ped.IsValid());
        protect(f.entity, true);
        if (f.ped.IsValid()) {
            see_through(f.ped, true);
            protect(f.ped, true);
        }
    }
}

void step() noexcept {
    LARGE_INTEGER now{}, frequency{};
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&frequency);
    float dt = g_last_frame.QuadPart ? std::clamp(static_cast<float>(now.QuadPart - g_last_frame.QuadPart) /
        static_cast<float>(frequency.QuadPart), 0.0f, 0.1f) : 0.0f;
    g_last_frame = now;

    const bool unloading = g_unloading.load(std::memory_order_acquire);
    const auto ticks = GetTickCount64();
    if (g_landing.until && (unloading || ticks >= g_landing.until || !exists(g_landing.entity) ||
            (ticks >= g_landing.from && !invoke<bool>(kIsEntityInAir, g_landing.entity)))) {
        gta6master_log::write("Noclip: landed after " +
            std::to_string(static_cast<double>(ticks + kFallStartsMs - g_landing.from) / 1000.0).substr(0, 4) +
            " s; damage is back to normal.");
        // It should not be: something else froze it, or this is the "stuck in the air" bug again.
        if (!unloading && native_invoker::find_handler(kIsEntityFrozen) && exists(g_landing.entity) &&
            !trainer_features::enabled(Toggle::FreezePosition) && !trainer_features::teleport_busy() &&
            invoke<bool>(kIsEntityFrozen, g_landing.entity))
            gta6master_log::write("Noclip: what flew is still frozen, by something other than noclip.");
        end_landing();
    }
    if (unloading || !g_enabled.load(std::memory_order_acquire)) {
        if (!unloading) undo_hotkey_descent();
        stop(unloading);
        if (unloading) end_landing();
        return;
    }
    // Scripts go on while the game is paused, but the pause menu needs the whole pad and nobody sees
    // the character move: wait. A key held in that menu must be let go before it flies.
    if (native_invoker::game_paused().value_or(false)) {
        pad_filter::hold_movement(false);
        g_started = false;
        return;
    }
    const auto me = invoke<Ped>(kGetPlayerPed, std::int32_t{0});
    if (!exists(me)) return;
    if (invoke<bool>(kIsPedDeadOrDying, me, true)) {
        g_enabled.store(false, std::memory_order_release);
        gta6master_log::write("Noclip: off, the character is down.");
        stop(false);
        return;
    }
    // Getting into or out of a vehicle, or switching character, moves noclip over.
    const auto vehicle = invoke<Entity>(kGetVehiclePedIsIn, me, false);
    const bool driving = exists(vehicle);
    const auto& want = driving ? vehicle : me;
    if (g_flight.on && (!(want == g_flight.entity) || !exists(g_flight.entity))) let_go();
    if (!g_flight.on) grab(want, driving ? me : Ped{});
    if (!g_started) {
        g_started = true;
        g_ctrl_for_hotkey.store(false, std::memory_order_release);
        g_keys.start(vertical_keys());
        dt = 0.0f;  // the time since the last frame is the time noclip was off
    }
    pad_filter::hold_movement(true);  // WASD and the left stick must not walk or drive
    fly(dt);
}

void update_active() noexcept {
    g_active.store(g_flight.on || g_landing.until != 0, std::memory_order_release);
}

// Runs inside a game script, once a frame.
void script_tick() noexcept {
    g_last_script_tick.store(GetTickCount64(), std::memory_order_release);
    if (!g_enabled.load(std::memory_order_acquire) && !g_active.load(std::memory_order_acquire)) return;
    const std::unique_lock lock(g_lock, std::try_to_lock);
    if (!lock) return;
    step();
    update_active();
}

} // namespace

bool available() noexcept {
    return native_invoker::ready() && handlers({kPlayerPedId, kGetPlayerPed, kGetVehiclePedIsIn, kDoesEntityExist,
        kIsPedDeadOrDying, kIsEntityInAir, kGetEntityCoords, kSetEntityCoords, kSetEntityHeading, kSetEntityVelocity,
        kFreezeEntityPosition, kSetEntityCollision, kSetEntityInvincible, kSetEntityAlpha, kResetEntityAlpha,
        kGetGameplayCamRot, kGetGroundZAndNormal});
}

bool enabled() noexcept { return g_enabled.load(std::memory_order_acquire); }

bool set_enabled(bool enabled) noexcept {
    if (enabled && (!available() || g_unloading.load(std::memory_order_acquire))) return false;
    if (g_enabled.exchange(enabled, std::memory_order_acq_rel) != enabled)
        gta6master_log::write(enabled ? "Noclip enabled." : "Noclip disabled.");
    return true;
}

float speed() noexcept { return g_speed.load(std::memory_order_acquire); }

void set_speed(float factor) noexcept {
    if (std::isfinite(factor)) g_speed.store(std::clamp(factor, 0.1f, 10.0f), std::memory_order_release);
}

int transparency() noexcept { return g_transparency.load(std::memory_order_acquire); }

void set_transparency(int percent) noexcept {
    g_transparency.store(std::clamp(percent, 0, 100), std::memory_order_release);
    g_refresh_alpha.store(true, std::memory_order_release);
}

void ctrl_was_for_hotkey() noexcept { g_ctrl_for_hotkey.store(true, std::memory_order_release); }

void set_menu_open(bool open) noexcept { g_menu_open.store(open, std::memory_order_release); }

void tick() noexcept {
    const bool wanted = g_enabled.load(std::memory_order_acquire);
    if (g_unloading.load(std::memory_order_acquire) || (!wanted && !g_active.load(std::memory_order_acquire))) {
        g_waiting_since = 0;
        return;
    }
    const auto now = GetTickCount64();
    if (!g_waiting_since) {
        g_waiting_since = now;
        g_next_install = 0;
        g_logged_silence = false;
    }
    if (now - std::max(g_last_script_tick.load(std::memory_order_acquire), g_waiting_since) < kScriptSilentMs && script_hook::installed()) return;
    // Not in place yet, or no script has come by: another mod may have taken the hook out.
    if (now >= g_next_install) {
        g_next_install = now + 1000;
        if (!script_hook::install(reinterpret_cast<void*>(native_invoker::find_handler(kPlayerPedId)), &script_tick,
                &native_invoker::executing_script)) {
            gta6master_log::write("Noclip: the script hook could not be installed (unexpected code); switched off.");
            g_enabled.store(false, std::memory_order_release);
            game_features::report_status(i18n::Text::NoclipFailed);
        } else if (!g_logged_hook) {
            g_logged_hook = true;
            gta6master_log::write("Noclip: script hook installed.");
        }
    }
    if (now - std::max(g_last_script_tick.load(std::memory_order_acquire), g_waiting_since) < kScriptSilentMs) return;
    if (!g_logged_silence) {  // normal while the game is paused or loading
        g_logged_silence = true;
        gta6master_log::write("Noclip: waiting for a game script (" + std::to_string(script_hook::calls()) +
            " calls of the hooked Native so far, " + std::to_string(script_hook::script_calls()) + " by a script).");
    }
    if (!g_enabled.load(std::memory_order_acquire)) {  // switched off, and no script comes to let go
        const std::lock_guard lock(g_lock);
        stop(false);
        end_landing();
        update_active();
    }
}

void stop_and_wait() noexcept {
    g_unloading.store(true, std::memory_order_release);
    g_enabled.store(false, std::memory_order_release);
    const auto deadline = GetTickCount64() + 1000;
    while (g_active.load(std::memory_order_acquire) && GetTickCount64() < deadline) Sleep(10);
}

void shutdown() noexcept {
    if (!g_active.load(std::memory_order_acquire) || !native_invoker::find_handler(kDoesEntityExist)) return;
    gta6master_log::write("Noclip: no game script came by before unloading; letting go from the cleanup.");
    const std::lock_guard lock(g_lock);
    stop(true);
    end_landing();
    update_active();
}

} // namespace noclip
