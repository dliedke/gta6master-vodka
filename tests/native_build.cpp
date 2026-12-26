// Tequila's native build of the game: it is told apart by its size, the script update is found behind
// Tequila's hook and both hooks run, and the pad objects are read and neutralised without GameInput.
#include "foreign_hook.hpp"
#include "game_image.hpp"
#include "logger.hpp"
#include "native_invoker.hpp"
#include "pad_filter.hpp"
#include "script_update.hpp"

#include <windows.h>
#include <MinHook.h>

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <iterator>
#include <string_view>
#include <vector>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); return 1; } } while (false)

void gta6master_log::write(std::string_view message) {
    std::printf("log: %.*s\n", static_cast<int>(message.size()), message.data());
}

// Only for a pattern search over the whole image, which this test does not do.
std::uintptr_t native_invoker::game_image_base() { return 0; }

namespace {

constexpr DWORD native_size = 0x0B073000;  // Tequila 0.7.

int check_image() {
    static std::uint8_t page[0x1000];
    const auto with = [&](DWORD timestamp, DWORD size) -> decltype(page)& {
        std::memset(page, 0, sizeof(page));
        IMAGE_DOS_HEADER dos{};
        dos.e_magic = IMAGE_DOS_SIGNATURE;
        dos.e_lfanew = 0x80;
        IMAGE_NT_HEADERS64 nt{};
        nt.Signature = IMAGE_NT_SIGNATURE;
        nt.OptionalHeader.Magic = IMAGE_NT_OPTIONAL_HDR64_MAGIC;
        nt.FileHeader.TimeDateStamp = timestamp;
        nt.OptionalHeader.SizeOfImage = size;
        std::memcpy(page, &dos, sizeof(dos));
        std::memcpy(page + dos.e_lfanew, &nt, sizeof(nt));
        return page;
    };
    using namespace game_image;
    CHECK(size_in_header(with(timestamp, size)) == size && !is_native_build(size));
    CHECK(size_in_header(with(timestamp, native_size)) == native_size && is_native_build(native_size));
    CHECK(size_in_header(with(timestamp, size - 0x1000)) == 0);
    CHECK(size_in_header(with(timestamp, size + native_build_adds + 0x1000)) == 0);
    CHECK(size_in_header(with(timestamp + 1, size)) == 0);

    // Memory another thread has just freed is no image, and no crash either.
    CHECK(size_at(GetCurrentProcess(), with(timestamp, size)) == size);
    void* const gone = VirtualAlloc(nullptr, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    CHECK(gone);
    std::memcpy(gone, page, sizeof(page));
    CHECK(size_at(GetCurrentProcess(), gone) == size);
    CHECK(VirtualFree(gone, 0, MEM_RELEASE));
    CHECK(size_at(GetCurrentProcess(), gone) == 0);
    return 0;
}

// The start of the game's script update, as far as the trainer looks at it.
constexpr std::array<std::uint8_t, 38> script_update_code{
    0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x28,  // what Tequila replaces
    0x48, 0x8D, 0xB1, 0x10, 0x07, 0x00, 0x00, 0x48, 0x89, 0xCF, 0x48, 0x89, 0xF1,
    0xE8, 0x11, 0x22, 0x33, 0x44, 0x8B, 0xAF, 0x00, 0x1A, 0x00, 0x00, 0x85, 0xED,
};

int check_script_update() {
    constexpr std::size_t at = 0x130;
    std::vector<std::uint8_t> text(0x1000, 0xCC);
    std::memcpy(text.data() + at, script_update_code.data(), script_update_code.size());
    for (const bool native_build : {false, true}) {
        const auto found = script_update::find(text, native_build);
        CHECK(found.matches == 1 && found.offset == at && !found.hooked);
    }
    // Tequila's hook: a jump and seven nops.
    text[at] = 0xE9;
    std::memset(text.data() + at + 5, 0x90, 7);
    const auto hooked = script_update::find(text, true);
    CHECK(hooked.matches == 1 && hooked.offset == at && hooked.hooked);
    CHECK(script_update::find(text, false).matches == 0);
    // Something else than a jump, and a second place that looks the same.
    text[at] = 0xC3;
    CHECK(script_update::find(text, true).matches == 0);
    text[at] = 0xE9;
    std::memcpy(text.data() + 0x800, text.data() + at, script_update_code.size());
    CHECK(script_update::find(text, true).matches == 2);
    return 0;
}

using Add = int (*)(int);
Add g_next{};
int g_runner_calls{}, g_trainer_calls{};
int runner_hook(int value) {
    ++g_runner_calls;
    return value + 1;
}
int trainer_hook(int value) {
    ++g_trainer_calls;
    return g_next(value) + 100;
}

// The trainer's MinHook on a function that starts with the runner's jump.
int check_hook_chain() {
    auto* const code = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    CHECK(code);
    std::memset(code, 0x90, 0x100);
    // jmp to an absolute jump further on, because runner_hook can be out of a short jump's reach.
    constexpr std::int32_t distance = 0x40 - 5;
    code[0] = 0xE9;
    std::memcpy(code + 1, &distance, sizeof(distance));
    constexpr std::uint8_t absolute[]{0xFF, 0x25, 0, 0, 0, 0};
    std::memcpy(code + 0x40, absolute, sizeof(absolute));
    const auto destination = &runner_hook;
    std::memcpy(code + 0x46, &destination, sizeof(destination));
    std::array<std::uint8_t, 0x50> before{};
    std::memcpy(before.data(), code, before.size());
    CHECK(FlushInstructionCache(GetCurrentProcess(), code, 0x1000));

    // Whose jump it is: this program's, not another mod's, and code without a jump is nobody's.
    wchar_t path[1024]{};
    CHECK(GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path))));
    const wchar_t* const own_name = std::wcsrchr(path, L'\\') + 1;
    CHECK(foreign_hook::leads_to(code, own_name));
    CHECK(!foreign_hook::leads_to(code, L"ViceHook.dll"));
    CHECK(!foreign_hook::leads_to(code + 0x20, own_name));
    static constexpr std::uint8_t no_jump[16]{0x90, 0x90, 0x90, 0x90};
    CHECK(!foreign_hook::leads_to(no_jump, own_name));
    CHECK(!foreign_hook::leads_to(nullptr, own_name));

    const auto function = reinterpret_cast<Add>(code);
    CHECK(function(1) == 2 && g_runner_calls == 1);
    CHECK(MH_Initialize() == MH_OK);
    CHECK(MH_CreateHook(code, reinterpret_cast<void*>(&trainer_hook), reinterpret_cast<void**>(&g_next)) == MH_OK);
    CHECK(MH_EnableHook(code) == MH_OK);
    CHECK(function(1) == 102 && g_runner_calls == 2 && g_trainer_calls == 1);
    CHECK(MH_DisableHook(code) == MH_OK && MH_RemoveHook(code) == MH_OK);
    CHECK(std::memcmp(before.data(), code, before.size()) == 0);
    CHECK(function(1) == 2 && g_runner_calls == 3 && g_trainer_calls == 1);
    CHECK(MH_Uninitialize() == MH_OK);
    CHECK(VirtualFree(code, 0, MEM_RELEASE));
    return 0;
}

