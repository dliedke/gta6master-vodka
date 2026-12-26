#pragma once

#include <windows.h>

#include <cstdint>
#include <cstring>
#include <cwchar>
#include <iterator>

// Whose hook a function of the game starts with, for the few that the trainer hooks together with another mod.
namespace foreign_hook {

// Whether `code` starts with a jump that ends in the module with this file name, such as L"ViceHook.dll". Follows
// what MinHook writes: a near jump to a relay, and from there an absolute one. The code is copied by the system,
// because the jumps lead through memory of others.
inline bool leads_to(const void* code, const wchar_t* module_name) noexcept {
    auto address = reinterpret_cast<std::uintptr_t>(code);
    const auto copy = [](std::uintptr_t from, void* to, std::size_t size) {
        SIZE_T read{};
        return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(from), to, size, &read) && read == size;
    };
    int jumps = 0;
    for (; jumps < 4; ++jumps) {
        std::uint8_t jump[6]{};
        std::int32_t distance{};
        if (!copy(address, jump, sizeof(jump))) return false;
        if (jump[0] == 0xE9) {
            std::memcpy(&distance, jump + 1, sizeof(distance));
            address += 5 + static_cast<std::intptr_t>(distance);
        } else if (jump[0] == 0xFF && jump[1] == 0x25) {
            std::memcpy(&distance, jump + 2, sizeof(distance));
            if (!copy(address + 6 + static_cast<std::intptr_t>(distance), &address, sizeof(address))) return false;
        } else break;
    }
    HMODULE module{};
    wchar_t path[1024]{};
    if (!jumps || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<const wchar_t*>(address), &module)) return false;
    const DWORD length = GetModuleFileNameW(module, path, static_cast<DWORD>(std::size(path)));
    if (!length || length >= std::size(path)) return false;
    const wchar_t* const slash = std::wcsrchr(path, L'\\');
    return _wcsicmp(slash ? slash + 1 : path, module_name) == 0;
}

} // namespace foreign_hook
