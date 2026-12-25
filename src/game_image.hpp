#pragma once

#include <windows.h>

#include <cstdint>
#include <cstring>

// How to recognize the supported game build (Scarlett 1.0.2.1) in memory. The runner maps the image
// into its own process, so it is not always in the module list.
namespace game_image {

inline constexpr DWORD timestamp = 0x6AF783D4;
inline constexpr DWORD size = 0x0B06D000;

// `page` holds the first page of a memory allocation.
inline bool is_game_header(const std::uint8_t (&page)[0x1000]) noexcept {
    IMAGE_DOS_HEADER dos{};
    std::memcpy(&dos, page, sizeof(dos));
    if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 0 ||
        static_cast<std::size_t>(dos.e_lfanew) > sizeof(page) - sizeof(IMAGE_NT_HEADERS64)) return false;
    IMAGE_NT_HEADERS64 nt{};
    std::memcpy(&nt, page + dos.e_lfanew, sizeof(nt));
    return nt.Signature == IMAGE_NT_SIGNATURE && nt.OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC &&
        nt.FileHeader.TimeDateStamp == timestamp && nt.OptionalHeader.SizeOfImage == size;
}

// Whether the process has the game mapped. Takes up to a second in a running game, so not for a UI
// thread. The handle needs PROCESS_QUERY_INFORMATION and PROCESS_VM_READ.
inline bool mapped_in(HANDLE process) noexcept {
    std::uintptr_t address = 0;
    MEMORY_BASIC_INFORMATION region{};
    while (VirtualQueryEx(process, reinterpret_cast<const void*>(address), &region, sizeof(region))) {
        if (region.State == MEM_COMMIT && region.BaseAddress == region.AllocationBase &&
            !(region.Protect & (PAGE_NOACCESS | PAGE_GUARD))) {
            std::uint8_t page[0x1000];
            SIZE_T read{};
            if (ReadProcessMemory(process, region.BaseAddress, page, sizeof(page), &read) &&
                read == sizeof(page) && is_game_header(page)) return true;
        }
        const auto next = reinterpret_cast<std::uintptr_t>(region.BaseAddress) + region.RegionSize;
        if (next <= address) break;
        address = next;
    }
    return false;
}

} // namespace game_image