constexpr std::size_t get_game_input = 0x59258A0, game_input = 0x9AB15E8, pad_update = 0x7A4150,
    pad_update_slot = 0x65F1CD0, reserved = 0x9AB2000;
constexpr std::array<std::uint8_t, 12> get_game_input_code{
    0x56, 0x48, 0x83, 0xEC, 0x30, 0x48, 0x8B, 0x05, 0x3C, 0xBD, 0x18, 0x04};

struct Pad {
    std::array<std::uint8_t, 0x4B0> bytes{};
    template <typename T> T get(std::size_t offset) const {
        T value{};
        std::memcpy(&value, bytes.data() + offset, sizeof(value));
        return value;
    }
    template <typename T> void set(std::size_t offset, T value) { std::memcpy(bytes.data() + offset, &value, sizeof(value)); }
    float control(int index) const { return get<float>(0x48 + index * 4); }
};

// What the player holds: RT, A, menu and D-pad left, with both sticks moved.
constexpr std::uint32_t held = 1u << 1 | 1u << 6 | 1u << 11 | 1u << 15;
bool g_touched = true, g_connected = true;

// In place of Tequila's update function.
std::uintptr_t update_pad(std::uint8_t* bytes) {
    auto& pad = *reinterpret_cast<Pad*>(bytes);
    const std::uint32_t bits = g_touched ? held : 0;
    pad.set(0x34, pad.get<std::uint32_t>(0x30));
    pad.set(0x30, bits);
    pad.set(0x4A8, bits);
    for (int index = 0; index < 16; ++index) pad.set(0x48 + index * 4, bits & 1u << index ? 1.0f : 0.0f);
    const float sticks[]{0.5f, -0.25f, -1.0f, 0.75f};
    for (int axis = 0; axis < 4; ++axis) {
        pad.set(0x38 + axis * 4, g_touched ? sticks[axis] * 0.9f : 0.0f);
        pad.set(0x498 + axis * 4, g_touched ? sticks[axis] : 0.0f);
    }
    pad.set(0x45C, static_cast<std::uint8_t>(g_connected));
    return 0x1234;
}

