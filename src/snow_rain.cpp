#include "snow_rain.hpp"

#include <Windows.h>
#include <MinHook.h>

#include <array>
#include <atomic>

namespace snow_rain {
namespace {

// Scarlett 1.0.2.1. The precipitation update (0xE5F880, once a frame) looks its effect up by name, and
// from that effect come the drops, their sound and the rain level that wets streets and clothes. Without
// one it ends the rain by itself, so nothing has to be written into the weather or given back to it.
// SET_RAIN (0xD97CF029E6C203FA) only stores a number nobody reads, and the density override at 0x9E6FFD0
// belongs to the runner's rain fix.
constexpr std::uintptr_t kLookup = 0x00E5FB90;
constexpr std::array<std::uint8_t, 51> kLookupBytes{
    0x8B, 0x15, 0xC6, 0x00, 0x01, 0x09, 0xB8, 0xFF, 0xFF, 0xFF, 0xFF, 0x48, 0x85, 0xD2, 0x74, 0x1E, 0x4C,
    0x8B, 0x0D, 0xB9, 0x00, 0x01, 0x09, 0x45, 0x31, 0xC0, 0x41, 0x39, 0x09, 0x74, 0x10, 0x49, 0xFF, 0xC0,
    0x49, 0x81, 0xC1, 0x40, 0x02, 0x00, 0x00, 0x4C, 0x39, 0xC2, 0x75, 0xEC, 0xC3, 0x44, 0x89, 0xC0, 0xC3,
};
constexpr std::uint32_t kRainEffect = 0xE947723D;
constexpr std::uintptr_t kQuestion = 0x00E5F8B6;  // mov ecx, kRainEffect; call kLookup; mov esi, eax
constexpr std::array<std::uint8_t, 12> kQuestionBytes{
    0xB9, 0x3D, 0x72, 0x47, 0xE9, 0xE8, 0xD0, 0x02, 0x00, 0x00, 0x89, 0xC6,
};

using Lookup = std::int32_t (*)(std::uint32_t);
std::uintptr_t g_target{};  // menu thread
std::atomic<Lookup> g_original{};
std::atomic<unsigned> g_active{}, g_refused{};

template <std::size_t N>
bool matches(std::uintptr_t address, const std::array<std::uint8_t, N>& expected) noexcept {
    std::array<std::uint8_t, N> bytes{};
    SIZE_T length{};
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address), bytes.data(),
        bytes.size(), &length) && length == bytes.size() && bytes == expected;
}

std::int32_t hooked_lookup(std::uint32_t name) {
    if (name == kRainEffect) {
        g_refused.fetch_add(1, std::memory_order_relaxed);
        return -1;
    }
    g_active.fetch_add(1, std::memory_order_acq_rel);
    const auto index = g_original.load(std::memory_order_acquire)(name);
    g_active.fetch_sub(1, std::memory_order_acq_rel);
    return index;
}

} // namespace

bool install(std::uintptr_t image_base) noexcept {
    if (g_target) return true;
    if (!image_base || !matches(image_base + kLookup, kLookupBytes) ||
        !matches(image_base + kQuestion, kQuestionBytes)) return false;
    auto* const target = reinterpret_cast<void*>(image_base + kLookup);
    void* original{};
    if (MH_CreateHook(target, reinterpret_cast<void*>(&hooked_lookup), &original) != MH_OK) return false;
    g_original.store(reinterpret_cast<Lookup>(original), std::memory_order_release);
    g_refused.store(0, std::memory_order_relaxed);
    if (MH_EnableHook(target) != MH_OK) {
        MH_RemoveHook(target);
        return false;
    }
    g_target = image_base + kLookup;
    return true;
}

bool installed() noexcept { return g_target != 0; }

unsigned refused() noexcept { return g_refused.load(std::memory_order_relaxed); }

bool remove() noexcept {
    if (!g_target) return true;
    auto* const target = reinterpret_cast<void*>(g_target);
    const auto status = MH_DisableHook(target);
    if (status != MH_OK && status != MH_ERROR_DISABLED) return false;
    // A thread may be about to enter or leave the hook.
    for (int idle = 0, tries = 0; idle < 5; ++tries) {
        if (tries > 500) return false;
        idle = g_active.load(std::memory_order_acquire) == 0 ? idle + 1 : 0;
        Sleep(10);
    }
    if (MH_RemoveHook(target) != MH_OK) return false;
    g_target = 0;
    return true;
}

} // namespace snow_rain
