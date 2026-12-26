#include "pad_filter.hpp"

#include "fault_guard.hpp"
#include "key_state.hpp"
#include "logger.hpp"

#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>

namespace pad_filter {
namespace {

// Scarlett 1.0.2.1: the function at 0x59258A0 returns the game's IGameInput, creating it on
// first use, and keeps it at 0x9AB15E8 (its `mov rax, [rip + 0x418BD3C]` at 0x59258A5).
constexpr std::uintptr_t kGetGameInput = 0x59258A0;
constexpr std::uintptr_t kGameInputGlobal = 0x9AB15E8;
constexpr std::array<std::uint8_t, 12> kGetGameInputCode{
    0x56, 0x48, 0x83, 0xEC, 0x30, 0x48, 0x8B, 0x05, 0x3C, 0xBD, 0x18, 0x04};

constexpr std::uint32_t kGameInputKindGamepad = 0x40000;
// GameInput v0 tables. The game calls GetCurrentReading at +0x20 with kind 0x40000 and then
// GetGamepadState at +0xB0 of the reading (for example at 0x7A4255).
constexpr std::size_t kGetCurrentReadingSlot = 4;
constexpr std::size_t kReleaseSlot = 2;
constexpr std::size_t kGetGamepadStateSlot = 22;

// Tequila's native build: the update function (void f(pad*)) of the game's pad objects, which are
// static, and its only reference, slot 2 of their table. The function asks GameInput in the game's own
// code; Tequila's build starts it with a jump to its own version, which fills in the same fields.
constexpr std::uintptr_t kPadUpdate = 0x7A4150;
constexpr std::uintptr_t kPadUpdateSlot = 0x65F1CD0;
constexpr std::uint8_t kJump = 0xE9;
// The fields of a pad object. A control is a number: 0 LT, 1 RT, 2 to 15 the buttons in kPadButtons.
constexpr std::size_t kPadButtonBits = 0x30;     // u32, a bit per control
constexpr std::size_t kPadSticks = 0x38;         // left x, y, right x, y, after the dead zone
constexpr std::size_t kPadControls = 0x48;       // float per control
constexpr std::size_t kPadConnected = 0x45C;     // u8
constexpr std::size_t kPadRawSticks = 0x498;     // left x, -y, right x, -y
constexpr std::size_t kPadRawButtonBits = 0x4A8; // u32, what kPadButtonBits is copied from
constexpr std::size_t kPadControlCount = 16;

struct GamepadState {
    std::uint32_t buttons;
    float left_trigger;
    float right_trigger;
    float left_x;
    float left_y;
    float right_x;
    float right_y;
};
static_assert(sizeof(GamepadState) == 28);

// GameInput's bit for each control of a pad object.
constexpr std::uint32_t kPadButtons[kPadControlCount]{
    0, 0, 0x0400, 0x0800, 0x0020, 0x0008, 0x0004, 0x0010,              // LT, RT, LB, RB, Y, B, A, X
    0x0002, 0x1000, 0x2000, 0x0001, 0x0040, 0x0200, 0x0080, 0x0100,    // View, L3, R3, Menu, up, right, down, left
};

using GetGamepadStateFn = bool (*)(void*, GamepadState*);
using UpdatePadFn = std::uintptr_t (*)(std::uint8_t*);
using GetCurrentReadingFn = long (*)(void*, std::uint32_t, void*, void**);
using ReleaseFn = unsigned long (*)(void*);

enum Mode : int { Pass, Blocked, UntilReleased };

void** g_slot{};
// The table slot points at this stub, never at the DLL: another mod (Kerosene does) may hook the
// same slot after the trainer and call the stub as its "original". On unload the stub's target
// becomes the game's function, so the DLL can always leave. The page is not freed.
struct alignas(16) Stub {
    std::uint8_t code[8];  // jmp [rip + 2]; int3; int3
    void* volatile target;
};
static_assert(offsetof(Stub, target) == 8);
Stub* g_stub{};
std::atomic<void*> g_original{};
std::atomic<bool> g_native_build{};
std::atomic<int> g_mode{Pass};
std::atomic<ULONGLONG> g_release_deadline{};
std::atomic<ULONGLONG> g_hold_until{};
std::atomic<long> g_in_flight{};
// Start, Back and the D-pad.
constexpr std::uint32_t kHoldKeepsButtons = 0x0001 | 0x0002 | 0x0040 | 0x0080 | 0x0100 | 0x0200;
ULONGLONG g_next_probe{};
bool g_gave_up{};
bool g_logged_waiting{};

template <typename T>
bool read(std::uintptr_t address, T& value) noexcept {
    SIZE_T length{};
    return address && ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address),
        &value, sizeof(value), &length) && length == sizeof(value);
}

