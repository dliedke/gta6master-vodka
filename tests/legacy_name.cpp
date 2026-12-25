// Checks what still knows the trainer's old name, gta6master: the one-time copy of settings and data,
// and gta6master.exe handing over to gta6trainer.exe after an update. For the second, this program
// copies itself under both names: as gta6master.exe it hands over, as gta6trainer.exe it writes down
// the arguments it got.
#include "legacy_name.hpp"

#include <windows.h>
#include <shellapi.h>

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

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

fs::path own_path() {
    std::wstring path(32768, L'\0');
    path.resize(GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size())));
    return path;
}

std::vector<std::wstring> own_arguments() {
    std::vector<std::wstring> result;
    int count{};
    if (LPWSTR* arguments = CommandLineToArgvW(GetCommandLineW(), &count)) {
        for (int i = 1; i < count; ++i) result.emplace_back(arguments[i]);
        LocalFree(arguments);
    }
    return result;
}

void data(const fs::path& root) {
    const fs::path old_folder = root / L"gta6master";
    const fs::path new_folder = root / L"gta6trainer";
    expect(!legacy_name::copy_data(old_folder, new_folder), "without the old folder nothing is copied");
    expect(!fs::exists(new_folder), "and no folder is made");

    write_file(old_folder / L"locations.txt", "places");
    write_file(old_folder / L"scripts" / L"mine.lua", "script");
    write_file(old_folder / L"scripts" / L"lib" / L"part.lua", "part");
    write_file(old_folder / L"logs" / L"gta6master-1.log", "log");
    write_file(root / L"gta6trainer.migrating" / L"locations.txt", "half a copy");
    expect(legacy_name::copy_data(old_folder, new_folder), "the old data is copied");
    expect(read_file(new_folder / L"locations.txt") == "places", "the saved locations are there");
    expect(read_file(new_folder / L"scripts" / L"mine.lua") == "script", "the scripts are there");
    expect(read_file(new_folder / L"scripts" / L"lib" / L"part.lua") == "part", "and their subfolders");
    expect(!fs::exists(new_folder / L"logs"), "the logs stay behind");
    expect(read_file(old_folder / L"scripts" / L"mine.lua") == "script", "the old data stays");
    expect(!fs::exists(root / L"gta6trainer.migrating"), "no half copy remains");

    write_file(new_folder / L"locations.txt", "newer places");
    expect(!legacy_name::copy_data(old_folder, new_folder), "it is copied only once");
    expect(read_file(new_folder / L"locations.txt") == "newer places", "newer data is not overwritten");
}

DWORD number(const std::wstring& key, const wchar_t* name) {
    DWORD value{};
    DWORD size = sizeof(value);
    RegGetValueW(HKEY_CURRENT_USER, key.c_str(), name, RRF_RT_REG_DWORD, nullptr, &value, &size);
    return value;
}

void set_number(const std::wstring& key, const wchar_t* name, DWORD value) {
    RegSetKeyValueW(HKEY_CURRENT_USER, key.c_str(), name, REG_DWORD, &value, sizeof(value));
}

void settings() {
    // Not the trainer's own keys: the test also runs on PCs where it is installed.
    const std::wstring base = L"Software\\gta6trainer-test-" + std::to_wstring(GetCurrentProcessId());
    const std::wstring old_key = base + L"\\old";
    const std::wstring new_key = base + L"\\new";
    expect(!legacy_name::copy_settings(old_key.c_str(), new_key.c_str()), "without old settings nothing is copied");
    HKEY key{};
    expect(RegOpenKeyExW(HKEY_CURRENT_USER, new_key.c_str(), 0, KEY_READ, &key) != ERROR_SUCCESS, "and no key is made");
    if (key) RegCloseKey(key);

    set_number(old_key, L"MenuOpacity", 70);
    constexpr wchar_t favorites[] = L"god_mode,noclip";
    RegSetKeyValueW(HKEY_CURRENT_USER, old_key.c_str(), L"Favorites", REG_SZ, favorites, sizeof(favorites));
    expect(legacy_name::copy_settings(old_key.c_str(), new_key.c_str()), "the old settings are copied");
    expect(number(new_key, L"MenuOpacity") == 70, "numbers are copied");
    wchar_t text[64]{};
    DWORD size = sizeof(text);
    RegGetValueW(HKEY_CURRENT_USER, new_key.c_str(), L"Favorites", RRF_RT_REG_SZ, nullptr, text, &size);
    expect(std::wstring(text) == favorites, "texts are copied");
    expect(number(old_key, L"MenuOpacity") == 70, "the old settings stay");

    set_number(new_key, L"MenuOpacity", 90);
    expect(!legacy_name::copy_settings(old_key.c_str(), new_key.c_str()), "they are copied only once");
    expect(number(new_key, L"MenuOpacity") == 90, "newer settings are not overwritten");
    RegDeleteTreeW(HKEY_CURRENT_USER, base.c_str());
}

