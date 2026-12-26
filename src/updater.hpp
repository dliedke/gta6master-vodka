#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Loader self-update from the GitHub releases of dliedke/gta6trainer, or from the copy of
// them on git.gtahub.st when GitHub does not answer.
namespace updater {

// The release tag this build ships as. Set it to the new tag before building a release (see
// CLAUDE.md). A build that installs a newer tag but still reports an older version here would
// offer the same update again, so the loader skips that tag after such an update.
inline constexpr wchar_t current_version[] = L"2026-12-26.2";
// What players see instead of the tag: the window title, the update prompt, the file details and
// the release's title, which must end with it. tools/release.ps1 -Prepare raises it together with
// the tag. The tag stays a date, because loaders up to 2026-12-25.5 ignore any other tag.
inline constexpr wchar_t version_name[] = L"v0.4";
inline constexpr char package_name[] = "gta6trainer-x64.zip";

enum class Source { GitHub, Mirror };

struct Release {
    std::wstring tag;
    std::wstring name; // For the player: the "v0.3" at the end of the release's title, or else the tag.
    std::wstring download_url;
    std::string sha256; // Lowercase hex from the asset's "digest"; empty when there is none (the mirror has none).
    std::uint64_t size{};
    // Short lines from the "What's new" section of the release notes, for the update prompt.
    // Empty when the notes have no such section.
    std::vector<std::wstring> highlights;
};

// Tags are dates with an optional same-day counter: 2026-12-09, 2026-12-09.2. A tag like v0.3 is
// understood too and newer than every date, so that the tags can change once players have this
// loader. Tags that do not parse are never newer.
[[nodiscard]] bool is_newer(std::wstring_view candidate, std::wstring_view installed) noexcept;
// Reads the "latest release" JSON of GitHub or of the mirror (Forgejo writes the same fields).
// Empty when the tag or the package asset is missing, or when the asset is not hosted under this
// repository's release downloads on that same source.
[[nodiscard]] std::optional<Release> parse_release(std::string_view json, Source source = Source::GitHub);
// The same package on the mirror; empty for anything but a GitHub release download of this repository.
[[nodiscard]] std::wstring mirror_url(std::wstring_view github_url);

// Checks the signature tools/sign-package.ps1 made for a release: the content of its .sig file (hex)
// against the tag, the package's SHA-256 (lowercase hex) and the public key in updater.cpp.
[[nodiscard]] bool signature_valid(std::wstring_view tag, std::string_view sha256_hex, std::string_view signature);

// Picks the top-level bullets of the "What's new" section of Markdown release notes and shortens
// each one to its bold lead (plus a parenthesis right after it, such as "(World tab)"), or else
// to its first sentence, without Markdown. Returns at most `limit` lines; when there are more, the
// last line is "…".
[[nodiscard]] std::vector<std::wstring> highlights(std::string_view notes, std::size_t limit = 6);

// The calls below block (network and disk). Run them off the UI thread. `error` gets an English
// detail line for the log on failure.
// Asks GitHub, then the mirror when GitHub cannot be reached or answers with an error.
[[nodiscard]] std::optional<Release> fetch_latest(std::wstring& error);
// Downloads the package (from the mirror when GitHub's download fails; it must still match the size
// and SHA-256 GitHub listed), checks its size and SHA-256, and extracts it into a fresh folder under
// %TEMP%. A package from the mirror without a SHA-256 from GitHub needs a valid signature. Returns the folder that holds the package files.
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