bool executable(const void* address) noexcept {
    MEMORY_BASIC_INFORMATION info{};
    if (!address || !VirtualQuery(address, &info, sizeof(info)) || info.State != MEM_COMMIT) return false;
    return (info.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE |
        PAGE_EXECUTE_WRITECOPY)) != 0;
}

bool write_slot(void** slot, void* value) noexcept {
    DWORD old{};
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) return false;
    InterlockedExchangePointer(slot, value);
    DWORD ignored{};
    VirtualProtect(slot, sizeof(void*), old, &ignored);
    return true;
}

std::string hex(std::uintptr_t value) {
    char buffer[24];
    std::snprintf(buffer, sizeof(buffer), "0x%llX", static_cast<unsigned long long>(value));
    return buffer;
}

// GameInputGamepadButtons to XInput buttons.
constexpr std::pair<std::uint32_t, WORD> kButtonMap[]{
    {0x0001, XINPUT_GAMEPAD_START}, {0x0002, XINPUT_GAMEPAD_BACK},
    {0x0004, XINPUT_GAMEPAD_A}, {0x0008, XINPUT_GAMEPAD_B},
    {0x0010, XINPUT_GAMEPAD_X}, {0x0020, XINPUT_GAMEPAD_Y},
    {0x0040, XINPUT_GAMEPAD_DPAD_UP}, {0x0080, XINPUT_GAMEPAD_DPAD_DOWN},
    {0x0100, XINPUT_GAMEPAD_DPAD_LEFT}, {0x0200, XINPUT_GAMEPAD_DPAD_RIGHT},
    {0x0400, XINPUT_GAMEPAD_LEFT_SHOULDER}, {0x0800, XINPUT_GAMEPAD_RIGHT_SHOULDER},
    {0x1000, XINPUT_GAMEPAD_LEFT_THUMB}, {0x2000, XINPUT_GAMEPAD_RIGHT_THUMB},
};

SHORT to_axis(float value) noexcept {
    if (!(value == value)) return 0;  // NaN
    return static_cast<SHORT>(std::lround(std::clamp(value, -1.0f, 1.0f) * 32767.0f));
}

BYTE to_trigger(float value) noexcept {
    if (!(value == value)) return 0;
    return static_cast<BYTE>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f));
}

XINPUT_GAMEPAD to_xinput(const GamepadState& state) noexcept {
    XINPUT_GAMEPAD pad{};
    for (const auto& [from, to] : kButtonMap)
        if (state.buttons & from) pad.wButtons |= to;
    pad.bLeftTrigger = to_trigger(state.left_trigger);
    pad.bRightTrigger = to_trigger(state.right_trigger);
    pad.sThumbLX = to_axis(state.left_x);
    pad.sThumbLY = to_axis(state.left_y);
    pad.sThumbRX = to_axis(state.right_x);
    pad.sThumbRY = to_axis(state.right_y);
    return pad;
}

struct Sample {
    ULONGLONG tick;
    XINPUT_GAMEPAD pad;
};
constexpr std::size_t kSampleCount = 64;
// Buttons are merged over a frame or two (the game may read more than one reading a frame); a
// longer window made a short tap last long enough for a repeat. The pad counts as present while
// the game read it within the last second (it reads irregularly while loading).
constexpr ULONGLONG kSampleWindowMs = 50;
constexpr ULONGLONG kPresentWindowMs = 1000;
SRWLOCK g_samples_lock = SRWLOCK_INIT;
Sample g_samples[kSampleCount]{};
std::size_t g_next_sample{};
std::atomic<bool> g_logged_first_press{};

void record(const GamepadState& state) noexcept {
    const Sample sample{GetTickCount64(), to_xinput(state)};
    AcquireSRWLockExclusive(&g_samples_lock);
    g_samples[g_next_sample] = sample;
    g_next_sample = (g_next_sample + 1) % kSampleCount;
    ReleaseSRWLockExclusive(&g_samples_lock);
    if (sample.pad.wButtons && !g_logged_first_press.exchange(true, std::memory_order_relaxed)) {
        // Off the game thread's hot path only once; the logger is asynchronous.
        gta6master_log::write("Game pad filter: first pad buttons from the game " +
            hex(state.buttons) + " (GameInput), menu controls follow this pad.");
    }
}