void hands_over(const fs::path& root) {
    const fs::path folder = root / L"in stall"; // With a space, as in Program Files.
    fs::create_directories(folder);
    const fs::path old_loader = folder / L"gta6master.exe";
    const fs::path new_loader = folder / L"gta6trainer.exe";
    expect(!legacy_name::hand_over(new_loader, L""), "gta6trainer.exe itself just runs");
    expect(!legacy_name::hand_over(old_loader, L""), "alone, gta6master.exe just runs");

    fs::copy_file(own_path(), old_loader);
    fs::copy_file(own_path(), new_loader);
    write_file(folder / L"gta6master.dll", "copy");
    write_file(folder / L"gta6master-cli.exe", "copy");
    write_file(folder / L"gta6trainer.dll", "dll");
    std::wstring command = L"\"" + old_loader.wstring() + L"\" --updated 2027-01-02";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    const BOOL started = CreateProcessW(old_loader.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr,
        nullptr, &startup, &process);
    expect(started != FALSE, "gta6master.exe starts");
    if (!started) return;
    expect(WaitForSingleObject(process.hProcess, 20000) == WAIT_OBJECT_0, "gta6master.exe ends");
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    const fs::path result = folder / L"arguments.txt";
    for (int attempt = 0; attempt < 200 && !fs::exists(result); ++attempt) Sleep(50);
    expect(read_file(result) == "--updated\n2027-01-02\n", "gta6trainer.exe gets the same arguments");
    expect(!fs::exists(folder / L"gta6master.dll") && !fs::exists(folder / L"gta6master-cli.exe"),
        "the other old names are removed");
    expect(fs::exists(old_loader), "gta6master.exe stays for shortcuts");
    expect(fs::exists(folder / L"gta6trainer.dll"), "the new files stay");
    Sleep(200); // gta6trainer.exe may still be ending, and the folder is deleted next.
}

} // namespace

int main() {
    const auto self = own_path();
    if (self.filename() == L"gta6master.exe") {
        std::wstring arguments;
        for (const auto& argument : own_arguments()) arguments += (arguments.empty() ? L"" : L" ") + argument;
        return legacy_name::hand_over(self, arguments) ? 0 : 1;
    }
    if (self.filename() == L"gta6trainer.exe") {
        std::string lines;
        for (const auto& argument : own_arguments()) lines += fs::path(argument).string() + "\n";
        write_file(self.parent_path() / L"arguments.tmp", lines);
        fs::rename(self.parent_path() / L"arguments.tmp", self.parent_path() / L"arguments.txt");
        return 0;
    }
    wchar_t temp[MAX_PATH + 1]{};
    GetTempPathW(MAX_PATH + 1, temp);
    const fs::path root = fs::path(temp) / (L"gta6trainer-legacy-test-" + std::to_wstring(GetCurrentProcessId()));
    std::error_code ec;
    fs::remove_all(root, ec);
    data(root);
    settings();
    hands_over(root);
    fs::remove_all(root, ec);
    if (failures) return 1;
    std::printf("legacy_name: all checks passed\n");
    return 0;
}
