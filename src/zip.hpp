#pragma once

#include <filesystem>
#include <string>
#include <string_view>

// Unpacks the update package in this process, without a helper program.
namespace zip {

// Writes every file of the ZIP in `archive` (its bytes) below `destination`. Knows stored and deflated
// entries, which is what release packages have; anything else (ZIP64, encryption) is an error, and so is
// a name that leaves `destination` or a file whose size or CRC-32 does not match.
[[nodiscard]] bool extract(std::string_view archive, const std::filesystem::path& destination, std::wstring& error);

} // namespace zip
