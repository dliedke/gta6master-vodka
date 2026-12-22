#include "native_invoker.hpp"
#include "script_hook.hpp"

#include <Windows.h>

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <thread>

namespace {

using native_invoker::CallContext;
using native_invoker::Handler;

// The start of PLAYER_PED_ID, then code that returns 42 through the context.
constexpr std::array<std::uint8_t, 29> game_code{
    0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x30,  // push rsi; push rdi; push rbx; sub rsp, 0x30
    0x83, 0x79, 0x10, 0x00,                    // cmp dword [rcx + 0x10], 0
    0x48, 0x8B, 0x41, 0x08,                    // mov rax, [rcx + 8]
    0xC7, 0x00, 0x2A, 0x00, 0x00, 0x00,        // mov dword [rax], 42
    0x48, 0x83, 0xC4, 0x30, 0x5B, 0x5F, 0x5E, 0xC3,
};

std::uint8_t* handler{};
int callbacks{};
int foreign_calls{};
Handler foreign_original{};

thread_local std::uintptr_t executing{};
std::uintptr_t current_script() noexcept { return executing; }
void next_script_frame() { script_hook::next_frame(); executing = 0x1000; }
void end_scripts() { executing = 0; }

int call(std::int32_t arguments = 0) {
    CallContext context;
    std::memcpy(reinterpret_cast<std::uint8_t*>(&context) + 0x10, &arguments, sizeof(arguments));
    reinterpret_cast<Handler>(reinterpret_cast<void*>(handler))(&context);
    return context.result<int>();
}

// Noclip's own Native calls run the hooked handler again.
void callback() noexcept {
    ++callbacks;
    call();
}

void foreign_detour(CallContext* context) {
    ++foreign_calls;
    foreign_original(context);
}

std::uint8_t* put_jump(std::uint8_t* at, std::uintptr_t target) {
    constexpr std::array<std::uint8_t, 6> jump{0xFF, 0x25, 0, 0, 0, 0};
    std::memcpy(at, jump.data(), jump.size());
    std::memcpy(at + jump.size(), &target, sizeof(target));
    return at;
}

// What MinHook does for another mod: a relay near the code and a 5-byte jump to it.
void put_foreign_hook(std::uint8_t* relay) {
    put_jump(relay, reinterpret_cast<std::uintptr_t>(&foreign_detour));
    const auto distance = static_cast<std::int32_t>(relay - (handler + 5));
    handler[0] = 0xE9;
    std::memcpy(handler + 1, &distance, sizeof(distance));
}

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            std::fprintf(stderr, "line %d: %s\n", __LINE__, #condition); \
            return 1; \
        } \
    } while (false)

