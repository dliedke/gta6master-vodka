#pragma once

#include <windows.h>
#include <string>

struct Handle {
    HANDLE value{};
    explicit Handle(HANDLE handle = nullptr) : value(handle) {}
    ~Handle() { if (*this) CloseHandle(value); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    explicit operator bool() const { return value && value != INVALID_HANDLE_VALUE; }
};

inline std::wstring ipc_name(DWORD pid, const wchar_t* suffix) {
    return L"Local\\gta6master.v1." + std::to_wstring(pid) + suffix;
}

inline constexpr wchar_t gta6master_window_class[] = L"gta6master.Menu";

enum class Startup : LONG {
    Starting,
    Ready,
    InvalidWindow,
    GraphicsError,
};

// Exit codes of gta6trainer-cli. Its own messages are English, for the console; the loader window
// shows the reason in the user's language instead (failure_text in loader_gui.cpp).
enum class Failure : int {
    Other = 1,
    Access = 10,
    TargetChanged,
    NotX64,
    FileMissing,
    AlreadyLoaded,
    NoAnswer,
    Graphics,
    NotLoaded,
};

struct Session {
    ULONG_PTR game_window;
    volatile LONG startup;
};

struct SessionView {
    Session* data;
    SessionView(HANDLE map, DWORD access)
        : data(static_cast<Session*>(MapViewOfFile(map, access, 0, 0, sizeof(Session)))) {}
    ~SessionView() { if (data) UnmapViewOfFile(data); }
    SessionView(const SessionView&) = delete;
    SessionView& operator=(const SessionView&) = delete;
};
