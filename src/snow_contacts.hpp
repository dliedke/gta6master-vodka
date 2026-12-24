#pragma once

// Where the feet and wheels around the camera touch the ground, for the tracks in the snow. Script
// thread only.
namespace snow_contacts {

// Once per frame while the snow is on. `falling` (0 to 1) fills the tracks sooner.
void tick(const float (&camera)[3], const float (&forward)[3], float falling) noexcept;
// Forgets everything; tracks start anew.
void reset() noexcept;

} // namespace snow_contacts
