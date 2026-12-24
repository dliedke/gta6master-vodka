#pragma once

#include "snow_tracks.hpp"

#include <cstddef>
#include <span>
#include <string>

// Draws the snow into the game's Direct3D 12 frame.
//
// The game records its frame on several threads and submits it in one or more ExecuteCommandLists
// calls. Barriers in three of its lists mark the points the snow needs:
//   A  the G-buffer colour goes from render target to readable, right before all lighting;
//   B  the lit picture and the motion vectors do, right before the upscaler;
//   C  the upscaled picture does, right before the post-processing.
// Hooks on the D3D12 runtime recognise them, and the trainer's own command list goes into the same
// submission right after each: A lays the snow on the G-buffer, so the game's own lighting, shadows and
// reflections fall on the snow, B adds the haze, and C draws the falling flakes, which the upscaler
// would smear (B draws them when no upscaled picture is found). No game state is touched.
namespace snow_render {

struct Camera {
    float position[3];
    float right[3];
    float up[3];
    float forward[3];
    float tan_y;         // half the vertical field of view
    float near_plane;    // metres; the depth buffer holds near_plane / distance
    float outdoors;      // 0 inside a building, 1 outside
    float shelter;       // metres around the camera kept free of flakes
};

using Log = void (*)(const std::string&);

// One thread owns install, update and remove. MinHook must be initialized.
bool install(Log log) noexcept;
[[nodiscard]] bool installed() noexcept;
// Has the pipelines built once the game's device is known, on a thread of their own. Does not wait for
// them: call it again and again. False when that failed.
bool update() noexcept;
[[nodiscard]] bool prepared() noexcept;
// Restores the runtime's code and frees everything; waits for a preparation under way. False: the DLL must stay loaded.
bool remove() noexcept;

void set_camera(const Camera& camera) noexcept;
// The footprints and tyre tracks pressed into the snow, until the next call.
inline constexpr std::size_t kMaxMarks = 4096;
void set_tracks(std::span<const snow_tracks::Mark> marks) noexcept;
// Both 0 to 1. The cover and the flakes ease towards these; 0 melts the snow.
void set_amounts(float falling, float ground) noexcept;
// True when nothing of the snow is left in the picture.
[[nodiscard]] bool melted() noexcept;

} // namespace snow_render