int run() {
    auto* const page = static_cast<std::uint8_t*>(
        VirtualAlloc(nullptr, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    CHECK(page);
    handler = page + 0x80;
    std::memcpy(handler, game_code.data(), game_code.size());
    CHECK(call() == 42);

    // Code that is not the expected one stays as it is.
    handler[2] = 0x90;
    CHECK(!script_hook::install(handler, &callback, &current_script) && handler[0] == 0x56 && !script_hook::installed());
    handler[2] = game_code[2];
    CHECK(!script_hook::install(handler + 1, &callback, &current_script));

    CHECK(script_hook::install(handler, &callback, &current_script) && script_hook::installed());
    CHECK(handler[0] == 0xE9 && std::memcmp(handler + 5, game_code.data() + 5, game_code.size() - 5) == 0);
    CHECK(call() == 42 && callbacks == 0);  // outside the scripts
    next_script_frame();
    CHECK(call(-1) == 42 && callbacks == 0);  // asks for the hash
    CHECK(call() == 42 && callbacks == 1);
    CHECK(call() == 42 && callbacks == 1);  // once a frame
    end_scripts();
    next_script_frame();
    end_scripts();
    CHECK(call() == 42 && callbacks == 1);
    next_script_frame();
    CHECK(call() == 42 && callbacks == 2);
    end_scripts();
    CHECK(script_hook::install(handler, &callback, &current_script));  // already in place

    // Any thread: the script that calls on the most frames, and only that one.
    const auto frame = [](std::initializer_list<std::uintptr_t> scripts) {
        script_hook::next_frame();
        for (const auto script : scripts) std::thread([script] { executing = script; call(); call(); }).join();
    };
    callbacks = 0;
    for (int i = 0; i < 130; ++i) i % 3 ? frame({0x2000}) : frame({0x1000, 0x2000});
    callbacks = 0;
    for (int i = 0; i < 30; ++i) i % 3 ? frame({0x2000}) : frame({0x1000, 0x2000});
    CHECK(callbacks == 30);
    // It ends: another one takes over soon.
    callbacks = 0;
    for (int i = 0; i < 30; ++i) frame({0x1000});
    CHECK(callbacks >= 10 && callbacks < 30);
    callbacks = 2;

    script_hook::remove();
    CHECK(script_hook::idle() && !script_hook::installed());
    CHECK(std::memcmp(handler, game_code.data(), game_code.size()) == 0);
    next_script_frame();
    CHECK(call() == 42 && callbacks == 2);

    // Another mod was there first: both run, and its jump is back afterwards.
    put_jump(page + 0x207, reinterpret_cast<std::uintptr_t>(handler + 7));
    std::memcpy(page + 0x200, game_code.data(), 7);
    foreign_original = reinterpret_cast<Handler>(reinterpret_cast<void*>(page + 0x200));
    put_foreign_hook(page + 0x240);
    std::array<std::uint8_t, 8> with_foreign{};
    std::memcpy(with_foreign.data(), handler, with_foreign.size());
    CHECK(call() == 42 && foreign_calls == 1);
    CHECK(script_hook::install(handler, &callback, &current_script));
    CHECK(std::memcmp(handler, with_foreign.data(), 5) != 0);
    next_script_frame();
    CHECK(call() == 42 && callbacks == 3 && foreign_calls == 3);  // the callback calls it once more
    end_scripts();
    script_hook::remove();
    CHECK(std::memcmp(handler, with_foreign.data(), with_foreign.size()) == 0);
    CHECK(call() == 42 && foreign_calls == 4);

    // It leaves while the trainer's jump is there and writes the game's code back: hooked again.
    CHECK(script_hook::install(handler, &callback, &current_script));
    std::memcpy(handler, game_code.data(), 5);
    CHECK(call() == 42 && foreign_calls == 4);
    CHECK(script_hook::install(handler, &callback, &current_script) && handler[0] == 0xE9);
    next_script_frame();
    CHECK(call() == 42 && callbacks == 4 && foreign_calls == 4);
    end_scripts();

    // Another mod hooks on top of the trainer: its jump stays and leads on to the game's code.
    std::int32_t distance{};
    std::memcpy(&distance, handler + 1, sizeof(distance));
    foreign_original = reinterpret_cast<Handler>(reinterpret_cast<void*>(
        put_jump(page + 0x280, reinterpret_cast<std::uintptr_t>(handler + 5) + distance)));
    put_foreign_hook(page + 0x240);
    std::memcpy(with_foreign.data(), handler, with_foreign.size());
    next_script_frame();
    CHECK(call() == 42 && callbacks == 5 && foreign_calls == 6);
    end_scripts();
    script_hook::remove();
    CHECK(std::memcmp(handler, with_foreign.data(), with_foreign.size()) == 0);
    next_script_frame();
    CHECK(call() == 42 && callbacks == 5 && foreign_calls == 7);
    end_scripts();
    CHECK(script_hook::install(handler, &callback, &current_script));  // the way in is still there
    CHECK(std::memcmp(handler, with_foreign.data(), with_foreign.size()) == 0);
    next_script_frame();
    CHECK(call() == 42 && callbacks == 6);
    end_scripts();
    script_hook::remove();
    CHECK(script_hook::idle());
    std::puts("script_hook tests passed");
    return 0;
}

} // namespace

int main() { return run(); }
