#include <windows.h>

extern "C" __declspec(dllexport) unsigned char gta6trainer_memory_fixture[] = {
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

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    WNDCLASSW cls{};
    cls.lpfnWndProc = window_proc;
    cls.hInstance = instance;
    cls.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    cls.lpszClassName = L"VictoryGta6trainerTestHost";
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
