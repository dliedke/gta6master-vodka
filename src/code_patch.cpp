#include "code_patch.hpp"

#include <Windows.h>
#include <TlHelp32.h>

#include <cstring>
#include <vector>

namespace code_patch {
namespace {

enum class PatchResult { Written, Busy, Failed };

// Refuses when a thread stopped inside (begin, end).
PatchResult write_once(std::uintptr_t address, const std::uint8_t* bytes, std::size_t size) noexcept {
    std::vector<DWORD> ids;
    std::vector<HANDLE> suspended;
    try {
        const auto snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        if (snapshot == INVALID_HANDLE_VALUE) return PatchResult::Failed;
        THREADENTRY32 entry{sizeof(entry)};
        const auto self_process = GetCurrentProcessId();
        const auto self_thread = GetCurrentThreadId();
        for (auto more = Thread32First(snapshot, &entry); more; more = Thread32Next(snapshot, &entry))
            if (entry.th32OwnerProcessID == self_process && entry.th32ThreadID != self_thread) ids.push_back(entry.th32ThreadID);
        CloseHandle(snapshot);
        suspended.reserve(ids.size());
    } catch (...) {
        return PatchResult::Failed;
    }
    // No allocation or locks below while threads are suspended.
    bool busy = false;
    for (const auto id : ids) {
        const auto thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, id);
        if (!thread) continue;
        if (SuspendThread(thread) == static_cast<DWORD>(-1)) {
            CloseHandle(thread);
            continue;
        }
        suspended.push_back(thread);
        CONTEXT context{};
        context.ContextFlags = CONTEXT_CONTROL;
        if (GetThreadContext(thread, &context) && context.Rip > address && context.Rip < address + size) busy = true;
    }
    auto result = busy ? PatchResult::Busy : PatchResult::Failed;
    DWORD protection{};
    if (!busy && VirtualProtect(reinterpret_cast<void*>(address), size, PAGE_EXECUTE_READWRITE, &protection)) {
        std::memcpy(reinterpret_cast<void*>(address), bytes, size);
        VirtualProtect(reinterpret_cast<void*>(address), size, protection, &protection);
        FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(address), size);
        result = PatchResult::Written;
    }
    for (const auto thread : suspended) {
        ResumeThread(thread);
        CloseHandle(thread);
    }
    return result;
}

} // namespace

const char* write(std::uintptr_t address, const std::uint8_t* bytes, std::size_t size) noexcept {
    for (int attempt = 0; attempt < 50; ++attempt) {
        switch (write_once(address, bytes, size)) {
        case PatchResult::Written: return nullptr;
        case PatchResult::Failed: return "the code could not be written";
        case PatchResult::Busy: Sleep(1); break;
        }
    }
    return "a game thread kept running the patched code";
}

} // namespace code_patch
