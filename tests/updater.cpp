// Offline checks for the loader self-update: tag ordering, release JSON parsing, and installing a
// package over a folder (including rollback when a file cannot be replaced).
#include "updater.hpp"

#include <Windows.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace fs = std::filesystem;

namespace {

int failures = 0;

void expect(bool condition, const char* what) {
    if (!condition) {
        std::printf("FAILED: %s\n", what);
        ++failures;
    }
}

void write_file(const fs::path& path, const std::string& content) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << content;
}

std::string read_file(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

std::size_t backups(const fs::path& folder) {
    std::size_t count = 0;
    for (const auto& entry : fs::recursive_directory_iterator(folder))
        if (entry.path().extension() == L".old") ++count;
    return count;
}

void tags() {
    using updater::is_newer;
    expect(is_newer(L"2026-12-10", L"2026-12-09"), "a later day is newer");
    expect(is_newer(L"2026-12-09.2", L"2026-12-09"), "a same-day counter is newer than the plain tag");
    expect(is_newer(L"2026-12-09.10", L"2026-12-09.9"), "counters compare as numbers");
    expect(is_newer(L"2027-01-01", L"2026-12-31.4"), "a later year is newer");
    expect(!is_newer(L"2026-12-09", L"2026-12-09"), "the same tag is not newer");
    expect(!is_newer(L"2026-12-09", L"2026-12-09.2"), "the plain tag is older than its counter");
    expect(!is_newer(L"v2", L"2026-12-09"), "an unparsable candidate is never newer");
    expect(!is_newer(L"2026-12-10x", L"2026-12-09"), "trailing text is rejected");
    expect(!is_newer(L"2026-12-10.2x", L"2026-12-09"), "trailing text after the counter is rejected");
    expect(!is_newer(L"2026-13-01", L"2026-12-09"), "an invalid month is rejected");
}

void releases() {
    const std::string json = R"({"url":"https://api.github.com/x","tag_name":"2026-12-11","name":"GTAVI Master for vodka 2026-12-11",
        "assets":[{"name":"other.zip","size":5,"digest":"sha256:00","browser_download_url":"https://github.com/dliedke/gta6master-vodka/releases/download/2026-12-11/other.zip"},
        {"url":"https://api.github.com/a","name": "gta6master-vodka-x64.zip","uploader":{"login":"someone","name":"x"},
        "size": 1328759,"digest":"sha256:67A1F6B622A68E767AFA633393DAB8F7A6D4FA65047E8AB30A0B5E6A437AC2BA",
        "browser_download_url":"https://github.com/dliedke/gta6master-vodka/releases/download/2026-12-11/gta6master-vodka-x64.zip"}]})";
    const auto release = updater::parse_release(json);
    expect(release.has_value(), "the release parses");
    if (release) {
        expect(release->tag == L"2026-12-11", "the tag is read");
        expect(release->size == 1328759, "the package size is read");
        expect(release->sha256 == "67a1f6b622a68e767afa633393dab8f7a6d4fa65047e8ab30a0b5e6a437ac2ba",
            "the digest is read and lowercased");
        expect(release->download_url.ends_with(L"/2026-12-11/gta6master-vodka-x64.zip"), "the package URL is chosen");
    }

    const std::string foreign = R"({"tag_name":"2026-12-11","assets":[{"name":"gta6master-vodka-x64.zip","size":1,
        "browser_download_url":"https://example.com/gta6master-vodka-x64.zip"}]})";
    expect(!updater::parse_release(foreign), "a package hosted elsewhere is rejected");
    expect(!updater::parse_release(R"({"tag_name":"2026-12-11","assets":[]})"), "a release without the package is rejected");
    expect(!updater::parse_release(R"({"message":"Not Found"})"), "an error response is rejected");
}

void installs(const fs::path& root) {
    const fs::path target = root / L"install";
    const fs::path package = root / L"package";
    write_file(target / L"gta6master.exe", "old exe");
    write_file(target / L"examples" / L"quick_actions.lua", "old lua");
    write_file(target / L"keep.txt", "user file");
    write_file(package / L"gta6master.exe", "new exe");
    write_file(package / L"examples" / L"quick_actions.lua", "new lua");
    write_file(package / L"examples" / L"added.lua", "added");

    std::wstring error;
    expect(updater::install(package, target, error), "the package installs");
    expect(read_file(target / L"gta6master.exe") == "new exe", "existing files are replaced");
    expect(read_file(target / L"examples" / L"quick_actions.lua") == "new lua", "files in subfolders are replaced");
    expect(read_file(target / L"examples" / L"added.lua") == "added", "new files are added");
    expect(read_file(target / L"keep.txt") == "user file", "files outside the package are kept");
    expect(backups(target) == 2, "replaced files are kept as backups");
    expect(updater::remove_leftovers(target), "backups are removed");
    expect(backups(target) == 0, "no backups remain");

    // A file that cannot be renamed (open without FILE_SHARE_DELETE) stops the install, and the
    // files already replaced are restored.
    write_file(package / L"a.txt", "new a");
    write_file(package / L"z.txt", "new z");
    write_file(target / L"a.txt", "old a");
    write_file(target / L"z.txt", "old z");
    const HANDLE held = CreateFileW((target / L"z.txt").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    expect(held != INVALID_HANDLE_VALUE, "the blocking handle opens");
    expect(!updater::install(package, target, error), "the install fails on a locked file");
    CloseHandle(held);
    expect(read_file(target / L"a.txt") == "old a", "replaced files are rolled back");
    expect(read_file(target / L"z.txt") == "old z", "the locked file is unchanged");
    expect(read_file(target / L"gta6master.exe") == "new exe", "files from the first install stay");
    expect(backups(target) == 0, "a rollback leaves no backups");
}

} // namespace

int main() {
    tags();
    releases();
    wchar_t temp[MAX_PATH + 1]{};
    GetTempPathW(MAX_PATH + 1, temp);
    const fs::path root = fs::path(temp) / (L"gta6master-updater-test-" + std::to_wstring(GetCurrentProcessId()));
    std::error_code ec;
    fs::remove_all(root, ec);
    installs(root);
    fs::remove_all(root, ec);
    if (failures) return 1;
    std::printf("updater: all checks passed\n");
    return 0;
}
