#pragma once

#include <windows.h>

#include <cstdint>
#include <cstring>

// How to recognize the supported game build (Scarlett 1.0.2.1) in memory. The runner maps the image
// into its own process, so it is not always in the module list. Tequila's native PC renderer runs a
// Windows build of the same image instead, made on the player's PC: every section of the game is at its
// address, Tequila's own sections come after them, and only SizeOfImage tells the two apart.
namespace game_image {

inline constexpr DWORD timestamp = 0x6AF783D4;
inline constexpr DWORD size = 0x0B06D000;
inline constexpr DWORD native_build_adds = 0x01000000;  // At most; it was 0x6000 in Tequila 0.7.

inline bool is_native_build(DWORD image_size) noexcept { return image_size > size; }

// `page` holds the first page of a memory allocation. Returns the game's SizeOfImage, 0 when it is not
// the game.
inline DWORD size_in_header(const std::uint8_t (&page)[0x1000]) noexcept {
    IMAGE_DOS_HEADER dos{};
    std::memcpy(&dos, page, sizeof(dos));
    if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 0 ||
        static_cast<std::size_t>(dos.e_lfanew) > sizeof(page) - sizeof(IMAGE_NT_HEADERS64)) return 0;
    IMAGE_NT_HEADERS64 nt{};
    std::memcpy(&nt, page + dos.e_lfanew, sizeof(nt));
    const DWORD image_size = nt.OptionalHeader.SizeOfImage;
    return nt.Signature == IMAGE_NT_SIGNATURE && nt.OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC &&
        nt.FileHeader.TimeDateStamp == timestamp && image_size >= size && image_size - size <= native_build_adds
        ? image_size : 0;
}

// The same for the image at `base`, 0 when nothing can be read there. The header is copied by the system,
// also from the own process: another thread can free the memory at any time, and reading it directly
// then crashed the game.
inline DWORD size_at(HANDLE process, const void* base) noexcept {
    std::uint8_t page[0x1000];
    SIZE_T read{};
    return ReadProcessMemory(process, base, page, sizeof(page), &read) && read == sizeof(page)
        ? size_in_header(page) : 0;
}

// Whether the process has the game mapped. Takes up to a second in a running game, so not for a UI
// thread. The handle needs PROCESS_QUERY_INFORMATION and PROCESS_VM_READ.
inline bool mapped_in(HANDLE process) noexcept {
    std::uintptr_t address = 0;
    MEMORY_BASIC_INFORMATION region{};
    while (VirtualQueryEx(process, reinterpret_cast<const void*>(address), &region, sizeof(region))) {
        if (region.State == MEM_COMMIT && region.BaseAddress == region.AllocationBase &&
            !(region.Protect & (PAGE_NOACCESS | PAGE_GUARD)) && size_at(process, region.BaseAddress)) return true;
        const auto next = reinterpret_cast<std::uintptr_t>(region.BaseAddress) + region.RegionSize;
        if (next <= address) break;
        address = next;
    }
    return false;
}

} // namespace game_image
