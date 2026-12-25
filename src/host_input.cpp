#include "host_input.hpp"

#include "logger.hpp"

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace host_input {
namespace {

using ForegroundFn = HWND(WINAPI*)();

ForegroundFn g_original{};
std::atomic<HWND> g_menu{};
std::atomic<long> g_in_flight{};
std::vector<void**> g_slots;

HWND WINAPI foreground_hook() {
    g_in_flight.fetch_add(1, std::memory_order_acq_rel);
    HWND foreground = g_original();
    if (foreground && foreground == g_menu.load(std::memory_order_acquire)) foreground = nullptr;
    g_in_flight.fetch_sub(1, std::memory_order_acq_rel);
    return foreground;
}

bool write_slot(void** slot, void* value) {
    DWORD old{};
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) return false;
    InterlockedExchangePointer(slot, value);
    DWORD ignored{};
    VirtualProtect(slot, sizeof(void*), old, &ignored);
    return true;
}

// Every import slot of `module` that currently holds `target`, whichever
// import descriptor (user32.dll, USER32.dll, ...) it belongs to.
std::vector<void**> find_slots(HMODULE module, void* target) {
    std::vector<void**> slots;
    const auto base = reinterpret_cast<std::uint8_t*>(module);
    const auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return slots;
    const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return slots;
    const auto& directory = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!directory.VirtualAddress || !directory.Size) return slots;
    for (auto descriptor = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + directory.VirtualAddress);
         descriptor->Name; ++descriptor) {
        if (!descriptor->FirstThunk) continue;
        for (auto thunk = reinterpret_cast<IMAGE_THUNK_DATA64*>(base + descriptor->FirstThunk);
             thunk->u1.Function; ++thunk) {
            if (reinterpret_cast<void*>(thunk->u1.Function) == target)
                slots.push_back(reinterpret_cast<void**>(&thunk->u1.Function));
        }
    }
    return slots;
}

} // namespace

bool install(HWND menu_window) {
    if (!g_slots.empty()) return true;
    const HMODULE user32 = GetModuleHandleW(L"user32.dll");
    const auto real = user32 ? reinterpret_cast<void*>(GetProcAddress(user32, "GetForegroundWindow")) : nullptr;
    const HMODULE host = GetModuleHandleW(nullptr);
    if (!real || !host) return false;
    g_original = reinterpret_cast<ForegroundFn>(real);
    g_menu.store(menu_window, std::memory_order_release);
    for (void** slot : find_slots(host, real)) {
        if (write_slot(slot, reinterpret_cast<void*>(&foreground_hook))) g_slots.push_back(slot);
    }
    gta6trainer_log::write("Host foreground filter: " + std::to_string(g_slots.size()) + " import slot(s) patched.");
    return !g_slots.empty();
}

bool uninstall() {
    if (g_slots.empty()) return true;
    bool restored = true;
    for (void** slot : g_slots) restored = write_slot(slot, reinterpret_cast<void*>(g_original)) && restored;
    g_slots.clear();
    g_menu.store(nullptr, std::memory_order_release);
    if (!restored) {
        gta6trainer_log::write("Host foreground filter: an import slot could not be restored.");
        return false;
    }
    // A host thread may have read the slot just before it was restored.
    for (int i = 0; i < 100 && g_in_flight.load(std::memory_order_acquire) != 0; ++i) Sleep(10);
    Sleep(50);
    return g_in_flight.load(std::memory_order_acquire) == 0;
}

} // namespace host_input
