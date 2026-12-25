#pragma once

#include <windows.h>
#include <filesystem>
#include <string_view>

// The trainer was called gta6master up to release 2026-12-24. This is everything that still knows
// that name, so that people who update keep their settings, favorites, scripts and locations (see
// CLAUDE.md -> The old name).
namespace legacy_name {

inline constexpr wchar_t loader[] = L"gta6master.exe";
inline constexpr wchar_t cli[] = L"gta6master-cli.exe";
inline constexpr wchar_t dll[] = L"gta6master.dll";

// Copies the settings and data of gta6master the first time gta6trainer runs, and does nothing once
// gta6trainer has its own. The old ones stay as they are: an older version, or the original
// gta6master, may still use them. Call it before anything reads a setting or opens the log.
// True when something was copied.
bool migrate_user_data() noexcept;

// The two halves, on explicit places. True when something was copied.
bool copy_settings(const wchar_t* old_key, const wchar_t* new_key) noexcept;
bool copy_data(const std::filesystem::path& old_folder, const std::filesystem::path& new_folder) noexcept;

// Loaders up to 2026-12-24 only accept an update that has the old file names, and restart
// gta6master.exe after it. That package therefore carries a copy of this loader as gta6master.exe,
// which starts gta6trainer.exe with the same arguments and removes the other two old names, which
// are copies as well. gta6master.exe stays, so that shortcuts to it still work.
// True when the new loader was started and this process should end.
[[nodiscard]] bool hand_over(const std::filesystem::path& self, std::wstring_view arguments) noexcept;

} // namespace legacy_name