// Takes out of `state` what the game must not see now. Returns whether it changed anything.
bool filter(GamepadState& state) noexcept {
    bool changed = false;
    if (const int mode = g_mode.load(std::memory_order_acquire); mode != Pass) {
        if (mode == UntilReleased &&
            (state.buttons == 0 || GetTickCount64() >= g_release_deadline.load(std::memory_order_relaxed))) {
            int expected = UntilReleased;
            g_mode.compare_exchange_strong(expected, Pass, std::memory_order_acq_rel);
        } else {
            state = GamepadState{};
            changed = true;
        }
    }
    if (GetTickCount64() < g_hold_until.load(std::memory_order_acquire)) {
        GamepadState kept{};
        kept.buttons = state.buttons & kHoldKeepsButtons;
        kept.right_x = state.right_x;
        kept.right_y = state.right_y;
        state = kept;
        changed = true;
    }
    return changed;
}

bool get_gamepad_state_hook(void* reading, GamepadState* state) {
    g_in_flight.fetch_add(1, std::memory_order_acq_rel);
    const auto original = reinterpret_cast<GetGamepadStateFn>(g_original.load(std::memory_order_acquire));
    const bool result = original && original(reading, state);
    if (result && state) {
        record(*state);
        filter(*state);
    }
    g_in_flight.fetch_sub(1, std::memory_order_acq_rel);
    return result;
}

template <typename T>
T field(const std::uint8_t* pad, std::size_t offset) noexcept {
    T value{};
    std::memcpy(&value, pad + offset, sizeof(value));
    return value;
}

GamepadState read_pad(const std::uint8_t* pad) noexcept {
    GamepadState state{};
    const auto bits = field<std::uint32_t>(pad, kPadRawButtonBits);
    for (std::size_t control = 0; control < kPadControlCount; ++control)
        if (bits & (1u << control)) state.buttons |= kPadButtons[control];
    state.left_trigger = field<float>(pad, kPadControls);
    state.right_trigger = field<float>(pad, kPadControls + sizeof(float));
    const auto sticks = field<std::array<float, 4>>(pad, kPadRawSticks);
    state.left_x = sticks[0];
    state.left_y = -sticks[1];
    state.right_x = sticks[2];
    state.right_y = -sticks[3];
    return state;
}

// Lets go of every control of the pad object that `state` does not have any more.
void release_in_pad(std::uint8_t* pad, const GamepadState& state) noexcept {
    std::uint32_t kept = 0;
    for (std::size_t control = 0; control < kPadControlCount; ++control) {
        const bool held = control == 0 ? state.left_trigger != 0 : control == 1 ? state.right_trigger != 0
            : (state.buttons & kPadButtons[control]) != 0;
        if (held) kept |= 1u << control;
        else std::memset(pad + kPadControls + control * sizeof(float), 0, sizeof(float));
    }
    for (const auto offset : {kPadButtonBits, kPadRawButtonBits}) {
        const auto bits = field<std::uint32_t>(pad, offset) & kept;
        std::memcpy(pad + offset, &bits, sizeof(bits));
    }
    constexpr std::size_t stick = 2 * sizeof(float);
    for (const auto offset : {kPadSticks, kPadRawSticks}) {
        if (state.left_x == 0 && state.left_y == 0) std::memset(pad + offset, 0, stick);
        if (state.right_x == 0 && state.right_y == 0) std::memset(pad + offset + stick, 0, stick);
    }
}

std::uintptr_t update_pad_hook(std::uint8_t* pad) {
    g_in_flight.fetch_add(1, std::memory_order_acq_rel);
    const auto original = reinterpret_cast<UpdatePadFn>(g_original.load(std::memory_order_acquire));
    const auto result = original ? original(pad) : 0;
    if (pad && pad[kPadConnected]) {
        auto state = read_pad(pad);
        record(state);
        if (filter(state)) release_in_pad(pad, state);
    }
    g_in_flight.fetch_sub(1, std::memory_order_acq_rel);
    return result;
}

