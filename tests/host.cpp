#include "../src/game_image.hpp"

#include <string_view>

extern "C" __declspec(dllexport) unsigned char gta6master_memory_fixture[] = {
    0xE2, 0x10, 0x58, 0xD5, 0x49, 0x60, 0xCA, 0x1B,
    0x3E, 0x14, 0xA7, 0x90, 0x56, 0x8F, 0xAB, 0x2D,
    0x11, 0x22, 0x33, 0x44
};

namespace {

LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

// The header of the game image at the start of an allocation of its size, as a runner maps it. The rest
// is zeros, so the loader takes this process for the game and the DLL finds nothing to hook.
bool map_game_header() {
    auto* const base = static_cast<unsigned char*>(
        VirtualAlloc(nullptr, game_image::size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    if (!base) return false;
    auto* const dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    dos->e_magic = IMAGE_DOS_SIGNATURE;
    dos->e_lfanew = 0x100;
    auto* const nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    nt->Signature = IMAGE_NT_SIGNATURE;
    nt->FileHeader.TimeDateStamp = game_image::timestamp;
    nt->OptionalHeader.Magic = IMAGE_NT_OPTIONAL_HDR64_MAGIC;
    nt->OptionalHeader.SizeOfImage = game_image::size;
    return true;
}

} // namespace

// The trainer keeps its settings in HKEY_CURRENT_USER. With GTA6MASTER_TEST_HKCU this process, and so
// the DLL in it, uses that key below the real one instead: a new user, and nobody's own settings.
bool use_test_registry() {
    wchar_t name[128]{};
    const DWORD length = GetEnvironmentVariableW(L"GTA6MASTER_TEST_HKCU", name, ARRAYSIZE(name));
    if (!length) return true;
    HKEY key{};
    if (length >= ARRAYSIZE(name) || RegCreateKeyExW(HKEY_CURRENT_USER, name, 0, nullptr, 0,
            KEY_ALL_ACCESS, nullptr, &key, nullptr) != ERROR_SUCCESS) return false;
    const bool replaced = RegOverridePredefKey(HKEY_CURRENT_USER, key) == ERROR_SUCCESS;
    RegCloseKey(key);
    return replaced;
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR arguments, int) {
    // ShellExecute (Start-Process) can leave a space after the argument.
    if (std::wstring_view(arguments).starts_with(L"--game-image") && !map_game_header()) return 1;
    if (!use_test_registry()) return 1;
    WNDCLASSW cls{};
    cls.lpfnWndProc = window_proc;
    cls.hInstance = instance;
    cls.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    cls.lpszClassName = L"VictoryGta6masterTestHost";
    if (!RegisterClassW(&cls)) return 1;
    // Off the screen, never active and not on the taskbar, so a test run does not get in the way of
    // a game that is being played. Not minimized: the loader skips windows without a client area.
    const HWND window = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, cls.lpszClassName,
        L"Americas | VIctory test host", WS_OVERLAPPEDWINDOW, -20000, -20000, 800, 520,
        nullptr, nullptr, instance, nullptr);
    if (!window) return 1;
    SetWindowPos(window, nullptr, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return 0;
}
