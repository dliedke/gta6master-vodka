#include "super_jump.hpp"

#include "game_features.hpp"
#include "logger.hpp"
#include "native_invoker.hpp"
#include "noclip.hpp"
#include "trainer_features.hpp"

#include <Windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <initializer_list>

// Ported from Kerosene's src/player.cpp (superJump, jumpStart, jumpProtect, landingBlast; MIT, see
// LICENSE-Kerosene.txt). Kerosene's tuning was measured in game and is kept as it is: the take-off
// speed for the height, a push in the air that holds the flight Kerosene computes (P and I terms,
// capped), a safe landing speed, and a second of protection after the touchdown.
namespace super_jump {
namespace {

using native_invoker::Entity;
using native_invoker::Ped;
using native_invoker::invoke;

constexpr std::uint64_t kGetPlayerPed = 0x2DFE46C8D8A0DAA1;
constexpr std::uint64_t kDoesEntityExist = 0xD1F0E9882BD42914;
constexpr std::uint64_t kGetEntityCoords = 0x6C660BB25792A0F9;
constexpr std::uint64_t kGetEntitySpeedVector = 0x95BE623A0D24F67E;
constexpr std::uint64_t kSetEntityVelocity = 0x91692E90E3664484;
constexpr std::uint64_t kApplyForceToEntity = 0xCCC0F63B0EA170A2;
constexpr std::uint64_t kIsPedJumping = 0xFF5F4068312543A6;
constexpr std::uint64_t kIsPedOnFoot = 0x4C80A64DFE011982;
constexpr std::uint64_t kIsPedSwimming = 0xED6A4B3D621CD89C;
constexpr std::uint64_t kIsPedClimbing = 0xB74019DCAC1734B0;
constexpr std::uint64_t kIsPedRagdoll = 0xA7E3A4AAB81B1688;
constexpr std::uint64_t kIsEntityInAir = 0xB68DFF497791C813;
constexpr std::uint64_t kIsPedFalling = 0x0E3B205C046D5EFD;
constexpr std::uint64_t kIsPedDeadOrDying = 0x7736AFC7CCE82124;
constexpr std::uint64_t kClearPedTasksImmediately = 0x834CDF67555CB075;  // Kerosene's (ped, bool, bool)
constexpr std::uint64_t kSetEntityInvincible = 0x3BD903475A3C78C9;
constexpr std::uint64_t kSetEntityCanBeDamaged = 0x46F179E0F2F92ADD;
constexpr std::uint64_t kSetPedCanRagdoll = 0xA95AB1D54ED7C88F;
constexpr std::uint64_t kSetPedCanRagdollFromPlayerImpact = 0x16F545DA2066C11A;
constexpr std::uint64_t kSetRagdollBlockingFlags = 0x988D727BD996A138;
constexpr std::uint64_t kClearRagdollBlockingFlags = 0x302FF5B42792EFE0;
constexpr std::uint64_t kAddExplosion = 0x6256DACF8290A709;
constexpr std::uint64_t kGetGroundZAndNormal = 0x9CE61954D5D63565;

struct alignas(16) Vec {
    float x{}, y{}, z{}, w{};
};
static_assert(sizeof(Vec) == 16);

constexpr float kGravity = 9.81f;
constexpr float kLiftTime = 0.12f;
constexpr float kSafeFall = 15.0f, kLandSpeed = 12.0f;  // m/s
// The in-air push: per m/s missing (P), per m/s x s (I), its cap.
constexpr float kPushP = 0.8f, kPushI = 2.0f, kPushMax = 20.0f;
constexpr float kPushIGround = 4.0f;  // along the ground
constexpr float kFeet = 1.0f;         // the ped's origin over the soles
// Kerosene's No Ragdoll blocking flags: every reason but bit 12.
constexpr std::int32_t kRagdollBlock = 0x3FFFF & ~(1 << 12);

std::atomic<bool> g_enabled{};
std::atomic<bool> g_explosive_landing{};
std::atomic<float> g_height{5.0f};

struct Jump {
    Ped ped{};
    bool active = false, lifted = false;
    float in_air = 0.0f, landed = 0.0f;
    float hx = 0.0f, hy = 0.0f;  // the speed along the ground to keep in the flight
    bool carry = false;
    int blocked = 0;             // frames in a row that covered much less than asked
    Vec last{};                  // where the last frame was
    float top_z = 0.0f;          // the highest point of the jump
    float up = 0.0f, flight = 0.0f;
    float ix = 0.0f, iy = 0.0f, iz = 0.0f;
    Vec prev_v{};
    bool have_prev = false;
    bool touched = false;        // back on the ground once: only the landing's protection from then on
    bool ready_again = false;    // on the ground and no longer jumping: the next jump is a new super jump
    bool blasted = false;        // this landing's explosion went off
};
Jump g_jump;
bool g_was_enabled{};
LARGE_INTEGER g_last_frame{};

bool handlers(std::initializer_list<std::uint64_t> hashes) noexcept {
    for (const auto hash : hashes)
        if (!native_invoker::find_handler(hash)) return false;
    return true;
}

bool exists(const Entity& entity) noexcept {
    return entity.IsValid() && invoke<bool>(kDoesEntityExist, entity);
}

Vec coords(const Ped& ped) noexcept { return invoke<Vec>(kGetEntityCoords, ped, false); }
Vec speed(const Ped& ped) noexcept { return invoke<Vec>(kGetEntitySpeedVector, ped, false); }
void set_velocity(const Ped& ped, float x, float y, float z) noexcept {
    invoke<void>(kSetEntityVelocity, ped, Vec{x, y, z, 0.0f});
}

bool ground_z(float x, float y, float* z) noexcept {
    alignas(16) float found[4]{};
    alignas(16) float normal[4]{};
    if (!invoke<bool>(kGetGroundZAndNormal, Vec{x, y, 1000.0f, 0.0f},
            reinterpret_cast<std::uint64_t>(found), reinterpret_cast<std::uint64_t>(normal)))
        return false;
    *z = found[0];
    return std::isfinite(*z);
}

// Kerosene's holdUp: the landing mustn't knock the character down.
void hold_up(const Ped& ped) noexcept {
    invoke<void>(kSetPedCanRagdoll, ped, false);
    invoke<void>(kSetPedCanRagdollFromPlayerImpact, ped, false);
    invoke<void>(kSetRagdollBlockingFlags, ped, kRagdollBlock);
}

// What the jump set, undone, except where the trainer's own options want it kept.
void let_go(const Ped& ped) noexcept {
    using trainer_features::Toggle;
    invoke<void>(kClearRagdollBlockingFlags, ped, static_cast<std::uint32_t>(kRagdollBlock));
    invoke<void>(kSetPedCanRagdollFromPlayerImpact, ped, true);
    if (!trainer_features::enabled(Toggle::NoRagdoll)) invoke<void>(kSetPedCanRagdoll, ped, true);
}

void protect(const Ped& ped, bool on) noexcept {
    if (on) {
        invoke<void>(kSetEntityInvincible, ped, true);
        invoke<void>(kSetEntityCanBeDamaged, ped, false);
        hold_up(ped);
        return;
    }
    if (!game_features::invincibility_enabled()) {
        invoke<void>(kSetEntityInvincible, ped, false);
        if (!trainer_features::enabled(trainer_features::Toggle::NoDamage))
            invoke<void>(kSetEntityCanBeDamaged, ped, true);
    }
    let_go(ped);
}

void jump_end() noexcept {
    if (g_jump.active && exists(g_jump.ped)) protect(g_jump.ped, false);
    g_jump.active = g_jump.lifted = false;
}

// Something else has the character mid-jump: noclip, a teleport, Freeze position, a vehicle, or it's down.
bool taken_over(const Ped& ped) noexcept {
    return trainer_features::enabled(trainer_features::Toggle::FreezePosition) ||
        trainer_features::teleport_busy() || noclip::enabled() || !invoke<bool>(kIsPedOnFoot, ped) ||
        invoke<bool>(kIsPedDeadOrDying, ped, true);
}

void jump_start(Jump& j, const Ped& ped) noexcept {
    j.active = true;
    j.lifted = false;
    j.in_air = j.landed = 0.0f;
    j.hx = j.hy = 0.0f;
    j.carry = false;
    j.blocked = 0;
    j.touched = j.ready_again = j.blasted = false;
    j.last = coords(ped);
    j.top_z = j.last.z;
    protect(ped, true);
}

// Kerosene's Explosive Landing: a blast at the feet, bigger with the height; from 8 m a ring of
// smaller, silent ones around it. The character is still protected then.
void landing_blast(const Vec& at, float height) noexcept {
    const float h = std::clamp(height, 2.0f, 50.0f), feet = at.z - kFeet;
    const float scale = 0.5f + h / 10.0f, shake = std::min(3.0f, 0.5f + h / 20.0f);
    invoke<void>(kAddExplosion, Vec{at.x, at.y, feet, 0.0f}, std::int32_t{0}, scale, true, false, shake);
    const int ring = h >= 8.0f ? std::min(8, 3 + static_cast<int>(h / 10.0f)) : 0;
    const float r = 1.5f + h * 0.12f;
    for (int i = 0; i < ring; ++i) {
        const float a = 6.2831853f * static_cast<float>(i) / static_cast<float>(ring);
        const float x = at.x + r * std::cos(a), y = at.y + r * std::sin(a);
        float gz = 0.0f;
        const float z = ground_z(x, y, &gz) && gz > feet - 3.0f && gz < feet + 1.5f ? gz : feet;
        invoke<void>(kAddExplosion, Vec{x, y, z, 0.0f}, std::int32_t{0}, scale * 0.6f, false, false, 0.0f);
    }
    char message[128]{};
    sprintf_s(message, "Super jump: explosive landing, %d blast(s), size %.1f.", 1 + ring, scale);
    gta6trainer_log::write(message);
}

void step(const Ped& ped, float height, float dt) noexcept {
    Jump& j = g_jump;
    if (!(ped == j.ped)) {
        jump_end();
        j = Jump{};
        j.ped = ped;
    }
    if (!j.active) {  // one Native a frame until a jump starts
        if (!invoke<bool>(kIsPedJumping, ped) || !invoke<bool>(kIsPedOnFoot, ped) ||
            invoke<bool>(kIsPedSwimming, ped) || invoke<bool>(kIsPedClimbing, ped) ||
            invoke<bool>(kIsPedRagdoll, ped) ||
            trainer_features::enabled(trainer_features::Toggle::FreezePosition) ||
            trainer_features::teleport_busy() || noclip::enabled())
            return;
        jump_start(j, ped);
    }
    if (taken_over(ped)) {
        jump_end();
        return;
    }
    const bool air = invoke<bool>(kIsEntityInAir, ped) || invoke<bool>(kIsPedFalling, ped);
    hold_up(ped);
    if (!j.lifted) {
        if (!air) {
            if (!invoke<bool>(kIsPedJumping, ped)) jump_end();  // the jump never left the ground
            return;
        }
        j.in_air += dt;
        const Vec v = speed(ped);
        const float up = std::sqrt(2.0f * kGravity * std::max(1.0f, height));
        if (v.z < up) set_velocity(ped, v.x, v.y, up);
        if (std::hypot(v.x, v.y) > std::hypot(j.hx, j.hy)) {
            j.hx = v.x;
            j.hy = v.y;
        }
        if (j.in_air >= kLiftTime) {
            j.lifted = true;
            j.carry = std::hypot(j.hx, j.hy) > 0.5f;
            j.up = up;
            j.flight = 0.0f;
            j.ix = j.iy = j.iz = 0.0f;
            j.have_prev = false;
        }
        return;
    }
    const Vec at = coords(ped);
    if (air && !j.touched) {
        j.landed = 0.0f;
        j.top_z = std::max(j.top_z, at.z);
        Vec v = speed(ped);
        j.flight += dt;
        if (j.carry) {
            const float want = std::hypot(j.hx, j.hy) * dt, moved = std::hypot(at.x - j.last.x, at.y - j.last.y);
            j.blocked = (want > 0.02f && moved < want / 3.0f) ? j.blocked + 1 : 0;
            if (j.blocked >= 6) j.carry = false;  // against a wall: let it be
        }
        Vec m = v;
        if (j.have_prev) {
            m.x = 0.5f * (v.x + j.prev_v.x);
            m.y = 0.5f * (v.y + j.prev_v.y);
            m.z = 0.5f * (v.z + j.prev_v.z);
        }
        j.prev_v = v;
        j.have_prev = true;
        const float ex = j.carry ? j.hx - m.x : 0.0f, ey = j.carry ? j.hy - m.y : 0.0f;
        const float ez = v.z < -kSafeFall ? 0.0f : (j.up - kGravity * j.flight) - m.z;
        const auto clamp_push = [](float x) { return std::clamp(x, -kPushMax, kPushMax); };
        j.ix = j.carry ? clamp_push(j.ix + ex * dt) : 0.0f;
        j.iy = j.carry ? clamp_push(j.iy + ey * dt) : 0.0f;
        j.iz = clamp_push(j.iz + ez * dt);
        const float fx = clamp_push(kPushP * ex + kPushIGround * j.ix);
        const float fy = clamp_push(kPushP * ey + kPushIGround * j.iy);
        const float fz = clamp_push(kPushP * ez + kPushI * j.iz);
        invoke<void>(kApplyForceToEntity, ped, std::int32_t{1}, Vec{fx, fy, fz, 0.0f}, Vec{},
            std::int32_t{0}, false, true, true, false, true);
        if (v.z < -kSafeFall) {
            float gz = 0.0f;
            if (ground_z(at.x, at.y, &gz) && at.z - gz < std::max(4.0f, -v.z * 0.25f) && at.z > gz - 1.0f)
                set_velocity(ped, v.x, v.y, -kLandSpeed);
        }
        j.last = at;
        return;
    }
    j.last = at;
    if (air) return;  // a bounce after the touchdown: still protected, nothing pushed
    j.touched = true;
    // Jumping again within the landing's second is a new super jump, once the game has stopped
    // calling the old one a jump on the ground.
    if (!invoke<bool>(kIsPedJumping, ped)) j.ready_again = true;
    else if (j.ready_again) {
        jump_start(j, ped);
        return;
    }
    if (!j.blasted && j.landed == 0.0f && g_explosive_landing.load(std::memory_order_acquire) &&
        j.top_z - at.z >= 1.5f) {
        j.blasted = true;
        landing_blast(at, height);
    }
    if (j.landed == 0.0f && j.top_z - at.z >= 3.5f) {  // from high up: no high-fall flailing, no ragdoll
        invoke<void>(kClearPedTasksImmediately, ped, false, false);
        set_velocity(ped, 0.0f, 0.0f, 0.0f);
        j.top_z = at.z;
    }
    j.landed += dt;
    if (j.landed >= 1.0f) jump_end();  // a second on the ground: the landing is over
}

} // namespace

bool available() noexcept {
    return native_invoker::ready() &&
        handlers({kGetPlayerPed, kDoesEntityExist, kGetEntityCoords,
            kGetEntitySpeedVector, kSetEntityVelocity, kApplyForceToEntity, kIsPedJumping, kIsPedOnFoot,
            kIsPedSwimming, kIsPedClimbing, kIsPedRagdoll, kIsEntityInAir, kIsPedFalling, kIsPedDeadOrDying,
            kClearPedTasksImmediately, kSetEntityInvincible, kSetEntityCanBeDamaged, kSetPedCanRagdoll,
            kSetPedCanRagdollFromPlayerImpact, kSetRagdollBlockingFlags, kClearRagdollBlockingFlags,
            kGetGroundZAndNormal});
}

bool enabled() noexcept { return g_enabled.load(std::memory_order_acquire); }

bool set_enabled(bool enabled) noexcept {
    if (enabled && !available()) return false;
    if (g_enabled.exchange(enabled, std::memory_order_acq_rel) != enabled)
        gta6trainer_log::write(enabled ? "Super jump enabled." : "Super jump disabled.");
    return true;
}

bool explosive_landing() noexcept { return g_explosive_landing.load(std::memory_order_acquire); }

bool set_explosive_landing(bool enabled) noexcept {
    if (enabled && (!available() || !native_invoker::find_handler(kAddExplosion))) return false;
    if (g_explosive_landing.exchange(enabled, std::memory_order_acq_rel) != enabled)
        gta6trainer_log::write(enabled ? "Super jump explosive landing enabled." :
            "Super jump explosive landing disabled.");
    return true;
}

float height() noexcept { return g_height.load(std::memory_order_acquire); }

void set_height(float metres) noexcept {
    if (std::isfinite(metres)) g_height.store(std::clamp(metres, 2.0f, 50.0f), std::memory_order_release);
}

void tick() noexcept {
    LARGE_INTEGER now{}, frequency{};
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&frequency);
    float dt = g_last_frame.QuadPart && frequency.QuadPart ?
        static_cast<float>(now.QuadPart - g_last_frame.QuadPart) / static_cast<float>(frequency.QuadPart) : 0.0f;
    g_last_frame = now;
    dt = std::clamp(dt, 0.0f, 0.1f);

    const bool on = g_enabled.load(std::memory_order_acquire);
    if (!on) {
        if (g_was_enabled) {
            jump_end();
            g_jump = Jump{};
            g_was_enabled = false;
        }
        return;
    }
    if (!available()) return;
    g_was_enabled = true;
    const auto ped = invoke<Ped>(kGetPlayerPed, std::int32_t{0});
    if (!exists(ped)) {
        g_jump = Jump{};
        return;
    }
    step(ped, g_height.load(std::memory_order_acquire), dt);
}

void shutdown() noexcept {
    g_enabled.store(false, std::memory_order_release);
    g_explosive_landing.store(false, std::memory_order_release);
    if (native_invoker::find_handler(kDoesEntityExist)) jump_end();
    g_jump = Jump{};
    g_was_enabled = false;
}

} // namespace super_jump
