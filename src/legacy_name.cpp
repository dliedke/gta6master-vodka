#include "legacy_name.hpp"

#include <string>
#include <system_error>

namespace legacy_name {
namespace {

namespace fs = std::filesystem;

constexpr wchar_t old_settings[] = L"Software\\gta6master";
constexpr wchar_t new_settings[] = L"Software\\gta6trainer";
constexpr wchar_t old_folder_name[] = L"gta6master";
constexpr wchar_t new_folder_name[] = L"gta6trainer";
constexpr wchar_t new_loader[] = L"gta6trainer.exe";

fs::path local_app_data() {
    const DWORD size = GetEnvironmentVariableW(L"LOCALAPPDATA", nullptr, 0);
    if (!size || size > 32768) return {};
    std::wstring folder(size, L'\0');
    const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", folder.data(), size);
    if (!length || length >= size) return {};
    folder.resize(length);
    return folder;
}

} // namespace

bool copy_settings(const wchar_t* old_key, const wchar_t* new_key) noexcept {
    HKEY source{};
    if (RegOpenKeyExW(HKEY_CURRENT_USER, old_key, 0, KEY_READ, &source) != ERROR_SUCCESS) return false;
    HKEY target{};
    DWORD disposition{};
    bool copied = false;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, new_key, 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &target,
            &disposition) == ERROR_SUCCESS) {
        if (disposition == REG_CREATED_NEW_KEY) copied = RegCopyTreeW(source, nullptr, target) == ERROR_SUCCESS;
        RegCloseKey(target);
        // Half a copy would count as gta6trainer's own settings; without the key the next start tries again.
        if (disposition == REG_CREATED_NEW_KEY && !copied) RegDeleteTreeW(HKEY_CURRENT_USER, new_key);
    }
    RegCloseKey(source);
    return copied;
}

bool copy_data(const fs::path& old_folder, const fs::path& new_folder) noexcept {
    try {
        std::error_code error;
        if (fs::exists(new_folder, error) || error || !fs::is_directory(old_folder, error)) return false;
        // Under another name first, so that a copy that was cut short never counts as the real folder.
        const fs::path staging = new_folder.wstring() + L".migrating";
        fs::remove_all(staging, error);
        fs::create_directories(staging, error);
        if (error) return false;
        // The logs stay behind: they belong to the version that wrote them.
        for (const auto* name : {L"scripts", L"locations.txt"}) {
            if (!fs::exists(old_folder / name, error)) continue;
            fs::copy(old_folder / name, staging / name, fs::copy_options::recursive, error);
            if (error) break;
        }
        if (!error) fs::rename(staging, new_folder, error);
        if (!error) return true;
        std::error_code ignored;
        fs::remove_all(staging, ignored);
        return false;
    } catch (...) {
        return false;
    }
}

bool migrate_user_data() noexcept {
    bool copied = copy_settings(old_settings, new_settings);
    try {
        const auto local = local_app_data();
        if (!local.empty() && copy_data(local / old_folder_name, local / new_folder_name)) copied = true;
    } catch (...) {
    }
    return copied;
}

bool hand_over(const fs::path& self, std::wstring_view arguments) noexcept {
    try {
        if (CompareStringOrdinal(self.filename().c_str(), -1, loader, -1, TRUE) != CSTR_EQUAL) return false;
        const fs::path folder = self.parent_path();
        const fs::path successor = folder / new_loader;
        std::error_code error;
        if (!fs::is_regular_file(successor, error)) return false;
        std::wstring command = L"\"" + successor.wstring() + L"\"";
        if (!arguments.empty()) command.append(L" ").append(arguments);
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION process{};
        if (!CreateProcessW(successor.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr,
                folder.c_str(), &startup, &process)) return false;
        // This process has no window, so the new one would otherwise open behind the others.
        AllowSetForegroundWindow(process.dwProcessId);
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        DeleteFileW((folder / cli).c_str());
        DeleteFileW((folder / dll).c_str());
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace legacy_name