int check_pad() {
    auto* const base = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, reserved, MEM_RESERVE, PAGE_NOACCESS));
    CHECK(base);
    for (const auto rva : {get_game_input, game_input, pad_update, pad_update_slot})
        CHECK(VirtualAlloc(base + rva, 16, MEM_COMMIT, PAGE_READWRITE));
    std::memcpy(base + get_game_input, get_game_input_code.data(), get_game_input_code.size());
    const auto function = &update_pad;
    auto* const slot = base + pad_update_slot;
    std::memcpy(slot, &function, sizeof(function));
    const auto image = reinterpret_cast<std::uintptr_t>(base);
    const auto in_slot = [&] {
        decltype(&update_pad) current{};
        std::memcpy(&current, slot, sizeof(current));
        return current;
    };
    Pad pad;
    const auto update = [&] { return in_slot()(pad.bytes.data()); };

    // The game's own function there: the Xbox image, whose GameInput is not created yet.
    base[pad_update] = 0x55;
    CHECK(!pad_filter::install(image) && !pad_filter::installed() && in_slot() == function);
    base[pad_update] = 0xE9;
    Sleep(2100);  // It looks again every two seconds.
    CHECK(pad_filter::install(image) && pad_filter::installed() && in_slot() != function);

    // The menu reads the pad, the game gets all of it.
    XINPUT_GAMEPAD seen{};
    CHECK(!pad_filter::latest(seen));
    g_connected = false;
    CHECK(update() == 0x1234 && !pad_filter::latest(seen));
    g_connected = true;
    CHECK(update() == 0x1234 && pad_filter::latest(seen));
    CHECK(seen.wButtons == (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_START | XINPUT_GAMEPAD_DPAD_LEFT));
    CHECK(seen.bRightTrigger == 255 && seen.bLeftTrigger == 0);
    CHECK(seen.sThumbLX > 16000 && seen.sThumbLY > 8000 && seen.sThumbRX == -32767 && seen.sThumbRY < -24000);
    CHECK(pad.get<std::uint32_t>(0x30) == held && pad.control(1) == 1 && pad.get<float>(0x498) == 0.5f);

    // The menu is in front: nothing gets through. Somebody may be using this PC's keyboard or mouse now,
    // which the menu then prefers to the pad, so what it sees is one of the two.
    pad_filter::set_blocked(true);
    update();
    CHECK(pad.get<std::uint32_t>(0x30) == 0 && pad.get<std::uint32_t>(0x4A8) == 0);
    for (int index = 0; index < 16; ++index) CHECK(pad.control(index) == 0);
    for (int axis = 0; axis < 4; ++axis)
        CHECK(pad.get<float>(0x38 + axis * 4) == 0 && pad.get<float>(0x498 + axis * 4) == 0);
    CHECK(pad.get<std::uint8_t>(0x45C) == 1);
    const auto buttons = seen.wButtons;
    CHECK(pad_filter::latest(seen) && (seen.wButtons == buttons || seen.wButtons == 0));

    // Closed again: the button that closed it stays away from the game until it is released.
    pad_filter::set_blocked(false);
    update();
    CHECK(pad.get<std::uint32_t>(0x30) == 0);
    g_touched = false;
    update();
    g_touched = true;
    update();
    CHECK(pad.get<std::uint32_t>(0x30) == held);

    // Noclip: no left stick, trigger or action button; the camera, menu and D-pad work.
    pad_filter::hold_movement(true);
    update();
    CHECK(pad.get<std::uint32_t>(0x30) == (1u << 11 | 1u << 15) && pad.get<std::uint32_t>(0x4A8) == (1u << 11 | 1u << 15));
    CHECK(pad.control(1) == 0 && pad.control(6) == 0 && pad.control(11) == 1 && pad.control(15) == 1);
    CHECK(pad.get<float>(0x38) == 0 && pad.get<float>(0x3C) == 0 && pad.get<float>(0x498) == 0 && pad.get<float>(0x49C) == 0);
    CHECK(pad.get<float>(0x40) != 0 && pad.get<float>(0x44) != 0 && pad.get<float>(0x4A0) == -1 && pad.get<float>(0x4A4) == 0.75f);
    pad_filter::hold_movement(false);
    update();
    CHECK(pad.get<std::uint32_t>(0x30) == held);

    // Whoever took the stub's address before the trainer left still gets the game's function.
    const auto stub = in_slot();
    pad_filter::set_blocked(true);
    CHECK(pad_filter::uninstall() && !pad_filter::installed() && in_slot() == function);
    CHECK(stub(pad.bytes.data()) == 0x1234 && pad.get<std::uint32_t>(0x30) == held);
    CHECK(VirtualFree(base, 0, MEM_RELEASE));
    return 0;
}

} // namespace

int main() {
    if (check_image() || check_script_update() || check_hook_chain() || check_pad()) return 1;
    std::puts("Tequila's native build is recognized, hooked next to Tequila, and its pad follows the menu.");
}
