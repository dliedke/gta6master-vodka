// The rain is gone from the game's effect list while the hook is in, every other effect is found as
// before, and nothing of the hook stays behind.
#include "snow_rain.hpp"

#include <Windows.h>
#include <MinHook.h>

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); return 1; } } while (false)

namespace {

// The game's own lookup, and the place in the weather update that asks for the rain.
constexpr std::array<unsigned char, 51> lookup{
    0x8B, 0x15, 0xC6, 0x00, 0x01, 0x09, 0xB8, 0xFF, 0xFF, 0xFF, 0xFF, 0x48, 0x85, 0xD2, 0x74, 0x1E, 0x4C,
    0x8B, 0x0D, 0xB9, 0x00, 0x01, 0x09, 0x45, 0x31, 0xC0, 0x41, 0x39, 0x09, 0x74, 0x10, 0x49, 0xFF, 0xC0,
    0x49, 0x81, 0xC1, 0x40, 0x02, 0x00, 0x00, 0x4C, 0x39, 0xC2, 0x75, 0xEC, 0xC3, 0x44, 0x89, 0xC0, 0xC3,
};
constexpr std::array<unsigned char, 12> question{
    0xB9, 0x3D, 0x72, 0x47, 0xE9, 0xE8, 0xD0, 0x02, 0x00, 0x00, 0x89, 0xC6,
};
constexpr std::uint32_t rain = 0xE947723D, hail = 0x62F8544C;
constexpr std::size_t first_page = 0xE5F000, code_size = 0x1000, list = 0x9E6F000, reserved = 0x9E72000 - first_page;

struct Effect {
    std::uint32_t name;
    std::array<unsigned char, 0x23C> rest;
};
static_assert(sizeof(Effect) == 0x240);

} // namespace

int main() {
    // As far apart as in the game, because the code reaches the list relative to itself.
    auto* const memory = static_cast<unsigned char*>(VirtualAlloc(nullptr, reserved, MEM_RESERVE | MEM_TOP_DOWN, PAGE_NOACCESS));
    CHECK(memory);
    const auto base = reinterpret_cast<std::uintptr_t>(memory) - first_page;
    const auto at = [&](std::size_t rva) { return reinterpret_cast<unsigned char*>(base + rva); };
    CHECK(VirtualAlloc(at(first_page), code_size, MEM_COMMIT, PAGE_READWRITE));
    CHECK(VirtualAlloc(at(list), 0x1000, MEM_COMMIT, PAGE_READWRITE));
    std::memcpy(at(0xE5FB90), lookup.data(), lookup.size());
    static Effect effects[3]{{0x1234, {}}, {rain, {}}, {hail, {}}};
    const std::uint32_t count = 3;
    const Effect* const first = effects;
    std::memcpy(at(0x9E6FC5C), &count, sizeof(count));
    std::memcpy(at(0x9E6FC60), &first, sizeof(first));

    CHECK(MH_Initialize() == MH_OK);
    // Not without the weather's question.
    CHECK(!snow_rain::install(0) && !snow_rain::install(base) && !snow_rain::installed());
    std::memcpy(at(0xE5F8B6), question.data(), question.size());
    DWORD old_protection{};
    CHECK(VirtualProtect(at(first_page), code_size, PAGE_EXECUTE_READ, &old_protection));
    CHECK(FlushInstructionCache(GetCurrentProcess(), at(first_page), code_size));

    const auto find = reinterpret_cast<std::int32_t (*)(std::uint32_t)>(base + 0xE5FB90);
    CHECK(find(0x1234) == 0 && find(rain) == 1 && find(hail) == 2 && find(7) == -1);
    for (int round = 0; round < 2; ++round) {
        CHECK(snow_rain::install(base) && snow_rain::installed() && snow_rain::install(base));
        CHECK(snow_rain::refused() == 0);
        CHECK(find(0x1234) == 0 && find(rain) == -1 && find(hail) == 2 && find(7) == -1);
        CHECK(snow_rain::refused() == 1);
        CHECK(snow_rain::remove() && !snow_rain::installed() && snow_rain::remove());
        CHECK(std::memcmp(at(0xE5FB90), lookup.data(), lookup.size()) == 0);
        CHECK(find(rain) == 1 && find(hail) == 2);
    }
    CHECK(MH_Uninitialize() == MH_OK);
    CHECK(VirtualFree(memory, 0, MEM_RELEASE));
    std::puts("No rain while it snows, and the rain is back afterwards.");
}
