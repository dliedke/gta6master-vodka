#include "script_hook.hpp"

#include "code_patch.hpp"
#include "native_invoker.hpp"

#include <Windows.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace script_hook {
namespace {

using native_invoker::CallContext;
using native_invoker::Handler;

// The start of PLAYER_PED_ID in Scarlett 1.0.2.1 (RVA 0x4504480): push rsi; push rdi; push rbx;
// sub rsp, 0x30. None of it depends on where it runs. The byte after it belongs to the next
// instruction and is only there to make the eight that are written at once.
constexpr std::size_t kPrologue = 7;
constexpr std::array<std::uint8_t, 8> kEntryBytes{0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x83};
constexpr std::uint8_t kJump = 0xE9;  // jmp rel32: another mod's hook
constexpr std::size_t kJumpSize = 5;

// The page near the game's code. `entry` is what the handler's jump leads to, for good.
struct Page {
    std::uint8_t entry[8];       // jmp [rip + 2]; int3; int3
    void* volatile target;       // the detour, or `original` once the hook is out
    std::uint8_t original[32];   // the replaced instructions and a jump back
};
static_assert(offsetof(Page, target) == 8 && offsetof(Page, original) == 16);

Page* g_page{};
std::uint8_t* g_handler{};
std::uint64_t g_ours{};      // the handler's first eight bytes with the jump in them
std::uint64_t g_previous{};  // and before
bool g_linked{};             // the jump is there, or in the hook someone put on top of it
std::atomic<bool> g_installed{};
std::atomic<Callback> g_callback{};
std::atomic<long> g_active{};
std::atomic<unsigned long long> g_calls{};
std::atomic<unsigned long long> g_script_calls{};
std::atomic<CurrentScript> g_current_script{};
std::atomic<std::uint32_t> g_frame{1};
std::atomic<bool> g_in_callback{};

// Which script runs the callback. The first one that calls gets it at once; after that, every
// kWindow frames, the one that called on the most frames, without changing for a small difference.
struct Caller {
    std::uintptr_t script{};
    std::uint32_t last_frame{}, frames{};
};
constexpr std::uint32_t kWindow = 60;
constexpr std::uint32_t kGone = 15;  // frames without a call from the chosen script
SRWLOCK g_callers_lock = SRWLOCK_INIT;
Caller g_callers[32]{};
std::uintptr_t g_chosen{};
std::uint32_t g_chosen_frame{};
std::uint32_t g_window_start{};

bool turn_of(std::uintptr_t script) noexcept {
    const auto frame = g_frame.load(std::memory_order_acquire);
    AcquireSRWLockExclusive(&g_callers_lock);
    if (frame - g_window_start >= kWindow) {
        std::uint32_t most{}, chosen{};
        std::uintptr_t best{};
        for (auto& caller : g_callers) {
            if (caller.script && caller.script == g_chosen) chosen = caller.frames;
            if (caller.frames > most) {
                most = caller.frames;
                best = caller.script;
            }
            if (!caller.frames) caller = {};
            caller.frames = 0;
        }
        if (best && chosen * 5 < most * 4) {
            g_chosen = best;
            g_chosen_frame = frame;
        }
        g_window_start = frame;
    }
    Caller* mine{};
    for (auto& caller : g_callers) {
        if (caller.script == script) { mine = &caller; break; }
        if (!caller.script && !mine) mine = &caller;
    }
    bool turn = false;
    if (mine && (mine->script != script || mine->last_frame != frame)) {
        if (mine->script != script) *mine = {script, 0, 0};
        mine->last_frame = frame;
        ++mine->frames;
        if (!g_chosen || (script != g_chosen && frame - g_chosen_frame > kGone)) g_chosen = script;
        turn = script == g_chosen && frame != g_chosen_frame;
        if (turn) g_chosen_frame = frame;
    }
    ReleaseSRWLockExclusive(&g_callers_lock);
    return turn;
}

void detour(CallContext* context) {
    g_active.fetch_add(1, std::memory_order_acq_rel);
    g_calls.fetch_add(1, std::memory_order_relaxed);
    // A negative count asks for the Native's hash instead of calling it.
    const bool call = context->argument_count() >= 0;
    reinterpret_cast<Handler>(reinterpret_cast<void*>(g_page->original))(context);
    const auto current_script = g_current_script.load(std::memory_order_acquire);
    const auto callback = g_callback.load(std::memory_order_acquire);
    // The callback's own calls of this Native come here too, and so may another thread's.
    if (call && callback && current_script && !g_in_callback.load(std::memory_order_acquire)) {
        if (const auto script = current_script()) {
            g_script_calls.fetch_add(1, std::memory_order_relaxed);
            if (turn_of(script) && !g_in_callback.exchange(true, std::memory_order_acq_rel)) {
                callback();
                g_in_callback.store(false, std::memory_order_release);
            }
        }
    }
    g_active.fetch_sub(1, std::memory_order_acq_rel);
}

std::uint64_t read_head() noexcept {
    std::uint64_t head{};
    std::memcpy(&head, g_handler, sizeof(head));
    return head;
}

bool write_head(std::uint64_t head) noexcept {
    return !code_patch::write(reinterpret_cast<std::uintptr_t>(g_handler),
        reinterpret_cast<const std::uint8_t*>(&head), sizeof(head));
}

bool fits_rel32(std::uintptr_t from, std::uintptr_t to) noexcept {
    const auto distance = static_cast<std::int64_t>(to) - static_cast<std::int64_t>(from + kJumpSize);
    return distance >= INT32_MIN && distance <= INT32_MAX;
}

Page* allocate_page(std::uintptr_t near_address) noexcept {
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const std::uintptr_t step = info.dwAllocationGranularity;
    const auto lowest = reinterpret_cast<std::uintptr_t>(info.lpMinimumApplicationAddress);
    auto at = near_address / step * step;
    while (at > lowest + step && fits_rel32(near_address, at - step)) {
        at -= step;
        MEMORY_BASIC_INFORMATION region{};
        if (!VirtualQuery(reinterpret_cast<const void*>(at), &region, sizeof(region))) return nullptr;
        if (region.State != MEM_FREE) {
            at = reinterpret_cast<std::uintptr_t>(region.AllocationBase);
            continue;
        }
        if (auto* page = VirtualAlloc(reinterpret_cast<void*>(at), sizeof(Page), MEM_COMMIT | MEM_RESERVE,
                PAGE_EXECUTE_READWRITE)) return static_cast<Page*>(page);
    }
    return nullptr;
}

std::size_t put_jump(std::uint8_t* out, std::uintptr_t target) noexcept {
    constexpr std::array<std::uint8_t, 6> jump{0xFF, 0x25, 0, 0, 0, 0};  // jmp [rip]
    std::memcpy(out, jump.data(), jump.size());
    std::memcpy(out + jump.size(), &target, sizeof(target));
    return jump.size() + sizeof(target);
}

} // namespace

