#pragma once

#include <cstddef>
#include <cstdint>

// Writes game code while every other thread is suspended and none of them stands inside the bytes
// that change: its next instruction would be torn by the new ones.
namespace code_patch {

// Null on success, otherwise why not.
const char* write(std::uintptr_t address, const std::uint8_t* bytes, std::size_t size) noexcept;

} // namespace code_patch
