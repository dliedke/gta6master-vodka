#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gta6trainer_log {

bool initialize();
void shutdown();
void write(std::string_view message);
[[nodiscard]] std::vector<std::string> recent(std::size_t limit = 160);
[[nodiscard]] std::wstring file_path();

// Records the game image range so exception reports can name a game RVA.
void set_game_image(std::uintptr_t base, std::size_t size) noexcept;
// A vectored handler that appends one line per hardware exception (access violation and
// similar) to the log, including faults that end the process. It only observes: it always
// lets the exception continue to the game's and fault_guard's own handlers. Install after
// initialize(); remove before shutdown() and before the DLL unloads.
void install_exception_reporter() noexcept;
void remove_exception_reporter() noexcept;

} // namespace gta6trainer_log
