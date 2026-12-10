#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

// Loader self-update from the GitHub releases of dliedke/gta6master-vodka.
namespace updater {

// The release tag this build ships as. Set it to the new tag before building a release (see
// CLAUDE.md). A build that installs a newer tag but still reports an older version here would
// offer the same update again, so the loader skips that tag after such an update.
inline constexpr wchar_t current_version[] = L"2026-12-10.2";
inline constexpr char package_name[] = "gta6master-vodka-x64.zip";

struct Release {
    std::wstring tag;
    std::wstring download_url;
    std::string sha256; // Lowercase hex from the asset's "digest"; empty when GitHub has none.
    std::uint64_t size{};
};

// Tags are dates with an optional same-day counter: 2026-12-09, 2026-12-09.2. Tags that do not
// parse are never newer.
[[nodiscard]] bool is_newer(std::wstring_view candidate, std::wstring_view installed) noexcept;
// Reads the GitHub "latest release" JSON. Empty when the tag or the package asset is missing, or
// when the asset is not hosted under this repository's release downloads.
[[nodiscard]] std::optional<Release> parse_release(std::string_view json);

// The calls below block (network and disk). Run them off the UI thread. `error` gets an English
// detail line for the log on failure.
[[nodiscard]] std::optional<Release> fetch_latest(std::wstring& error);
// Downloads the package, checks its size and SHA-256, and extracts it into a fresh folder under
// %TEMP%. Returns the folder that holds the package files.
[[nodiscard]] std::optional<std::filesystem::path> download(const Release& release, std::wstring& error);
// Moves every file of the extracted package over install_dir. Existing files are renamed to
// backups first (a running exe or a loaded DLL can be renamed but not overwritten), and all
// changes are rolled back if one step fails.
[[nodiscard]] bool install(const std::filesystem::path& package, const std::filesystem::path& install_dir,
    std::wstring& error);
// Deletes backups left by install(). Returns false while some are still in use (retry later).
bool remove_leftovers(const std::filesystem::path& install_dir) noexcept;
// The %TEMP% folder download() works in.
[[nodiscard]] std::filesystem::path work_directory();

} // namespace updater
