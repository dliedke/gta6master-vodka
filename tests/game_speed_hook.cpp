#include "game_speed_hook.hpp"

#include <Windows.h>

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {

// RVAs from src/game_speed_hook.cpp, relative to the fixture's fake image base.
constexpr std::uintptr_t kUpdateTimer = 0x02226040;
constexpr std::uintptr_t kMaxStep = 0x06159EC0;
constexpr std::uintptr_t kClampMode = 0x07453CC0;
constexpr std::uintptr_t kGameTimer = 0x0ABBEF40;
constexpr std::uintptr_t kCameraTimer = 0x0A943768;
constexpr std::uintptr_t kPageRva = 0x02226000;

constexpr std::array<std::uint8_t, 26> entry{
    0x45, 0x84, 0xC9, 0x74, 0x51, 0xC5, 0xFA, 0x10, 0x1D, 0x73, 0x3E, 0xF3, 0x03,
    0x80, 0x3D, 0x6C, 0xDC, 0x22, 0x05, 0x00, 0xC5, 0xE2, 0x5D, 0xC1, 0x74, 0x42,
};
constexpr std::array<std::uint8_t, 6> unclamped{0xC5, 0xEA, 0x59, 0xC1, 0xEB, 0x17};
constexpr std::array<std::uint8_t, 35> caller{
    0x8B, 0x05, 0xFF, 0x87, 0x99, 0x08, 0x48, 0x8D, 0x0D, 0xF8, 0x87, 0x99, 0x08,
    0xC5, 0xF8, 0x28, 0xCF, 0xC5, 0x78, 0x29, 0xC2, 0x41, 0xB1, 0x01,
    0x89, 0x05, 0xEF, 0x87, 0x99, 0x08, 0xE8, 0xE2, 0xF8, 0xFF, 0xFF,
};

struct Call {
    int path;
    std::uintptr_t timer;
    float delta;
    float scale;
    float max_step;
};
Call last{};

// Each fixture exit jumps to one of these with the registers the game code left behind.
// XMM3 holds the clamp limit on the clamped paths.
void unclamped_exit(std::uintptr_t timer, float delta, float scale, float) { last = {1, timer, delta, scale, 0.0f}; }
void clamped_exit(std::uintptr_t timer, float delta, float scale, float max_step) { last = {2, timer, delta, scale, max_step}; }
void min_step_exit(std::uintptr_t timer, float delta, float scale, float max_step) { last = {3, timer, delta, scale, max_step}; }

void put_exit(std::uint8_t* at, void (*target)(std::uintptr_t, float, float, float)) {
    const std::array<std::uint8_t, 2> mov{0x48, 0xB8};
    const auto address = reinterpret_cast<std::uintptr_t>(target);
    std::memcpy(at, mov.data(), mov.size());
    std::memcpy(at + 2, &address, sizeof(address));
    at[10] = 0xFF;  // jmp rax
    at[11] = 0xE0;
}

std::uint8_t* commit(std::uint8_t* reservation, std::uintptr_t offset) {
    return static_cast<std::uint8_t*>(VirtualAlloc(reservation + (offset & ~std::uintptr_t{0xFFF}), 0x1000, MEM_COMMIT,
        PAGE_EXECUTE_READWRITE));
}

} // namespace

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); return 1; } } while (false)