// Puts the stub, with `hook` behind it, into the table slot that holds `original`.
bool patch_slot(void** slot, void* original, void* hook) {
    if (!g_stub) {
        g_stub = static_cast<Stub*>(VirtualAlloc(nullptr, sizeof(Stub), MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        if (!g_stub) {
            gta6master_log::write("Game pad filter: could not allocate the hook stub.");
            return false;
        }
        constexpr std::uint8_t code[8]{0xFF, 0x25, 0x02, 0x00, 0x00, 0x00, 0xCC, 0xCC};
        std::memcpy(g_stub->code, code, sizeof(code));
    }
    g_original.store(original, std::memory_order_release);
    g_stub->target = hook;
    FlushInstructionCache(GetCurrentProcess(), g_stub, sizeof(Stub));
    if (!write_slot(slot, g_stub)) {
        gta6master_log::write("Game pad filter: could not patch the pad's function table.");
        return false;
    }
    g_slot = slot;
    return true;
}

// Whether the runner has put its own code in place of the pad objects' update function.
bool pad_update_replaced(std::uintptr_t image_base) noexcept {
    std::uint8_t first{};
    return read(image_base + kPadUpdate, first) && first == kJump;
}

bool install_native_build(std::uintptr_t image_base) {
    void* original{};
    if (!read(image_base + kPadUpdateSlot, original) || !executable(original) ||
        !patch_slot(reinterpret_cast<void**>(image_base + kPadUpdateSlot), original,
            reinterpret_cast<void*>(&update_pad_hook))) {
        g_gave_up = true;
        gta6master_log::write("Game pad filter: the pad objects could not be hooked; the game keeps reading the controller while the menu is open.");
        return false;
    }
    g_native_build.store(true, std::memory_order_release);
    gta6master_log::write("Game pad filter: the pad objects of Tequila's native build are hooked; the game reads a neutral pad while the menu has focus.");
    return true;
}

// Tequila's native build also turns the keyboard and the mouse into this pad, and goes on doing so while
// the menu is in front, because the menu's window belongs to the same process. What is typed and clicked
// in the menu must not also move through it.
struct HandsOnKeyboard {
    bool keys{}, mouse{};
};

HandsOnKeyboard hands_on_keyboard(ULONGLONG now) noexcept {
    // Longer than the samples are merged, with some time for the game to read the release.
    constexpr ULONGLONG kSettleMs = 200;
    static ULONGLONG key_time{}, mouse_time{};
    static POINT last_cursor{};
    for (int key = VK_LBUTTON; key < 0xFF; ++key) {
        if (key >= VK_GAMEPAD_A && key <= VK_GAMEPAD_RIGHT_THUMBSTICK_LEFT) continue;
        if (!key_down(key)) continue;
        key_time = now;
        break;
    }
    POINT cursor{};
    if (GetCursorPos(&cursor) && (cursor.x != last_cursor.x || cursor.y != last_cursor.y)) {
        last_cursor = cursor;
        mouse_time = now;
    }
    return {now - key_time < kSettleMs, now - mouse_time < kSettleMs};
}

} // namespace

bool installed() noexcept { return g_slot != nullptr; }

bool install(std::uintptr_t image_base) {
    if (g_slot) return true;
    if (g_gave_up || !image_base) return false;
    const auto now = GetTickCount64();
    if (now < g_next_probe) return false;
    g_next_probe = now + 2000;

    std::array<std::uint8_t, kGetGameInputCode.size()> code{};
    if (!read(image_base + kGetGameInput, code) || code != kGetGameInputCode) {
        g_gave_up = true;
        gta6master_log::write("Game pad filter: unexpected GameInput code; the game keeps reading the controller while the menu is open.");
        return false;
    }
    std::uintptr_t game_input{};
    if (!read(image_base + kGameInputGlobal, game_input)) return false;
    if (!game_input) {
        // Not created yet, or never: Tequila's native build does without it.
        return pad_update_replaced(image_base) && install_native_build(image_base);
    }
    std::uintptr_t input_table{};
    GetCurrentReadingFn get_current_reading{};
    if (!read(game_input, input_table) ||
        !read(input_table + kGetCurrentReadingSlot * sizeof(void*), get_current_reading) ||
        !executable(reinterpret_cast<const void*>(get_current_reading))) {
        g_gave_up = true;
        gta6master_log::write("Game pad filter: the game's GameInput object is not readable.");
        return false;
    }

    void* reading{};
    long hr{};
    std::uint32_t fault{};
    if (!fault_guard::guarded([&] {
            hr = get_current_reading(reinterpret_cast<void*>(game_input), kGameInputKindGamepad, nullptr, &reading);
        }, &fault)) {
        g_gave_up = true;
        gta6master_log::write("Game pad filter: GetCurrentReading faulted (" + hex(fault) + ").");
        return false;
    }
    if (hr < 0 || !reading) {
        if (!g_logged_waiting) {
            g_logged_waiting = true;
            gta6master_log::write("Game pad filter: waiting for the first gamepad reading.");
        }
        return false;
    }

    std::uintptr_t reading_table{};
    GetGamepadStateFn original{};
    ReleaseFn release{};
    const bool readable = read(reinterpret_cast<std::uintptr_t>(reading), reading_table) &&
        read(reading_table + kGetGamepadStateSlot * sizeof(void*), original) &&
        read(reading_table + kReleaseSlot * sizeof(void*), release) &&
        executable(reinterpret_cast<const void*>(original)) && executable(reinterpret_cast<const void*>(release));
    if (release && executable(reinterpret_cast<const void*>(release)))
        fault_guard::guarded([&] { release(reading); });
    if (!readable) {
        g_gave_up = true;
        gta6master_log::write("Game pad filter: the gamepad reading table is not readable.");
        return false;
    }

    auto* slot = reinterpret_cast<void**>(reading_table + kGetGamepadStateSlot * sizeof(void*));
    if (!patch_slot(slot, reinterpret_cast<void*>(original), reinterpret_cast<void*>(&get_gamepad_state_hook))) {
        g_gave_up = true;
        return false;
    }
    gta6master_log::write("Game pad filter: GameInput gamepad reading table " + hex(reading_table) +
        " hooked; the game reads a neutral pad while the menu has focus.");
    return true;
}

bool latest(XINPUT_GAMEPAD& pad) noexcept {
    pad = XINPUT_GAMEPAD{};
    if (!g_slot) return false;
    const auto now = GetTickCount64();
    bool present = false;
    const auto keep_larger = [](SHORT& merged, SHORT value) {
        if (std::abs(static_cast<int>(value)) > std::abs(static_cast<int>(merged))) merged = value;
    };
    AcquireSRWLockShared(&g_samples_lock);
    for (const auto& sample : g_samples) {
        if (!sample.tick || now - sample.tick > kPresentWindowMs) continue;
        present = true;
        if (now - sample.tick > kSampleWindowMs) continue;
        pad.wButtons |= sample.pad.wButtons;
        pad.bLeftTrigger = std::max(pad.bLeftTrigger, sample.pad.bLeftTrigger);
        pad.bRightTrigger = std::max(pad.bRightTrigger, sample.pad.bRightTrigger);
        keep_larger(pad.sThumbLX, sample.pad.sThumbLX);
        keep_larger(pad.sThumbLY, sample.pad.sThumbLY);
        keep_larger(pad.sThumbRX, sample.pad.sThumbRX);
        keep_larger(pad.sThumbRY, sample.pad.sThumbRY);
    }
    ReleaseSRWLockShared(&g_samples_lock);
    if (present && g_native_build.load(std::memory_order_acquire) &&
        g_mode.load(std::memory_order_acquire) == Blocked) {
        const auto hands = hands_on_keyboard(now);
        if (hands.keys) pad = XINPUT_GAMEPAD{};
        else if (hands.mouse) pad.sThumbRX = pad.sThumbRY = 0;  // The mouse is the right stick.
    }
    return present;
}

void set_blocked(bool blocked) noexcept {
    if (blocked) {
        g_mode.store(Blocked, std::memory_order_release);
        return;
    }
    if (g_mode.load(std::memory_order_acquire) != Blocked) return;
    g_release_deadline.store(GetTickCount64() + 2000, std::memory_order_relaxed);
    int expected = Blocked;
    g_mode.compare_exchange_strong(expected, UntilReleased, std::memory_order_acq_rel);
}

void hold_movement(bool hold) noexcept {
    g_hold_until.store(hold ? GetTickCount64() + 500 : 0, std::memory_order_release);
}

bool uninstall() {
    g_mode.store(Pass, std::memory_order_release);
    if (!g_slot) return true;
    auto* const original = g_original.load(std::memory_order_acquire);
    // Whoever still calls the stub (the table, or a mod that hooked after the trainer) now goes
    // straight to the function the trainer found in the slot.
    InterlockedExchangePointer(const_cast<void**>(&g_stub->target), original);
    if (*g_slot == g_stub) {
        if (!write_slot(g_slot, original))
            gta6master_log::write("Game pad filter: the table slot could not be restored; the stub passes calls through.");
    } else {
        gta6master_log::write("Game pad filter: another mod hooked the pad after the trainer; its calls now pass straight to the game.");
    }
    g_slot = nullptr;
    // A game thread may have read the slot just before it was restored.
    for (int i = 0; i < 100 && g_in_flight.load(std::memory_order_acquire) != 0; ++i) Sleep(10);
    Sleep(50);
    gta6master_log::write("Game pad filter: removed.");
    return g_in_flight.load(std::memory_order_acquire) == 0;
}

} // namespace pad_filter
