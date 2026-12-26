#include "snow.hpp"

#include "logger.hpp"
#include "native_invoker.hpp"
#include "snow_contacts.hpp"
#include "snow_rain.hpp"
#include "snow_render.hpp"

#include <Windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <string>
#include <utility>

namespace snow {
namespace {

constexpr std::uint64_t kGetPlayerPed = 0x2DFE46C8D8A0DAA1;
constexpr std::uint64_t kGetFinalRenderedCamCoord = 0x13D4BE90ACAD1FDA;
constexpr std::uint64_t kGetFinalRenderedCamRot = 0x7A22D9359FD97A42;
constexpr std::uint64_t kGetFinalRenderedCamFov = 0xE1AF7095FB508868;
constexpr std::uint64_t kGetFinalRenderedCamNearClip = 0x5C1AA3DF0CD60C71;
constexpr std::uint64_t kGetInteriorFromEntity = 0xA89B909E4BE89767;
constexpr std::uint64_t kGetRoomKeyFromEntity = 0x14AD5039F891B91F;
constexpr std::uint64_t kStartExpensiveShapeTest = 0x5CE1AA79C886F927;
constexpr std::uint64_t kGetShapeTestResult = 0xAEF704E212175383;

struct alignas(16) Vector3 {
    float x{}, y{}, z{}, w{};
};

std::atomic<bool> g_enabled{};
std::atomic<float> g_falling{0.8f}, g_ground{1.0f};
bool g_install_failed{};  // menu thread
// Script thread.
unsigned g_frame{};
std::int32_t g_roof_probe{};
unsigned g_roof_wait{};
bool g_roofed{};
bool g_inside{};
bool g_inside_seen{};
ULONGLONG g_inside_since{};
bool g_camera_logged{};
bool g_tracking{};

bool finite(const Vector3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

// Something above the camera within 25 m: a bridge, a porch, the roof of the car.
void probe_roof(const Vector3& camera, native_invoker::Ped ped) {
    if (g_roof_probe) {
        std::int32_t hit{};
        Vector3 position{}, normal{};
        native_invoker::Entity entity{};
        const auto state = native_invoker::invoke<std::int32_t>(kGetShapeTestResult, g_roof_probe,
            reinterpret_cast<std::uint64_t>(&hit), reinterpret_cast<std::uint64_t>(&position),
            reinterpret_cast<std::uint64_t>(&normal), reinterpret_cast<std::uint64_t>(&entity), false);
        if (state != 2 && ++g_roof_wait < 8) return;
        g_roof_probe = 0;
        if (state == 2) g_roofed = hit != 0;
        return;
    }
    if (g_frame % 10) return;
    g_roof_wait = 0;
    g_roof_probe = native_invoker::invoke<std::int32_t>(kStartExpensiveShapeTest,
        Vector3{camera.x, camera.y, camera.z + 0.1f, 0.0f}, Vector3{camera.x, camera.y, camera.z + 25.0f, 0.0f},
        std::int32_t{31}, ped, std::int32_t{0});
}

// The game's interior volumes reach over porches, terraces and gardens, so an interior only counts below
// a roof, and only once it has lasted: the answers flicker in doorways.
void check_inside(native_invoker::Ped ped) {
    const auto interior = native_invoker::invoke<std::int32_t>(kGetInteriorFromEntity, ped);
    const bool seen = interior != 0 && g_roofed;
    const auto now = GetTickCount64();
    if (seen != g_inside_seen) {
        g_inside_seen = seen;
        g_inside_since = now;
    }
    if (seen == g_inside || now - g_inside_since < 700) return;
    g_inside = seen;
    std::string line = seen ? "Snow: inside a building" : "Snow: outside again";
    line += " (interior " + std::to_string(interior);
    if (native_invoker::find_handler(kGetRoomKeyFromEntity))
        line += ", room " + std::to_string(native_invoker::invoke<std::uint32_t>(kGetRoomKeyFromEntity, ped));
    gta6master_log::write(line + (g_roofed ? ", roof above)." : ", open sky)."));
}

// The rain comes back with the last of the snow.
bool remove_hooks() noexcept {
    const auto refused = snow_rain::refused();
    if (snow_rain::installed()) {
        if (!snow_rain::remove()) {
            gta6master_log::write("The rain hook could not be removed.");
            return false;
        }
        gta6master_log::write("Snow: it may rain again (the weather looked for its rain " + std::to_string(refused) + " times).");
    }
    return snow_render::remove();
}

} // namespace

bool supported() noexcept { return !native_invoker::native_build(); }

bool available() noexcept {
    return native_invoker::ready() && supported() && native_invoker::find_handler(kGetFinalRenderedCamCoord) &&
        native_invoker::find_handler(kGetFinalRenderedCamRot) &&
        native_invoker::find_handler(kGetFinalRenderedCamFov) &&
        native_invoker::find_handler(kGetFinalRenderedCamNearClip) && GetModuleHandleW(L"d3d12.dll");
}

bool enabled() noexcept { return g_enabled.load(std::memory_order_acquire); }

bool set_enabled(bool value) noexcept {
    if (value && !available()) return false;
    if (g_enabled.exchange(value, std::memory_order_acq_rel) != value)
        gta6master_log::write(value ? "Snow on." : "Snow off.");
    return true;
}

void set_falling(float amount) noexcept { g_falling.store(std::clamp(amount, 0.1f, 1.0f), std::memory_order_release); }
void set_ground(float amount) noexcept { g_ground.store(std::clamp(amount, 0.1f, 1.0f), std::memory_order_release); }

void tick() noexcept {
    if (!enabled()) {
        // The renderer keeps the last tracks until the snow has melted.
        if (std::exchange(g_tracking, false)) snow_contacts::reset();
        return;
    }
    ++g_frame;
    const auto position = native_invoker::invoke<Vector3>(kGetFinalRenderedCamCoord);
    const auto rotation = native_invoker::invoke<Vector3>(kGetFinalRenderedCamRot, std::int32_t{2});
    auto fov = native_invoker::invoke<float>(kGetFinalRenderedCamFov);
    const auto near_plane = native_invoker::invoke<float>(kGetFinalRenderedCamNearClip);
    if (!std::isfinite(near_plane) || near_plane <= 0.0f || near_plane > 5.0f) return;
    if (!finite(position) || !finite(rotation) || !std::isfinite(fov) || fov <= 0.0f) return;
    if (!g_camera_logged) {
        g_camera_logged = true;
        gta6master_log::write("Snow camera: at " + std::to_string(position.x) + ", " + std::to_string(position.y) +
            ", " + std::to_string(position.z) + ", rotation " + std::to_string(rotation.x) + ", " +
            std::to_string(rotation.y) + ", " + std::to_string(rotation.z) + ", field of view " + std::to_string(fov) +
            ", near plane " + std::to_string(near_plane));
    }
    if (fov > 3.1f) fov *= 0.01745329252f;  // degrees

    const auto ped = native_invoker::invoke<native_invoker::Ped>(kGetPlayerPed, std::int32_t{0});
    if (ped.IsValid()) {
        if (native_invoker::find_handler(kStartExpensiveShapeTest) && native_invoker::find_handler(kGetShapeTestResult))
            probe_roof(position, ped);
        if (g_frame % 10 == 5 && native_invoker::find_handler(kGetInteriorFromEntity))
            check_inside(ped);
    }

    // Rotation in radians: x pitch, y roll, z yaw; yaw 0 looks along +Y.
    const float sp = std::sin(rotation.x), cp = std::cos(rotation.x);
    const float sr = std::sin(rotation.y), cr = std::cos(rotation.y);
    const float sy = std::sin(rotation.z), cy = std::cos(rotation.z);
    const float level_right[3]{cy, sy, 0.0f};
    const float level_up[3]{sy * sp, -cy * sp, cp};
    snow_render::Camera camera{};
    camera.position[0] = position.x;
    camera.position[1] = position.y;
    camera.position[2] = position.z;
    camera.forward[0] = -sy * cp;
    camera.forward[1] = cy * cp;
    camera.forward[2] = sp;
    for (int i = 0; i < 3; ++i) {
        camera.right[i] = level_right[i] * cr - level_up[i] * sr;
        camera.up[i] = level_up[i] * cr + level_right[i] * sr;
    }
    camera.tan_y = std::tan(std::clamp(fov, 0.02f, 2.6f) * 0.5f);
    camera.near_plane = near_plane;
    camera.outdoors = g_inside ? 0.0f : 1.0f;
    camera.shelter = g_roofed ? 7.0f : 0.0f;
    snow_render::set_camera(camera);
    g_tracking = true;
    snow_contacts::tick(camera.position, camera.forward, g_falling.load(std::memory_order_acquire));
}

bool sync() noexcept {
    const bool wanted = enabled();
    if (!wanted) g_install_failed = false;
    if (!wanted && !snow_render::installed()) return true;
    if (wanted && !snow_render::installed()) {
        if (g_install_failed || !native_invoker::ready()) return true;
        if (!snow_render::install([](const std::string& line) { gta6master_log::write(line); })) {
            g_install_failed = true;
            g_enabled.store(false, std::memory_order_release);
            return false;
        }
        gta6master_log::write(snow_rain::install(native_invoker::game_image_base()) ? "Snow: no rain while it snows." :
            "Snow: the game's rain code did not match, so it can rain while it snows.");
    }
    snow_render::set_amounts(wanted ? g_falling.load(std::memory_order_acquire) : 0.0f,
        wanted ? g_ground.load(std::memory_order_acquire) : 0.0f);
    if (!snow_render::update()) {
        g_enabled.store(false, std::memory_order_release);
        remove_hooks();
        return false;
    }
    // Leave the game's code alone again once the snow has melted.
    if (!wanted && snow_render::melted()) remove_hooks();
    return true;
}

bool shutdown() noexcept {
    g_enabled.store(false, std::memory_order_release);
    return remove_hooks();
}

} // namespace snow