int main() {
    // The fake image starts kPageRva before the reservation, so the code page and the two data
    // pages sit at the game's relative distances and the original RIP-relative operands resolve.
    const auto span = kClampMode - kPageRva + 0x1000;
    auto* reservation = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, span, MEM_RESERVE, PAGE_NOACCESS));
    CHECK(reservation);
    const auto base = reinterpret_cast<std::uintptr_t>(reservation) - kPageRva;
    auto* code = commit(reservation, 0);
    auto* max_step = commit(reservation, kMaxStep - kPageRva);
    auto* clamp_mode = commit(reservation, kClampMode - kPageRva);
    CHECK(code && max_step && clamp_mode);
    std::memset(code, 0xCC, 0x1000);
    std::memcpy(code + 0x40, entry.data(), entry.size());
    put_exit(code + 0x5A, min_step_exit);  // clamp mode set
    std::memcpy(code + 0x96, unclamped.data(), unclamped.size());
    put_exit(code + 0x9C, clamped_exit);  // clamp mode clear
    put_exit(code + 0xB3, unclamped_exit);
    std::memcpy(code + 0x73B, caller.data(), caller.size());
    const float limit = 1.0f / 15.0f;
    std::memcpy(reservation + (kMaxStep - kPageRva), &limit, sizeof(limit));
    reservation[kClampMode - kPageRva] = 0;

    using UpdateTimer = void (*)(std::uintptr_t, float, float, std::uint8_t);
    const auto update = reinterpret_cast<UpdateTimer>(base + kUpdateTimer);
    const auto run = [&](std::uintptr_t timer, std::uint8_t clamp) {
        last = {};
        update(base + timer, 0.02f, 0.5f, clamp);
        return last;
    };

    // The fixture behaves like the game code before any patch.
    auto call = run(kGameTimer, 0);
    CHECK(call.path == 1 && call.timer == base + kGameTimer && call.delta == 0.02f && call.scale == 0.5f);
    call = run(kGameTimer, 1);
    CHECK(call.path == 2 && call.scale == 0.5f && call.max_step == limit);

    // A mismatch anywhere in the checked code leaves the hook unavailable.
    code[0x73B + 30] = 0x90;
    game_speed_hook::prepare(base, reinterpret_cast<std::uintptr_t>(code), reinterpret_cast<std::uintptr_t>(code) + 0x1000);
    CHECK(!game_speed_hook::available());
    CHECK(!game_speed_hook::set_factor(2.0f));
    code[0x73B + 30] = 0xE8;
    game_speed_hook::prepare(base, reinterpret_cast<std::uintptr_t>(code) + 0x100, reinterpret_cast<std::uintptr_t>(code) + 0x1000);
    CHECK(!game_speed_hook::available());

    game_speed_hook::prepare(base, reinterpret_cast<std::uintptr_t>(code), reinterpret_cast<std::uintptr_t>(code) + 0x1000);
    CHECK(game_speed_hook::available());
    CHECK(game_speed_hook::set_factor(1.0f));
    CHECK(code[0x40] == 0x45);  // nothing patched for 1x
    CHECK(game_speed_hook::set_factor(2.0f));
    CHECK(game_speed_hook::factor() == 2.0f);
    CHECK(code[0x40] == 0xFF && code[0x41] == 0x25);

    // Game timers get the factor on every path, and the step limit grows with it; other
    // timers keep their scale and the game's limit.
    call = run(kGameTimer, 0);
    CHECK(call.path == 1 && call.timer == base + kGameTimer && call.delta == 0.02f && call.scale == 1.0f);
    call = run(kGameTimer, 1);
    CHECK(call.path == 2 && call.scale == 1.0f && call.max_step == limit * 2.0f);
    reservation[kClampMode - kPageRva] = 1;
    call = run(kGameTimer, 1);
    CHECK(call.path == 3 && call.scale == 1.0f && call.max_step == limit * 2.0f);
    call = run(kCameraTimer, 1);
    CHECK(call.path == 3 && call.timer == base + kCameraTimer && call.scale == 0.5f && call.max_step == limit);
    reservation[kClampMode - kPageRva] = 0;
    call = run(kCameraTimer, 1);
    CHECK(call.path == 2 && call.timer == base + kCameraTimer && call.scale == 0.5f && call.max_step == limit);

    CHECK(game_speed_hook::set_factor(1.5f));
    call = run(kGameTimer, 1);
    CHECK(call.scale == 0.75f && call.max_step == limit * 1.5f);
    CHECK(game_speed_hook::set_factor(1.0f));
    CHECK(game_speed_hook::factor() == 1.0f);
    call = run(kGameTimer, 1);
    CHECK(call.scale == 0.5f && call.max_step == limit);
    CHECK(code[0x40] == 0xFF);  // 1x keeps the patch, only the factor changes

    // Unload restores the original code.
    CHECK(game_speed_hook::set_factor(3.0f));
    CHECK(game_speed_hook::disable_hook());
    CHECK(game_speed_hook::idle());
    CHECK(std::memcmp(code + 0x40, entry.data(), entry.size()) == 0);
    CHECK(game_speed_hook::remove_hook());
    CHECK(!game_speed_hook::available() && game_speed_hook::factor() == 1.0f);
    CHECK(!game_speed_hook::set_factor(2.0f));
    call = run(kGameTimer, 1);
    CHECK(call.path == 2 && call.scale == 0.5f);

    VirtualFree(reservation, 0, MEM_RELEASE);
    std::puts("game_speed_hook tests passed");
    return 0;
}