bool install(void* handler, Callback callback, CurrentScript current_script) {
    if (!handler || !callback || !current_script || reinterpret_cast<std::uintptr_t>(handler) % 8 != 0 ||
        (g_handler && g_handler != handler)) return false;
    g_handler = static_cast<std::uint8_t*>(handler);
    g_current_script.store(current_script, std::memory_order_release);
    g_callback.store(callback, std::memory_order_release);
    const auto head = read_head();
    std::uint64_t pristine{};
    std::memcpy(&pristine, kEntryBytes.data(), sizeof(pristine));
    const bool jump = *g_handler == kJump;
    if (g_linked) {
        // Still there, or below another mod's hook that was put on top of it. Only the game's own
        // code means someone took it out.
        if (head != pristine) {
            g_page->target = reinterpret_cast<void*>(&detour);
            g_installed.store(true, std::memory_order_release);
            return true;
        }
        g_linked = false;
        g_installed.store(false, std::memory_order_release);
    }
    if (head != pristine && !jump) return false;

    const auto address = reinterpret_cast<std::uintptr_t>(g_handler);
    if (!g_page) {
        g_page = allocate_page(address);
        if (!g_page) return false;
        constexpr std::uint8_t entry[8]{0xFF, 0x25, 0x02, 0x00, 0x00, 0x00, 0xCC, 0xCC};
        std::memcpy(g_page->entry, entry, sizeof(entry));
    }
    if (jump) {
        std::int32_t distance{};
        std::memcpy(&distance, g_handler + 1, sizeof(distance));
        put_jump(g_page->original, address + kJumpSize + static_cast<std::intptr_t>(distance));
    } else {
        std::memcpy(g_page->original, kEntryBytes.data(), kPrologue);
        put_jump(g_page->original + kPrologue, address + kPrologue);
    }
    g_page->target = reinterpret_cast<void*>(&detour);
    FlushInstructionCache(GetCurrentProcess(), g_page, sizeof(Page));

    std::uint8_t patched[8];
    std::memcpy(patched, &head, sizeof(patched));
    patched[0] = kJump;
    const auto distance = static_cast<std::int32_t>(static_cast<std::int64_t>(
        reinterpret_cast<std::uintptr_t>(g_page->entry)) - static_cast<std::int64_t>(address + kJumpSize));
    std::memcpy(patched + 1, &distance, sizeof(distance));
    std::memcpy(&g_ours, patched, sizeof(g_ours));
    g_previous = head;
    if (!write_head(g_ours)) return false;
    g_linked = true;
    g_installed.store(true, std::memory_order_release);
    return true;
}

void next_frame() noexcept { g_frame.fetch_add(1, std::memory_order_acq_rel); }

bool installed() noexcept { return g_installed.load(std::memory_order_acquire); }

unsigned long long calls() noexcept { return g_calls.load(std::memory_order_relaxed); }
unsigned long long script_calls() noexcept { return g_script_calls.load(std::memory_order_relaxed); }

void remove() noexcept {
    g_callback.store(nullptr, std::memory_order_release);
    g_installed.store(false, std::memory_order_release);
    if (!g_page) return;
    InterlockedExchangePointer(const_cast<void**>(&g_page->target), g_page->original);
    // Someone else's bytes stay as they are: they lead here and on to the previous function.
    if (g_linked && read_head() == g_ours && write_head(g_previous)) g_linked = false;
}

bool idle() noexcept { return g_active.load(std::memory_order_acquire) == 0; }

} // namespace script_hook
