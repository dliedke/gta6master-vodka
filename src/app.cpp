#include "ipc.hpp"
#include "game_features.hpp"
#include "i18n.hpp"
#include "logger.hpp"
#include "lua_scripts.hpp"
#include "native_invoker.hpp"
#include "world_features.hpp"
#include "trainer_features.hpp"
#include "player_progress.hpp"
#include "vehicle_spawn.hpp"
#include "vehicle_paint.hpp"
#include "focus_lock.hpp"
#include "host_input.hpp"
#include "key_state.hpp"
#include "pad_filter.hpp"
#include "menu_search.hpp"
#include "pad_navigation.hpp"
#include "snow.hpp"
#include "noclip.hpp"
#include "super_jump.hpp"
#include "body_shape.hpp"
#include "phone_shop.hpp"
#include "property_catalog.hpp"
#include "property_shop.hpp"

#include <d3d11.h>
#include <xinput.h>
#include <wrl/client.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <optional>
#include <string_view>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cwchar>
#include <initializer_list>
#include <iterator>
#include <utility>
#include <variant>
#include <memory>
#include <string>
#include <vector>
#include <thread>
#include <unordered_map>
#include <atomic>

#include <imgui.h>
#include <imgui_internal.h>
#include <backends/imgui_impl_dx11.h>
#include <backends/imgui_impl_win32.h>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace {

using Microsoft::WRL::ComPtr;
using i18n::Text;

// Controller shortcut: hold RT (R2) and press D-pad Left to open or close the menu (RB + D-pad
// Left is the Kerosene mod's), B leaves a search or closes it, LB and RB switch tabs. The D-pad
// and both sticks move through the menu (pad_navigation).
// D-pad Left does nothing on foot in the game. XInput is loaded on demand (like the ImGui
// backend), and a slot that reported no controller is only asked again every 2 s, because
// XInputGetState on an empty slot is slow.
class Controller {
public:
    struct Buttons {
        bool toggle{};   // RT + D-pad Left went down this poll.
        bool back{};     // B went down this poll.
        int tab_step{};  // -1 or 1: LB or RB was tapped (released without another button).
        bool connected{};
        bool activity{};  // A button went down or a stick moved this poll.
    };

    // `navigate`: the menu has focus. A direction held before that (the player was walking) does
    // not move through the menu until it is let go.
    Buttons poll(bool navigate) {
        Buttons result;
        pad_ = XINPUT_GAMEPAD{};
        if (load()) {
            const auto now = GetTickCount64();
            for (DWORD user = 0; user < XUSER_MAX_COUNT; ++user) {
                auto& slot = slots_[user];
                if (!slot.connected && now < slot.next_probe) continue;
                XINPUT_STATE state{};
                if (get_state_(user, &state) != ERROR_SUCCESS) {
                    if (slot.connected) gta6master_log::write("Controller " + std::to_string(user) + " disconnected.");
                    slot.connected = false;
                    slot.next_probe = now + 2000;
                    continue;
                }
                if (!slot.connected) gta6master_log::write("Controller " + std::to_string(user) + " connected.");
                slot.connected = true;
                merge(state.Gamepad);
            }
        }
        // The pad the game reads (pad_filter): the runner may read a PlayStation pad itself, and
        // then no XInput controller exists for it.
        XINPUT_GAMEPAD game_pad{};
        const bool game_connected = pad_filter::latest(game_pad);
        if (game_connected) merge(game_pad);
        if (game_connected != game_pad_connected_) {
            gta6master_log::write(game_connected ? "Controller: the game's pad (GameInput) is available to the menu."
                                                 : "Controller: the game stopped reading a pad.");
            game_pad_connected_ = game_connected;
        }
        const WORD buttons = pad_.wButtons;
        result.connected = game_connected ||
            std::any_of(std::begin(slots_), std::end(slots_), [](const Slot& slot) { return slot.connected; });
        connected_ = result.connected;
        const auto step = navigate ? navigation_step() : pad_navigation::Direction::None;
        if (!navigate) discard_navigation();
        const bool toggle = pad_.bRightTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD && (buttons & XINPUT_GAMEPAD_DPAD_LEFT);
        const bool back = (buttons & XINPUT_GAMEPAD_B) != 0;
        result.toggle = toggle && !previous_toggle_;
        result.back = back && !previous_back_;
        previous_toggle_ = toggle;
        previous_back_ = back;
        const bool sideways = step == pad_navigation::Direction::Left || step == pad_navigation::Direction::Right;
        if (bumper_released(lb_, buttons, XINPUT_GAMEPAD_LEFT_SHOULDER, sideways)) result.tab_step = -1;
        if (bumper_released(rb_, buttons, XINPUT_GAMEPAD_RIGHT_SHOULDER, sideways)) result.tab_step = 1;
        result.activity = (buttons & ~previous_buttons_) != 0 || step != pad_navigation::Direction::None;
        previous_buttons_ = buttons;
        return result;
    }

    // Drops the step not yet given to ImGui and ignores the direction until it is let go (the open
    // combo's D-pad Left is not a move).
    void discard_navigation() noexcept {
        mover_.hold();
        step_ = pad_navigation::Direction::None;
    }

    // A direction is held: the menu is drawn at a higher rate.
    [[nodiscard]] bool moving() const noexcept { return mover_.moving(); }

    [[nodiscard]] bool connected() const noexcept { return connected_; }

    // Feeds the merged pad of the last poll to ImGui. The Win32 backend's own gamepad code is
    // compiled out (IMGUI_IMPL_WIN32_DISABLE_GAMEPAD): it only reads XInput slot 0, and two
    // sources for the same keys would fight. Call between the backend's NewFrame and ImGui's.
    void feed_imgui(ImGuiIO& io, bool active) {
        if (!connected_) {
            io.BackendFlags &= ~ImGuiBackendFlags_HasGamepad;
            return;
        }
        io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
        const XINPUT_GAMEPAD pad = active ? pad_ : XINPUT_GAMEPAD{};  // Inactive: release every key.
        const auto button = [&](ImGuiKey key, WORD mask) { io.AddKeyEvent(key, (pad.wButtons & mask) != 0); };
        const auto analog = [&](ImGuiKey key, float value, float dead, float full) {
            const float normalized = std::clamp((value - dead) / (full - dead), 0.0f, 1.0f);
            io.AddKeyAnalogEvent(key, normalized > 0.10f, normalized);
        };
        button(ImGuiKey_GamepadStart, XINPUT_GAMEPAD_START);
        button(ImGuiKey_GamepadBack, XINPUT_GAMEPAD_BACK);
        button(ImGuiKey_GamepadFaceLeft, XINPUT_GAMEPAD_X);
        button(ImGuiKey_GamepadFaceRight, XINPUT_GAMEPAD_B);
        button(ImGuiKey_GamepadFaceUp, XINPUT_GAMEPAD_Y);
        button(ImGuiKey_GamepadFaceDown, XINPUT_GAMEPAD_A);
        // A step is a D-pad press: down in this frame, up in the next. The next step waits for
        // that, so slow frames never build up a queue that runs on after the button is let go.
        ImGuiKey pressed = ImGuiKey_None;
        if (!active) {
            step_ = pad_navigation::Direction::None;
        } else if (!step_key_down_ && step_ != pad_navigation::Direction::None) {
            const auto use = pad_navigation::step(step_);
            if (use == pad_navigation::Step::Send) pressed = step_key(step_);
            if (use != pad_navigation::Step::Wait) step_ = pad_navigation::Direction::None;
        }
        for (const auto key : {ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadDpadRight, ImGuiKey_GamepadDpadUp,
                 ImGuiKey_GamepadDpadDown})
            io.AddKeyEvent(key, key == pressed);
        step_key_down_ = pressed != ImGuiKey_None;
        button(ImGuiKey_GamepadL1, XINPUT_GAMEPAD_LEFT_SHOULDER);
        button(ImGuiKey_GamepadR1, XINPUT_GAMEPAD_RIGHT_SHOULDER);
        button(ImGuiKey_GamepadL3, XINPUT_GAMEPAD_LEFT_THUMB);
        button(ImGuiKey_GamepadR3, XINPUT_GAMEPAD_RIGHT_THUMB);
        constexpr float trigger_dead = XINPUT_GAMEPAD_TRIGGER_THRESHOLD;
        analog(ImGuiKey_GamepadL2, pad.bLeftTrigger, trigger_dead, 255.0f);
        analog(ImGuiKey_GamepadR2, pad.bRightTrigger, trigger_dead, 255.0f);
        // Not the sticks themselves: they arrive as steps, and ImGui would also scroll with the left one.
    }

private:
    void merge(const XINPUT_GAMEPAD& pad) {
        const auto keep_larger = [](SHORT& merged, SHORT value) {
            if (std::abs(static_cast<int>(value)) > std::abs(static_cast<int>(merged))) merged = value;
        };
        pad_.wButtons |= pad.wButtons;
        pad_.bLeftTrigger = std::max(pad_.bLeftTrigger, pad.bLeftTrigger);
        pad_.bRightTrigger = std::max(pad_.bRightTrigger, pad.bRightTrigger);
        keep_larger(pad_.sThumbLX, pad.sThumbLX);
        keep_larger(pad_.sThumbLY, pad.sThumbLY);
        keep_larger(pad_.sThumbRX, pad.sThumbRX);
        keep_larger(pad_.sThumbRY, pad.sThumbRY);
    }

    // The D-pad and the sticks as steps through the menu; the latest step waits for the next draw.
    pad_navigation::Direction navigation_step() {
        const auto axis = [](SHORT value) { return std::clamp(static_cast<float>(value) / 32767.0f, -1.0f, 1.0f); };
        const auto held = [this](WORD mask) { return (pad_.wButtons & mask) != 0; };
        const pad_navigation::Pad pad{held(XINPUT_GAMEPAD_DPAD_LEFT), held(XINPUT_GAMEPAD_DPAD_RIGHT),
            held(XINPUT_GAMEPAD_DPAD_UP), held(XINPUT_GAMEPAD_DPAD_DOWN),
            axis(pad_.sThumbLX), axis(pad_.sThumbLY), axis(pad_.sThumbRX), axis(pad_.sThumbRY)};
        const std::chrono::duration<double, std::milli> now = std::chrono::steady_clock::now().time_since_epoch();
        const auto step = mover_.update(pad, now.count());
        if (step != pad_navigation::Direction::None) step_ = step;
        return step;
    }

    static ImGuiKey step_key(pad_navigation::Direction direction) {
        switch (direction) {
        case pad_navigation::Direction::Left: return ImGuiKey_GamepadDpadLeft;
        case pad_navigation::Direction::Right: return ImGuiKey_GamepadDpadRight;
        case pad_navigation::Direction::Up: return ImGuiKey_GamepadDpadUp;
        case pad_navigation::Direction::Down: return ImGuiKey_GamepadDpadDown;
        default: return ImGuiKey_None;
        }
    }

    // A bumper switches tabs when it is released, and only when no other button went down while
    // it was held: ImGui uses both bumpers as slower/faster modifiers while a slider is adjusted
    // with the D-pad or a stick (`adjusted`).
    struct Bumper {
        bool held{true};   // Held while the trainer loads: not a press.
        bool chord{true};
    };

    bool bumper_released(Bumper& bumper, WORD buttons, WORD mask, bool adjusted) {
        const bool down = (buttons & mask) != 0;
        const bool others_pressed = adjusted || (buttons & ~previous_buttons_ & ~mask) != 0;
        bool released = false;
        if (down) {
            bumper.chord = bumper.held ? (bumper.chord || others_pressed) : others_pressed;
        } else if (bumper.held) {
            released = !bumper.chord;
        }
        bumper.held = down;
        return released;
    }

    using GetStateFn = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
    struct Slot {
        bool connected{};
        ULONGLONG next_probe{};
    };

    bool load() {
        if (get_state_) return true;
        if (load_failed_) return false;
        for (const auto* name : {L"xinput1_4.dll", L"xinput1_3.dll", L"xinput9_1_0.dll"}) {
            if (const auto module = LoadLibraryW(name)) {
                get_state_ = reinterpret_cast<GetStateFn>(GetProcAddress(module, "XInputGetState"));
                if (get_state_) return true;
                FreeLibrary(module);
            }
        }
        load_failed_ = true;
        gta6master_log::write("XInput is not available; the controller shortcut is off.");
        return false;
    }

    GetStateFn get_state_{};
    bool load_failed_{};
    Slot slots_[XUSER_MAX_COUNT]{};
    bool previous_toggle_{true};  // A combo held while the trainer loads is not a press.
    bool previous_back_{true};
    WORD previous_buttons_{};
    pad_navigation::Mover mover_;
    pad_navigation::Direction step_{pad_navigation::Direction::None};  // Not yet given to ImGui.
    bool step_key_down_{};
    XINPUT_GAMEPAD pad_{};  // Merged state of the last poll.
    bool connected_{};
    bool game_pad_connected_{};
    Bumper lb_;
    Bumper rb_;
};

struct WeaponPreset {
    std::uint32_t key;
    const char* name;
    int category;
};

constexpr WeaponPreset weapon_presets[]{
#include "weapon_catalog.inc"
};

// Indexed by WeaponPreset::category (weapon_catalog.inc).
constexpr Text weapon_categories[]{
    Text::WeaponCategoryPistols, Text::WeaponCategoryRevolvers, Text::WeaponCategorySubmachineGuns,
    Text::WeaponCategoryShotguns, Text::WeaponCategoryAssaultRifles, Text::WeaponCategoryTacticalRifles,
    Text::WeaponCategorySniperRifles, Text::WeaponCategoryMachineGuns, Text::WeaponCategoryLaunchers,
    Text::WeaponCategoryExplosives, Text::WeaponCategorySpecial, Text::WeaponCategoryMelee,
    Text::WeaponCategorySports, Text::WeaponCategoryEquipment,
};
constexpr int weapon_explosive_category = 9;
constexpr UINT menu_hotkey_options[]{VK_INSERT, VK_F5, VK_HOME, VK_F6, VK_F7, VK_F8, VK_F9, VK_F10, VK_END, VK_DELETE};
constexpr const char* menu_hotkey_names[]{"Insert", "F5", "Home", "F6", "F7", "F8", "F9", "F10", "End", "Delete"};

// "$1,234,567"
std::string dollars(std::int64_t amount) {
    auto digits = std::to_string(amount < 0 ? -amount : amount);
    for (auto at = digits.size(); at > 3; at -= 3) digits.insert(at - 3, ",");
    return (amount < 0 ? "-$" : "$") + digits;
}

std::string utf8(const std::wstring& text) {
    if (text.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1) return {};
    std::string result(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, result.data(), size, nullptr, nullptr);
    result.resize(static_cast<std::size_t>(size - 1));
    return result;
}

std::wstring wide_text(std::string_view text) {
    if (text.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (size <= 0) return {};
    std::wstring result(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size);
    return result;
}

// On/off options that can be starred as favorites and switched on at startup.
// The id is persisted in the registry; never rename an existing id.
enum class Option {
    GodMode, KeepVitals, DisableSpecialAbility, OneShotKill, TeleportGun, AutoWalk, DrunkEffect,
    FirstPerson, InfiniteFocus, FastRun, NoGravity, EntityNoGravity, NoRagdoll, Invisible,
    InfiniteBreath, AutoHeal, NoDamage, FreezePosition, NoCollision, OnlyPlayerDamage,
    InfiniteStamina, NeverWanted, DisableWantedSystem, EveryoneIgnore, PoliceIgnore,
    AutoRepair, InfiniteFuel, AutoUpright, VehicleNoGravity, VehicleInvisible, BulletproofTyres,
    VehicleInvincible, Nitro, InfiniteAmmoAllWeapons, KeepWeaponsOnDeath, AutoRefillAmmo,
    InfiniteAmmoClip, InfiniteAmmo, AutoWaypoint, FollowSystemClock, ClockPause, RandomPedsFlee,
    NoRandomPolice, NoRandomTrains, NoRandomBoats, PauseGame, Blackout, GameSpeed, LockLuciaProfile,
    LockJasonProfile, LockRelationship, ExplosiveAmmo, SuperJump, SuperJumpExplosiveLanding, Snow,
    Noclip, BodyShape, PhoneShop, NoMoneyLimit, Count
};

struct OptionSpec {
    Option option;
    const char* id;
    Text label;
    bool (*available)();
    bool (*enabled)();
    bool (*set)(bool);
};

namespace gf = game_features;
namespace tf = trainer_features;
namespace wf = world_features;
using tf::Toggle;
using gf::PlayerPolicy;
using wf::RandomWorldFeature;

#define TRAINER_TOGGLE(option, id, label, toggle) \
    {option, id, label, [] { return tf::available(toggle); }, [] { return tf::enabled(toggle); }, \
        [](bool value) { return tf::set_enabled(toggle, value); }}
#define POLICY_TOGGLE(option, id, label, policy) \
    {option, id, label, [] { return gf::player_policy_available(policy); }, \
        [] { return gf::player_policy_enabled(policy); }, \
        [](bool value) { return gf::set_player_policy_enabled(policy, value); }}
#define RANDOM_WORLD_TOGGLE(option, id, label, feature) \
    {option, id, label, [] { return wf::random_world_feature_available(feature); }, \
        [] { return wf::random_world_feature_enabled(feature); }, \
        [](bool value) { return wf::set_random_world_feature_enabled(feature, value); }}

constexpr OptionSpec option_specs[]{
    {Option::GodMode, "god_mode", Text::GodMode, [] { return gf::invincibility_available(); },
        [] { return gf::invincibility_enabled(); },
        [](bool value) { return value == gf::invincibility_enabled() || gf::toggle_invincibility(); }},
    {Option::KeepVitals, "keep_vitals", Text::KeepVitalsFull, [] { return gf::keep_vitals_available(); },
        [] { return gf::keep_vitals_enabled(); }, [](bool value) { return gf::set_keep_vitals_enabled(value); }},
    {Option::DisableSpecialAbility, "disable_special_ability", Text::DisableSpecialAbility,
        [] { return gf::special_ability_disable_available(); }, [] { return gf::special_ability_disabled(); },
        [](bool value) { return gf::set_special_ability_disabled(value); }},
    {Option::OneShotKill, "one_shot_kill", Text::OneShotKill,
        [] { return gf::shooting_modifiers_available() || gf::one_shot_kill_enabled(); },
        [] { return gf::one_shot_kill_enabled(); }, [](bool value) { return gf::set_one_shot_kill_enabled(value); }},
    {Option::TeleportGun, "teleport_gun", Text::TeleportGun,
        [] { return gf::shooting_modifiers_available() || gf::teleport_gun_enabled(); },
        [] { return gf::teleport_gun_enabled(); }, [](bool value) { return gf::set_teleport_gun_enabled(value); }},
    {Option::AutoWalk, "auto_walk", Text::AutoWalk, [] { return gf::auto_walk_available(); },
        [] { return gf::auto_walk_enabled(); }, [](bool value) { return gf::set_auto_walk_enabled(value); }},
    {Option::DrunkEffect, "drunk_effect", Text::DrunkEffect, [] { return gf::drunk_effect_available(); },
        [] { return gf::drunk_effect_enabled(); }, [](bool value) { return gf::set_drunk_effect_enabled(value); }},
    {Option::FirstPerson, "first_person", Text::FirstPersonCamera, [] { return gf::first_person_available(); },
        [] { return gf::first_person_enabled(); }, [](bool value) { return gf::set_first_person_enabled(value); }},
    {Option::InfiniteFocus, "infinite_focus", Text::InfiniteFocus,
        [] { return native_invoker::ready() && focus_lock::available(); }, [] { return focus_lock::enabled(); },
        [](bool value) {
            if (focus_lock::set_enabled(value)) return true;
            gf::report_status(Text::InfiniteFocusFailed);
            return false;
        }},
    {Option::FastRun, "fast_run", Text::FastRun,
        [] { return gf::move_rate_available() && !gf::fast_run_pending(); },
        [] { return gf::fast_run_enabled(); }, [](bool value) { return gf::set_fast_run_enabled(value); }},
    {Option::NoGravity, "no_gravity", Text::NoGravity,
        [] { return gf::no_gravity_available() && !gf::no_gravity_pending(); },
        [] { return gf::no_gravity_enabled(); }, [](bool value) { return gf::set_no_gravity_enabled(value); }},
    TRAINER_TOGGLE(Option::EntityNoGravity, "entity_no_gravity", Text::EntityNoGravity, Toggle::EntityGravity),
    TRAINER_TOGGLE(Option::NoRagdoll, "no_ragdoll", Text::NoRagdoll, Toggle::NoRagdoll),
    TRAINER_TOGGLE(Option::Invisible, "invisible", Text::Invisible, Toggle::Invisible),
    TRAINER_TOGGLE(Option::InfiniteBreath, "infinite_breath", Text::InfiniteBreath, Toggle::InfiniteBreath),
    TRAINER_TOGGLE(Option::AutoHeal, "auto_heal", Text::AutoHeal, Toggle::AutoHeal),
    TRAINER_TOGGLE(Option::NoDamage, "no_damage", Text::NoDamage, Toggle::NoDamage),
    TRAINER_TOGGLE(Option::FreezePosition, "freeze_position", Text::FreezePosition, Toggle::FreezePosition),
    TRAINER_TOGGLE(Option::NoCollision, "no_collision", Text::NoCollision, Toggle::NoCollision),
    TRAINER_TOGGLE(Option::OnlyPlayerDamage, "only_player_damage", Text::OnlyPlayerDamage, Toggle::OnlyPlayerDamage),
    {Option::InfiniteStamina, "infinite_stamina", Text::InfiniteStamina, [] { return gf::stamina_available(); },
        [] { return gf::infinite_stamina_enabled(); }, [](bool value) { return gf::set_infinite_stamina(value); }},
    {Option::NeverWanted, "never_wanted", Text::EnableNeverWanted,
        [] { return gf::never_wanted_available() && !gf::never_wanted_pending(); },
        [] { return gf::never_wanted_enabled(); },
        [](bool value) { return value == gf::never_wanted_enabled() || gf::toggle_never_wanted(); }},
    POLICY_TOGGLE(Option::DisableWantedSystem, "disable_wanted_system", Text::DisableWantedSystem,
        PlayerPolicy::DisableWanted),
    POLICY_TOGGLE(Option::EveryoneIgnore, "everyone_ignore", Text::EveryoneIgnorePlayer, PlayerPolicy::EveryoneIgnore),
    POLICY_TOGGLE(Option::PoliceIgnore, "police_ignore", Text::PoliceIgnorePlayer, PlayerPolicy::PoliceIgnore),
    TRAINER_TOGGLE(Option::AutoRepair, "auto_repair", Text::AutoRepair, Toggle::AutoRepair),
    {Option::InfiniteFuel, "infinite_fuel", Text::InfiniteFuel,
        [] { return gf::vehicle_controls_available() &&
            (gf::infinite_fuel_available() || gf::infinite_fuel_enabled()); },
        [] { return gf::infinite_fuel_enabled(); }, [](bool value) { return gf::set_infinite_fuel_enabled(value); }},
    {Option::AutoUpright, "auto_upright", Text::AutoUprightVehicle,
        [] { return gf::vehicle_controls_available() &&
            (gf::auto_upright_available() || gf::auto_upright_enabled()); },
        [] { return gf::auto_upright_enabled(); }, [](bool value) { return gf::set_auto_upright_enabled(value); }},
    {Option::VehicleNoGravity, "vehicle_no_gravity", Text::VehicleNoGravity,
        [] { return gf::vehicle_no_gravity_available() && !gf::vehicle_no_gravity_pending(); },
        [] { return gf::vehicle_no_gravity_enabled(); },
        [](bool value) { return gf::set_vehicle_no_gravity_enabled(value); }},
    TRAINER_TOGGLE(Option::VehicleInvisible, "vehicle_invisible", Text::VehicleInvisible, Toggle::VehicleInvisible),
    TRAINER_TOGGLE(Option::BulletproofTyres, "bulletproof_tyres", Text::BulletproofTyres, Toggle::BulletproofTyres),
    TRAINER_TOGGLE(Option::VehicleInvincible, "vehicle_invincible", Text::VehicleInvincibility,
        Toggle::VehicleInvincible),
    TRAINER_TOGGLE(Option::Nitro, "nitro", Text::Nitro, Toggle::Nitro),
    {Option::InfiniteAmmoAllWeapons, "infinite_ammo_all", Text::InfiniteAmmoAllWeapons,
        [] { return gf::all_weapons_ammo_available(); }, [] { return gf::all_weapons_ammo_enabled(); },
        [](bool value) { return gf::set_all_weapons_ammo_enabled(value); }},
    {Option::KeepWeaponsOnDeath, "keep_weapons_on_death", Text::KeepWeaponsOnDeath,
        [] { return gf::keep_weapons_on_death_available(); }, [] { return gf::keep_weapons_on_death_enabled(); },
        [](bool value) { return gf::set_keep_weapons_on_death_enabled(value); }},
    {Option::AutoRefillAmmo, "auto_refill_ammo", Text::AutoRefillAmmo, [] { return gf::auto_refill_available(); },
        [] { return gf::auto_refill_enabled(); }, [](bool value) { return gf::set_auto_refill_enabled(value); }},
    {Option::InfiniteAmmoClip, "infinite_ammo_clip", Text::InfiniteAmmoClip,
        [] { return gf::infinite_ammo_available(); }, [] { return gf::infinite_ammo_enabled(); },
        [](bool value) { return gf::set_infinite_ammo(value); }},
    {Option::InfiniteAmmo, "infinite_ammo", Text::InfiniteAmmo, [] { return gf::reference_infinite_ammo_available(); },
        [] { return gf::reference_infinite_ammo_enabled(); },
        [](bool value) { return gf::set_reference_infinite_ammo_enabled(value); }},
    {Option::AutoWaypoint, "auto_waypoint", Text::AutoWaypoint,
        [] { return gf::waypoint_teleport_available() || gf::auto_waypoint_enabled(); },
        [] { return gf::auto_waypoint_enabled(); }, [](bool value) { return gf::set_auto_waypoint_enabled(value); }},
    {Option::FollowSystemClock, "follow_system_clock", Text::FollowSystemClock, [] { return wf::clock_available(); },
        [] { return wf::clock_sync_enabled(); }, [](bool value) { return wf::set_clock_sync_enabled(value); }},
    {Option::ClockPause, "clock_pause", Text::ClockPause, [] { return wf::clock_pause_available(); },
        [] { return wf::clock_pause_enabled(); }, [](bool value) { return wf::set_clock_paused(value); }},
    {Option::RandomPedsFlee, "random_peds_flee", Text::RandomPedsFlee, [] { return gf::random_peds_flee_available(); },
        [] { return gf::random_peds_flee_enabled(); }, [](bool value) { return gf::set_random_peds_flee_enabled(value); }},
    RANDOM_WORLD_TOGGLE(Option::NoRandomPolice, "no_random_police", Text::NoRandomPolice, RandomWorldFeature::Police),
    RANDOM_WORLD_TOGGLE(Option::NoRandomTrains, "no_random_trains", Text::NoRandomTrains, RandomWorldFeature::Trains),
    RANDOM_WORLD_TOGGLE(Option::NoRandomBoats, "no_random_boats", Text::NoRandomBoats, RandomWorldFeature::Boats),
    {Option::PauseGame, "pause_game", Text::PauseGame, [] { return wf::game_pause_available(); },
        [] { return wf::game_paused(); }, [](bool value) { return wf::set_game_paused(value); }},
    {Option::Blackout, "blackout", Text::Blackout, [] { return wf::far_lights_available(); },
        [] { return wf::far_lights_disabled(); }, [](bool value) { return wf::set_far_lights_disabled(value); }},
    {Option::GameSpeed, "game_speed", Text::GameSpeedEnabled, [] { return wf::time_scale_available(); },
        [] { return wf::time_scale_enabled(); }, [](bool value) { return wf::set_time_scale_enabled(value); }},
    {Option::LockLuciaProfile, "lock_lucia_profile", Text::LockLuciaProfile,
        [] { return player_progress::criminal_record_available(); },
        [] { return player_progress::criminal_lock_enabled(0); },
        [](bool value) { return player_progress::set_criminal_lock(0, value); }},
    {Option::LockJasonProfile, "lock_jason_profile", Text::LockJasonProfile,
        [] { return player_progress::criminal_record_available(); },
        [] { return player_progress::criminal_lock_enabled(1); },
        [](bool value) { return player_progress::set_criminal_lock(1, value); }},
    {Option::LockRelationship, "lock_relationship", Text::LockRelationship,
        [] { return player_progress::relationship_available(); },
        [] { return player_progress::relationship_lock_enabled(); },
        [](bool value) { return player_progress::set_relationship_lock(value); }},
    {Option::ExplosiveAmmo, "explosive_ammo", Text::ExplosiveAmmo,
        [] { return gf::explosive_ammo_available() || gf::explosive_ammo_enabled(); },
        [] { return gf::explosive_ammo_enabled(); }, [](bool value) { return gf::set_explosive_ammo_enabled(value); }},
    {Option::SuperJump, "super_jump", Text::SuperJump,
        [] { return super_jump::available() || super_jump::enabled(); },
        [] { return super_jump::enabled(); }, [](bool value) { return super_jump::set_enabled(value); }},
    {Option::SuperJumpExplosiveLanding, "super_jump_explosive_landing", Text::SuperJumpExplosiveLanding,
        [] { return super_jump::available() || super_jump::explosive_landing(); },
        [] { return super_jump::explosive_landing(); },
        [](bool value) { return super_jump::set_explosive_landing(value); }},
    {Option::Snow, "snow", Text::Snow, [] { return snow::available() || snow::enabled(); },
        [] { return snow::enabled(); }, [](bool value) { return snow::set_enabled(value); }},
    {Option::Noclip, "noclip", Text::Noclip, [] { return noclip::available() || noclip::enabled(); },
        [] { return noclip::enabled(); }, [](bool value) { return noclip::set_enabled(value); }},
    {Option::BodyShape, "body_shape", Text::BodyShape,
        [] { return body_shape::available() || body_shape::enabled(); },
        [] { return body_shape::enabled(); }, [](bool value) { return body_shape::set_enabled(value); }},
    {Option::PhoneShop, "phone_shop", Text::PhoneShop,
        [] { return phone_shop::available() || phone_shop::enabled(); },
        [] { return phone_shop::enabled(); }, [](bool value) { return phone_shop::set_enabled(value); }},
    {Option::NoMoneyLimit, "no_money_limit", Text::NoMoneyLimit,
        [] { return player_progress::no_money_limit_available() || player_progress::no_money_limit_enabled(); },
        [] { return player_progress::no_money_limit_enabled(); },
        [](bool value) { return player_progress::set_no_money_limit(value); }},
};

#undef TRAINER_TOGGLE
#undef POLICY_TOGGLE
#undef RANDOM_WORLD_TOGGLE

constexpr bool option_specs_ordered() {
    if (std::size(option_specs) != static_cast<std::size_t>(Option::Count)) return false;
    for (std::size_t i = 0; i < std::size(option_specs); ++i)
        if (static_cast<std::size_t>(option_specs[i].option) != i) return false;
    return true;
}
static_assert(option_specs_ordered(), "option_specs must list every Option in enum order");

// Menu tabs in display order. Search results and jumps refer to tabs by this value.
enum class MenuTab {
    Favorites, Player, Attributes, Vehicle, Weapons, Map, World, Shop, Session, Logs, Scripts, Settings, Count
};

constexpr Text menu_tab_labels[]{Text::FavoritesTab, Text::PlayerTab, Text::AttributesTab, Text::VehicleTab,
    Text::WeaponsTab, Text::MapTab, Text::WorldTab, Text::ShopTab, Text::SessionTab, Text::LogsTab,
    Text::ScriptsTab, Text::SettingsTab};
static_assert(std::size(menu_tab_labels) == static_cast<std::size_t>(MenuTab::Count));

// Tabs the search indexes, in result order. Favorites comes last so options keep their own tab;
// Session and Logs have no controls.
constexpr MenuTab searchable_tabs[]{MenuTab::Player, MenuTab::Attributes, MenuTab::Vehicle, MenuTab::Weapons,
    MenuTab::Map, MenuTab::World, MenuTab::Shop, MenuTab::Scripts, MenuTab::Settings, MenuTab::Favorites};

constexpr std::size_t recent_search_limit = 8;

// A searchable control, recorded from the drawn tabs.
struct SearchEntry {
    MenuTab tab{};
    std::string label;
    std::string section;
    std::optional<Option> option{}; // Shown as a live checkbox in the results.
    std::string haystack{};         // Normalized label forms, one per line.
};

const OptionSpec& option_spec(Option option) {
    return option_specs[static_cast<std::size_t>(option)];
}

std::optional<Option> option_from_id(std::string_view id) {
    for (const auto& spec : option_specs)
        if (id == spec.id) return spec.option;
    return std::nullopt;
}

// One-shot buttons that can have a hotkey, like the on/off options. Their ids are stored in the
// same OptionHotkeys value as the option ids, so they must differ from those; never rename one.
enum class Action { TeleportYasmani, TeleportTyrone, TeleportRandy, TeleportMoses, Count };

struct ActionSpec {
    Action action;
    const char* id;
    Text label;
    bool (*available)();
    bool (*run)();
};

#define CONTACT_TELEPORT(action, id, label, place) \
    {action, id, label, [] { return gf::location_controls_available(); }, \
        [] { return gf::teleport_to_contact(place); }}

constexpr ActionSpec action_specs[]{
    CONTACT_TELEPORT(Action::TeleportYasmani, "teleport_yasmani", Text::TeleportYasmani, gf::ContactPlace::Yasmani),
    CONTACT_TELEPORT(Action::TeleportTyrone, "teleport_tyrone", Text::TeleportTyrone, gf::ContactPlace::Tyrone),
    CONTACT_TELEPORT(Action::TeleportRandy, "teleport_randy", Text::TeleportRandy, gf::ContactPlace::Randy),
    CONTACT_TELEPORT(Action::TeleportMoses, "teleport_moses", Text::TeleportMoses, gf::ContactPlace::Moses),
};

#undef CONTACT_TELEPORT

constexpr bool action_specs_valid() {
    if (std::size(action_specs) != static_cast<std::size_t>(Action::Count)) return false;
    for (std::size_t i = 0; i < std::size(action_specs); ++i) {
        if (static_cast<std::size_t>(action_specs[i].action) != i) return false;
        for (const auto& option : option_specs)
            if (std::string_view(option.id) == action_specs[i].id) return false;
    }
    return true;
}
static_assert(action_specs_valid(), "action_specs must list every Action in enum order, with ids no option uses");

const ActionSpec& action_spec(Action action) {
    return action_specs[static_cast<std::size_t>(action)];
}

// Option hotkeys (Settings tab, HKCU\Software\gta6master\OptionHotkeys): a virtual key plus
// Ctrl, Shift and Alt bits, for an on/off option (switched) or an action (run). A key with no
// modifiers also fires while a modifier is held (Shift is sprint in the game) unless another
// hotkey uses that key with exactly those modifiers.
constexpr UINT kHotkeyCtrl = 1, kHotkeyShift = 2, kHotkeyAlt = 4;

using HotkeyTarget = std::variant<Option, Action>;

const char* hotkey_target_id(HotkeyTarget target) {
    if (const auto* option = std::get_if<Option>(&target)) return option_spec(*option).id;
    return action_spec(std::get<Action>(target)).id;
}

Text hotkey_target_label(HotkeyTarget target) {
    if (const auto* option = std::get_if<Option>(&target)) return option_spec(*option).label;
    return action_spec(std::get<Action>(target)).label;
}

std::optional<HotkeyTarget> hotkey_target_from_id(std::string_view id) {
    if (const auto option = option_from_id(id)) return *option;
    for (const auto& spec : action_specs)
        if (id == spec.id) return spec.action;
    return std::nullopt;
}

// The Settings tab's hotkey list: every option, then every action.
constexpr int hotkey_target_count = static_cast<int>(Option::Count) + static_cast<int>(Action::Count);

HotkeyTarget hotkey_target_at(int index) {
    if (index < static_cast<int>(Option::Count)) return static_cast<Option>(index);
    return static_cast<Action>(index - static_cast<int>(Option::Count));
}

struct OptionHotkey {
    HotkeyTarget target{};
    UINT key{};
    UINT modifiers{};
};

UINT held_hotkey_modifiers() {
    return (key_down(VK_CONTROL) ? kHotkeyCtrl : 0u) | (key_down(VK_SHIFT) ? kHotkeyShift : 0u) |
        (key_down(VK_MENU) ? kHotkeyAlt : 0u);
}

// Keys a hotkey can use: not the left and right mouse buttons, modifiers, Win or Esc.
bool hotkey_key_allowed(UINT key) {
    return (key >= 0x04 && key <= 0x06) || key == VK_BACK || key == VK_TAB || key == VK_RETURN ||
        key == VK_PAUSE || key == VK_CAPITAL || (key >= VK_SPACE && key <= VK_DOWN) ||
        key == VK_INSERT || key == VK_DELETE || (key >= '0' && key <= '9') || (key >= 'A' && key <= 'Z') ||
        (key >= VK_NUMPAD0 && key <= VK_DIVIDE) || (key >= VK_F1 && key <= VK_F24) ||
        key == VK_NUMLOCK || key == VK_SCROLL || (key >= VK_OEM_1 && key <= VK_OEM_3) ||
        (key >= VK_OEM_4 && key <= VK_OEM_8) || key == VK_OEM_102;
}

std::string hotkey_key_name(UINT key) {
    char name[64]{};
    if (key >= 0x04 && key <= 0x06) {
        sprintf_s(name, "Mouse %u", key - 0x04 + 3);
        return name;
    }
    if (key >= VK_F1 && key <= VK_F24) {
        sprintf_s(name, "F%u", key - VK_F1 + 1);
        return name;
    }
    bool extended = false;
    for (const UINT candidate : {VK_INSERT, VK_DELETE, VK_HOME, VK_END, VK_PRIOR, VK_NEXT, VK_LEFT, VK_RIGHT,
             VK_UP, VK_DOWN, VK_DIVIDE, VK_NUMLOCK})
        if (key == candidate) extended = true;
    const UINT scan = MapVirtualKeyW(key, MAPVK_VK_TO_VSC);
    wchar_t wide[64]{};
    if (scan && GetKeyNameTextW(static_cast<LONG>((scan << 16) | (extended ? 1u << 24 : 0u)), wide,
            static_cast<int>(std::size(wide))) > 0) {
        const int size = WideCharToMultiByte(CP_UTF8, 0, wide, -1, name, static_cast<int>(sizeof(name)),
            nullptr, nullptr);
        if (size > 1) return name;
    }
    sprintf_s(name, "Key 0x%02X", key);
    return name;
}

std::string hotkey_name(UINT key, UINT modifiers) {
    std::string result;
    if (modifiers & kHotkeyCtrl) result += "Ctrl+";
    if (modifiers & kHotkeyShift) result += "Shift+";
    if (modifiers & kHotkeyAlt) result += "Alt+";
    return result + hotkey_key_name(key);
}

// A label without its ImGui ID ("God mode###god_mode" -> "God mode").
std::string visible_label(const char* label) {
    std::string_view view(label);
    if (const auto at = view.find("##"); at != std::string_view::npos) view = view.substr(0, at);
    return std::string(view);
}

// The favorite option whose checkbox shows this text, if any.
std::optional<Option> option_from_label(Text label) {
    for (std::size_t i = 0; i < static_cast<std::size_t>(Option::Count); ++i)
        if (option_specs[i].label == label) return static_cast<Option>(i);
    return std::nullopt;
}

// Set while a frame is drawn when the focused item can be a favorite (for the footer's hints).
bool pad_favorite_focused = false;

// Controller: Y (Triangle) on the item the D-pad is on adds it to or removes it from the
// favorites. ImGui gives Y no meaning on checkboxes, list rows and buttons.
bool pad_favorite_pressed() {
    if (!ImGui::IsItemFocused()) return false;
    pad_favorite_focused = true;
    return ImGui::IsKeyPressed(ImGuiKey_GamepadFaceUp, false);
}

// What X does on the focused item, set while a frame is drawn (for the footer's hints).
std::optional<Text> pad_menu_hint;

// Controller: X (Square) is the right-click of the item the D-pad is on: a vehicle's colour menu,
// or the secondary colour on a swatch.
bool pad_menu_pressed(Text hint) {
    if (!ImGui::IsItemFocused()) return false;
    pad_menu_hint = hint;
    return ImGui::IsKeyPressed(ImGuiKey_GamepadFaceLeft, false);
}

// Draws a clickable star; filled when the option is a favorite. Returns true when clicked.
bool favorite_star(bool favorite, const char* tooltip) {
    const float size = ImGui::GetFrameHeight();
    const bool clicked = ImGui::InvisibleButton("##favorite", ImVec2(size, size));
    const bool hovered = ImGui::IsItemHovered();
    if (hovered) ImGui::SetTooltip("%s", tooltip);
    const auto min = ImGui::GetItemRectMin();
    const ImVec2 center(min.x + size * 0.5f, min.y + size * 0.5f);
    const float outer = size * 0.36f;
    const float inner = outer * 0.42f;
    ImVec2 points[10];
    for (int i = 0; i < 10; ++i) {
        const float angle = -1.5707963f + static_cast<float>(i) * 0.6283185f;
        const float radius = (i % 2 == 0) ? outer : inner;
        points[i] = ImVec2(center.x + std::cos(angle) * radius, center.y + std::sin(angle) * radius);
    }
    auto* draw = ImGui::GetWindowDrawList();
    if (favorite) {
        const ImU32 fill = ImGui::GetColorU32(hovered ? ImVec4(1.0f, 0.86f, 0.42f, 1.0f)
                                                      : ImVec4(0.96f, 0.76f, 0.26f, 1.0f));
        const ImVec2 pentagon[]{points[1], points[3], points[5], points[7], points[9]};
        draw->AddConvexPolyFilled(pentagon, 5, fill);
        for (int i = 0; i < 10; i += 2)
            draw->AddTriangleFilled(points[(i + 9) % 10], points[i], points[i + 1], fill);
    } else {
        const ImU32 line = ImGui::GetColorU32(hovered ? ImVec4(0.96f, 0.76f, 0.26f, 1.0f)
                                                      : ImVec4(0.40f, 0.46f, 0.54f, 1.0f));
        draw->AddPolyline(points, 10, line, ImDrawFlags_Closed, 1.3f);
    }
    return clicked;
}

#if defined(GTA6MASTER_TESTING)
std::atomic<bool> test_visibility_override{};
#endif

// Client rectangle of the menu's X button. The header strip is a drag area (HTCAPTION),
// so the button has to be excluded or it never receives the click.
RECT close_button_rect{};
RECT search_box_rect{};
RECT search_cancel_rect{};  // Empty while there is no Cancel button.

LRESULT CALLBACK menu_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
#if defined(GTA6MASTER_TESTING)
    // Let the desktop smoke test toggle visibility without stealing the user's focus.
    if (message == WM_APP + 1) {
        const bool visible = !test_visibility_override.load();
        test_visibility_override.store(visible);
        // At the test host's place, which is off the screen.
        RECT host{};
        GetWindowRect(GetWindow(window, GW_OWNER), &host);
        SetWindowPos(window, nullptr, host.left, host.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE |
            (visible ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
        lua_scripts::emit_event(visible ? "menu.open" : "menu.close");
        return 0;
    }
#endif
    if (message == WM_NCHITTEST && GetPropW(window, L"gta6master.speedometer.overlay"))
        return HTTRANSPARENT;
    if (message == WM_NCHITTEST) {
        const LRESULT hit = DefWindowProcW(window, message, wparam, lparam);
        if (hit != HTCLIENT) return hit;
        POINT point{
            static_cast<short>(LOWORD(lparam)),
            static_cast<short>(HIWORD(lparam)),
        };
        if (!ScreenToClient(window, &point)) return hit;
        if (PtInRect(&close_button_rect, point) || PtInRect(&search_box_rect, point) ||
            PtInRect(&search_cancel_rect, point))
            return hit;
        const int drag_height = MulDiv(48, static_cast<int>(GetDpiForWindow(window)),
            USER_DEFAULT_SCREEN_DPI);
        if (point.y >= 0 && point.y < drag_height) return HTCAPTION;
        return hit;
    }
    if (message == WM_SYSCOMMAND && (wparam & 0xfff0) == SC_KEYMENU) return 0;
    if (message == WM_CLOSE) {
        ShowWindow(window, SW_HIDE);
        return 0;
    }
    if (ImGui::GetCurrentContext() && ImGui_ImplWin32_WndProcHandler(window, message, wparam, lparam)) {
        return 1;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

class Menu {
public:
    explicit Menu(HINSTANCE instance) : instance_(instance) {}
    ~Menu() {
        trainer_features::set_menu_window(nullptr);
        if (dx11_ready_) ImGui_ImplDX11_Shutdown();
        if (win32_ready_) ImGui_ImplWin32_Shutdown();
        if (context_) ImGui::DestroyContext(context_);
        if (device_context_) device_context_->ClearState();
        if (window_) DestroyWindow(window_);
        if (class_registered_) UnregisterClassW(gta6master_window_class, instance_);
    }

    HWND window() const { return window_; }

    bool initialize(HWND game) {
        WNDCLASSW cls{};
        cls.lpfnWndProc = menu_proc;
        cls.hInstance = instance_;
        cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        cls.lpszClassName = gta6master_window_class;
        class_registered_ = RegisterClassW(&cls) != 0;
        if (!class_registered_) return false;

        dpi_scale_ = static_cast<float>(GetDpiForWindow(game)) / USER_DEFAULT_SCREEN_DPI;
        if (dpi_scale_ <= 0) dpi_scale_ = 1.0f;
        width_ = std::min(static_cast<int>(840 * dpi_scale_),
            static_cast<int>(GetSystemMetrics(SM_CXSCREEN) * 0.72f));
        height_ = std::min(static_cast<int>(780 * dpi_scale_),
            static_cast<int>(GetSystemMetrics(SM_CYSCREEN) * 0.84f));
        load_preferences();
        // Layered for the menu opacity setting (whole-window alpha; works with the blt-model swap chain).
        window_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_LAYERED, gta6master_window_class,
            i18n::wide(language_, Text::AppTitle),
            WS_POPUP, 0, 0, width_, height_, game, nullptr, instance_, nullptr);
        if (!window_) return false;
        apply_opacity();

        DXGI_SWAP_CHAIN_DESC desc{};
        desc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 2;
        desc.OutputWindow = window_;
        desc.Windowed = TRUE;
        desc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
        HRESULT result = create_device(D3D_DRIVER_TYPE_HARDWARE, desc);
        if (FAILED(result)) result = create_device(D3D_DRIVER_TYPE_WARP, desc);
        if (FAILED(result)) return false;

        ComPtr<ID3D11Texture2D> buffer;
        if (FAILED(swap_chain_->GetBuffer(0, IID_PPV_ARGS(&buffer))) ||
            FAILED(device_->CreateRenderTargetView(buffer.Get(), nullptr, &target_))) return false;
        buffer_width_ = width_;
        buffer_height_ = height_;
        ComPtr<IDXGIFactory> factory;
        if (SUCCEEDED(swap_chain_->GetParent(IID_PPV_ARGS(&factory)))) {
            factory->MakeWindowAssociation(window_, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);
        }

        IMGUI_CHECKVERSION();
        context_ = ImGui::CreateContext();
        menu_search::install(context_);
        auto& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.LogFilename = nullptr;
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        std::wstring windows_directory(MAX_PATH, L'\0');
        const UINT windows_directory_length = GetWindowsDirectoryW(
            windows_directory.data(), static_cast<UINT>(windows_directory.size()));
        if (windows_directory_length > 0 && windows_directory_length < windows_directory.size()) {
            windows_directory.resize(windows_directory_length);
            // ImGui 1.92 looks glyphs up in each merged source in order, so the first font sets the
            // look and later ones only fill in missing scripts. Japanese prefers a Japanese font
            // first, because Chinese fonts draw shared kanji with Chinese glyph shapes.
            const auto load_first = [&](std::initializer_list<const wchar_t*> files) {
                for (const auto* file : files) {
                    ImFontConfig font_config{};
                    font_config.Flags |= ImFontFlags_NoLoadError;
                    font_config.MergeMode = !io.Fonts->Sources.empty();
                    const auto font_path = utf8(windows_directory + L"\\Fonts\\" + file);
                    if (io.Fonts->AddFontFromFileTTF(font_path.c_str(), 16.0f, &font_config)) {
                        gta6master_log::write("Loaded menu font: " + utf8(file));
                        return true;
                    }
                }
                return false;
            };
            const bool japanese_first = i18n::resolve(i18n::load_preference()) == i18n::Language::Japanese;
            if (japanese_first) japanese_font_available_ = load_first({L"YuGothM.ttc", L"meiryo.ttc", L"msgothic.ttc"});
            chinese_font_available_ = load_first({L"msyh.ttc", L"simsun.ttc"});
            if (!japanese_first) japanese_font_available_ = load_first({L"YuGothM.ttc", L"meiryo.ttc", L"msgothic.ttc"});
            arabic_font_available_ = load_first({L"segoeui.ttf", L"tahoma.ttf", L"arial.ttf"});
        }
        if (io.Fonts->Sources.empty()) {
            gta6master_log::write("No system menu font was found. ImGui will use its default font and English labels.");
        }
        refresh_language();
        ImGui::StyleColorsDark();
        auto& style = ImGui::GetStyle();
        style.FontScaleDpi = dpi_scale_;
        style.FontSizeBase = 16.0f;
        style.WindowPadding = ImVec2(20, 16);
        style.ItemSpacing = ImVec2(10, 9);
        style.ItemInnerSpacing = ImVec2(8, 6);
        style.FramePadding = ImVec2(11, 7);
        style.IndentSpacing = 18;
        style.ScrollbarSize = 12;
        style.GrabMinSize = 12;
        style.FrameRounding = 6;
        style.WindowRounding = 12;
        style.ChildRounding = 8;
        style.PopupRounding = 7;
        style.ScrollbarRounding = 8;
        style.GrabRounding = 6;
        style.TabRounding = 6;
        style.WindowBorderSize = 1;
        style.ChildBorderSize = 1;
        style.FrameBorderSize = 0;
        style.Colors[ImGuiCol_Text] = ImVec4(0.91f, 0.94f, 0.98f, 1.0f);
        style.Colors[ImGuiCol_TextDisabled] = ImVec4(0.48f, 0.54f, 0.63f, 1.0f);
        style.Colors[ImGuiCol_WindowBg] = ImVec4(0.055f, 0.067f, 0.086f, 1.0f);
        style.Colors[ImGuiCol_ChildBg] = ImVec4(0.071f, 0.086f, 0.110f, 1.0f);
        style.Colors[ImGuiCol_PopupBg] = ImVec4(0.086f, 0.102f, 0.129f, 0.98f);
        style.Colors[ImGuiCol_Border] = ImVec4(0.17f, 0.21f, 0.27f, 0.75f);
        style.Colors[ImGuiCol_Separator] = ImVec4(0.18f, 0.23f, 0.30f, 0.85f);
        style.Colors[ImGuiCol_FrameBg] = ImVec4(0.11f, 0.14f, 0.18f, 1.0f);
        style.Colors[ImGuiCol_FrameBgHovered] = ImVec4(0.15f, 0.20f, 0.26f, 1.0f);
        style.Colors[ImGuiCol_FrameBgActive] = ImVec4(0.17f, 0.24f, 0.31f, 1.0f);
        style.Colors[ImGuiCol_Button] = ImVec4(0.12f, 0.18f, 0.24f, 1.0f);
        style.Colors[ImGuiCol_ButtonHovered] = ImVec4(0.17f, 0.27f, 0.35f, 1.0f);
        style.Colors[ImGuiCol_ButtonActive] = ImVec4(0.20f, 0.34f, 0.42f, 1.0f);
        style.Colors[ImGuiCol_Header] = ImVec4(0.11f, 0.18f, 0.24f, 1.0f);
        style.Colors[ImGuiCol_HeaderHovered] = ImVec4(0.15f, 0.25f, 0.32f, 1.0f);
        style.Colors[ImGuiCol_HeaderActive] = ImVec4(0.17f, 0.29f, 0.36f, 1.0f);
        style.Colors[ImGuiCol_Tab] = ImVec4(0.08f, 0.11f, 0.15f, 1.0f);
        style.Colors[ImGuiCol_TabHovered] = ImVec4(0.15f, 0.25f, 0.32f, 1.0f);
        style.Colors[ImGuiCol_TabSelected] = ImVec4(0.13f, 0.22f, 0.29f, 1.0f);
        style.Colors[ImGuiCol_TabDimmed] = ImVec4(0.07f, 0.09f, 0.12f, 1.0f);
        style.Colors[ImGuiCol_TabDimmedSelected] = ImVec4(0.10f, 0.16f, 0.21f, 1.0f);
        style.Colors[ImGuiCol_TabSelectedOverline] = ImVec4(0.28f, 0.77f, 0.82f, 1.0f);
        style.Colors[ImGuiCol_CheckMark] = ImVec4(0.31f, 0.82f, 0.84f, 1.0f);
        style.Colors[ImGuiCol_SliderGrab] = ImVec4(0.28f, 0.68f, 0.75f, 1.0f);
        style.Colors[ImGuiCol_SliderGrabActive] = ImVec4(0.42f, 0.83f, 0.86f, 1.0f);
        style.Colors[ImGuiCol_NavHighlight] = ImVec4(0.28f, 0.77f, 0.82f, 0.8f);
        style.ScaleAllSizes(dpi_scale_);
        win32_ready_ = ImGui_ImplWin32_Init(window_);
        dx11_ready_ = win32_ready_ && ImGui_ImplDX11_Init(device_.Get(), device_context_.Get());
        return dx11_ready_;
    }

    void run(HWND game, HANDLE stop) {
        bool previous_menu_primary = key_down(menu_hotkey_primary_);
        bool previous_menu_secondary = key_down(menu_hotkey_secondary_);
        bool previous_escape = false;
        bool previous_waypoint_hotkey = key_down(waypoint_hotkey_);
        while (true) {
            const bool visible = IsWindowVisible(window_) != FALSE;
            // Moving with the controller is drawn at a higher rate, so the page glides evenly.
            const bool moving = visible && !overlay_active_ && (controller_.moving() || pad_navigation::gliding());
            const auto timeout = moving ? 6u : visible ? 12u : 30u;
            const DWORD wait = MsgWaitForMultipleObjects(1, &stop, FALSE, timeout, QS_ALLINPUT);
            if (wait == WAIT_OBJECT_0 || wait == WAIT_FAILED || !IsWindow(game)) break;
            MSG message{};
            while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
                if (message.message == WM_QUIT) return;
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
            // Infinite Focus switched by a Lua script: the hook belongs to this thread.
            if (!focus_lock::apply_request()) game_features::report_status(Text::InfiniteFocusFailed);
            // Game speeds above 1x: the frame timer hook also belongs to this thread.
            if (!world_features::sync_time_scale_hook()) game_features::report_status(Text::GameSpeedFastFailed);
            if (!snow::sync()) game_features::report_status(Text::SnowFailed);
            property_shop::sync();
            player_progress::sync_money_limit();
            if (!phone_shop::sync()) game_features::report_status(Text::PhoneShopFailed);
            apply_autostart();
            // Probes every 2 s until the game has a gamepad reading to hook.
            if (native_invoker::ready()) pad_filter::install(native_invoker::game_image_base());
            const auto foreground = GetForegroundWindow();
            const bool menu_primary = key_down(menu_hotkey_primary_);
            const bool menu_secondary = key_down(menu_hotkey_secondary_);
            const bool escape = key_down(VK_ESCAPE);
            const bool waypoint_hotkey = key_down(waypoint_hotkey_);
            const bool menu_focused = visible && !overlay_active_ && foreground == window_;
            const auto pad = controller_shortcut_ ? controller_.poll(menu_focused) : Controller::Buttons{};
            const bool menu_pressed = (menu_primary && !previous_menu_primary) ||
                (menu_secondary && !previous_menu_secondary) || pad.toggle;
            if (pad.toggle) controller_.discard_navigation();
            if (pad.activity) pad_hints_ = true;
            // B leaves the search like Esc does, also from its text box; an open popup closes first.
            const bool pad_leaves_search = pad.back && foreground == window_ &&
                !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
            // Without a search, B backs out of popups and text fields before it closes the menu.
            const bool pad_back = pad.back && foreground == window_ && !ImGui::IsAnyItemActive() &&
                !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
            // LB / RB switch tabs on the next draw, under the same conditions as B.
            pad_tab_step_ = foreground == window_ && !ImGui::IsAnyItemActive() &&
                !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) ? pad.tab_step : 0;
            const bool escape_pressed = escape && !previous_escape;
            const bool waypoint_pressed = waypoint_hotkey && !previous_waypoint_hotkey;
            const bool playing = foreground == game && !IsIconic(game) &&
                (!IsWindowVisible(window_) || overlay_active_);
            poll_option_hotkeys(game, playing);
            announce_phone_purchase(game, playing);
            // Something in the overlay came or went (the hotkey message, the noclip controls).
            update_noclip_pad();
            const auto wanted_layout = wanted_overlay();
            if (overlay_active_ && wanted_layout != overlay_layout_) {
                if (IsWindowVisible(window_)) show_overlay(game);
                else if (wanted_layout.empty()) hide_overlay();
            }
            previous_menu_primary = menu_primary;
            previous_menu_secondary = menu_secondary;
            previous_escape = escape;
            previous_waypoint_hotkey = waypoint_hotkey;

            if (IsWindowVisible(window_) && overlay_active_) {
                if (menu_pressed && foreground == game) {
                    if (pause_game_before_menu(game)) previous_escape = true;
                    open(game);
                } else if (IsIconic(game) || foreground != game) {
                    ShowWindow(window_, SW_HIDE);
                } else {
                    if (waypoint_pressed) game_features::teleport_to_waypoint();
                    if (FAILED(draw())) break;
                }
            } else if (IsWindowVisible(window_)) {
#if defined(GTA6MASTER_TESTING)
                const bool test_override = test_visibility_override.load();
#else
                constexpr bool test_override = false;
#endif
                // While a text field has focus, the menu keys (Insert, Home, End, Delete...) edit
                // the text instead of closing the menu. Esc still clears or closes.
                // The same while the option hotkey dialog waits for a key.
                const bool typing = (foreground == window_ && ImGui::GetIO().WantTextInput) ||
                    hotkey_capture_.has_value();
                // Esc and B clear an active search before they close the menu.
                if (((escape_pressed && foreground == window_) || pad_leaves_search) && leave_search()) {
                    if (FAILED(draw())) break;
                } else if ((menu_pressed && !typing && (foreground == window_ || foreground == game)) ||
                    (escape_pressed && foreground == window_ && !hotkey_capture_) || pad_back ||
                    close_requested_) {
                    close_requested_ = false;
                    close(game);
                } else if (!test_override &&
                           (IsIconic(game) || (foreground != window_ && foreground != game))) {
                    ShowWindow(window_, SW_HIDE);
                } else if (FAILED(draw())) {
                    break;
                }
            } else if (foreground == game && !IsIconic(game)) {
                if (menu_pressed) {
                    if (pause_game_before_menu(game)) previous_escape = true;
                    open(game);
                } else {
                    if (waypoint_pressed) game_features::teleport_to_waypoint();
                    // A Lua script can switch noclip on without the menu or a hotkey, so its controls
                    // do not wait for an overlay to be there.
                    if (wanted_layout.noclip || (overlay_active_ && !wanted_layout.empty())) {
                        show_overlay(game);
                        if (FAILED(draw())) break;
                    }
                }
            }
            // The game reads a neutral pad while the menu has focus (pad_filter).
            const bool menu_has_input = IsWindowVisible(window_) && !overlay_active_ &&
                GetForegroundWindow() == window_;
            pad_filter::set_blocked(menu_has_input);
            noclip::set_menu_open(menu_has_input);
            check_resume(game, escape);
        }
        close(game, false);
        pad_filter::set_blocked(false);
    }

private:
    // "Pause the game before showing the trainer" is set in the loader's Options menu
    // (HKCU\Software\gta6master\AutoPauseGame). Read on every open so it applies at once.
    static bool auto_pause_enabled() {
        DWORD value{};
        DWORD size = sizeof(value);
        return RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"AutoPauseGame",
                   RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS && value != 0;
    }

    // Waits until the game has run `frames` script frames, but at least `min_ms` and at most
    // `max_ms`. The runner turns keys into pad input that the game samples once per frame, so a
    // fixed delay can end before the game has seen a key. Without the Native runtime (or when
    // the script thread stalls) this falls back to the time limits.
    static void wait_game_frames(int frames, DWORD min_ms, DWORD max_ms) {
        const auto start = GetTickCount64();
        int seen = 0;
        while (seen < frames && GetTickCount64() - start < max_ms) {
            auto done = std::make_shared<std::atomic<bool>>(false);
            if (!native_invoker::queue([done] { done->store(true, std::memory_order_release); })) break;
            while (!done->load(std::memory_order_acquire) && GetTickCount64() - start < max_ms) Sleep(5);
            if (done->load(std::memory_order_acquire)) ++seen;
        }
        const auto elapsed = GetTickCount64() - start;
        if (elapsed < min_ms) Sleep(static_cast<DWORD>(min_ms - elapsed));
    }

    // Taps Esc in the foreground window (the game). The key stays down until the game has run
    // a few frames, and the caller waits again after the release, because the game reads the
    // pad emulated by the runner on its own frame clock.
    static bool send_escape() {
        INPUT input{};
        input.type = INPUT_KEYBOARD;
        input.ki.wVk = VK_ESCAPE;
        input.ki.wScan = static_cast<WORD>(MapVirtualKeyW(VK_ESCAPE, MAPVK_VK_TO_VSC));
        if (SendInput(1, &input, sizeof(input)) != 1) return false;
        wait_game_frames(3, 80, 400);
        input.ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(1, &input, sizeof(input));
        return true;
    }

    // Presses Esc in the game so it opens its pause menu, then keeps the game in front until it
    // has run a few frames after the release. If the trainer took focus earlier, the runner
    // stopped passing input to the game before the pause menu opened. Returns true when Esc
    // was sent.
    //
    // Esc only toggles the pause menu, so nothing is sent while the game is paused already: that
    // would let the world go on behind the menu.
    bool pause_game_before_menu(HWND game) {
        // Opened again right after closing: the game needs up to a second to act on that Esc.
        while (resume_sent_ && native_invoker::game_paused().value_or(false) &&
               GetTickCount64() - resume_sent_ < kPauseSettleMs) Sleep(10);
        const bool still_ours = paused_by_menu_ || resume_sent_ != 0;
        resume_sent_ = 0;
        paused_by_menu_ = false;
        if (!auto_pause_enabled() || GetForegroundWindow() != game) return false;
        if (native_invoker::game_paused().value_or(false)) {
            paused_by_menu_ = still_ours;
            gta6master_log::write(still_ours ?
                "Auto-pause: the game is still paused from the last time the menu was open." :
                "Auto-pause: the game is already paused, so it stays paused after the menu closes.");
            return false;
        }
        if (!send_escape()) {
            gta6master_log::write("Auto-pause: could not send Esc to the game.");
            return false;
        }
        wait_game_frames(6, 200, 800);
        paused_by_menu_ = true;
        pause_sent_ = GetTickCount64();
        gta6master_log::write("Auto-pause: sent Esc to the game before showing the menu.");
        return true;
    }

    // Undoes pause_game_before_menu when the menu closes: Esc again once the game has focus.
    void resume_game_after_menu(HWND game) {
        if (!paused_by_menu_) return;
        if (!IsWindow(game) || IsIconic(game)) return;
        // The Esc has to reach the game like one from the keyboard: as a pad button too.
        pad_filter::set_blocked(false);
        Sleep(120); // Give the game a moment to take focus.
        if (GetForegroundWindow() != game) {
            gta6master_log::write("Auto-pause: the game is not in front after closing the menu, so it was not resumed.");
            return;
        }
        paused_by_menu_ = false;
        while (!native_invoker::game_paused().value_or(true) &&
               GetTickCount64() - pause_sent_ < kPauseSettleMs) Sleep(10);
        if (!native_invoker::game_paused().value_or(true)) {
            gta6master_log::write("Auto-pause: the game is not paused any more, so no Esc was sent.");
            return;
        }
        if (!send_escape()) {
            gta6master_log::write("Auto-pause: could not send Esc to resume the game.");
            return;
        }
        gta6master_log::write("Auto-pause: sent Esc to resume the game after closing the menu.");
        resume_sent_ = GetTickCount64();
        resume_retries_ = 0;
    }

    // Every pass of the loop: did the game really resume? An Esc can get lost, and the game then
    // stands still until the menu is opened and closed again.
    void check_resume(HWND game, bool escape) {
        const auto paused = native_invoker::game_paused();
        const bool menu_open = IsWindowVisible(window_) && !overlay_active_;
        // The player left the pause menu without the trainer: a later pause is not the menu's.
        if (!menu_open && paused == false) paused_by_menu_ = false;
        if (!resume_sent_) return;
        const auto now = GetTickCount64();
        if (!paused) {
            resume_sent_ = 0;
        } else if (!*paused) {
            gta6master_log::write("Auto-pause: the game resumed " + std::to_string(now - resume_sent_) +
                " ms after Esc number " + std::to_string(resume_retries_ + 1) + ".");
            resume_sent_ = 0;
        } else if (menu_open || GetForegroundWindow() != game) {
            resume_sent_ = 0;
        } else {
            // A press of the player's own is given the same time as ours.
            XINPUT_GAMEPAD pad{};
            if (escape || (pad_filter::latest(pad) && (pad.wButtons & (XINPUT_GAMEPAD_START | XINPUT_GAMEPAD_B))))
                resume_sent_ = now;
            if (now - resume_sent_ < kResumeRetryMs) return;
            if (resume_retries_ >= 2 || !send_escape()) {
                gta6master_log::write("Auto-pause: the game is still paused.");
                resume_sent_ = 0;
                return;
            }
            ++resume_retries_;
            resume_sent_ = GetTickCount64();
            gta6master_log::write("Auto-pause: the game was still paused, sent Esc again.");
        }
    }

    // Falls back to English when the language's script has no loaded font. Latin languages also
    // need a system font: the ImGui default font lacks some accented letters (ő, ş and so on).
    void refresh_language() {
        const auto wanted = i18n::resolve(i18n::load_preference());
        bool drawable = !ImGui::GetIO().Fonts->Sources.empty();
        if (wanted == i18n::Language::SimplifiedChinese) drawable = chinese_font_available_;
        else if (wanted == i18n::Language::Japanese) drawable = japanese_font_available_ || chinese_font_available_;
        else if (wanted == i18n::Language::Arabic) drawable = arabic_font_available_;
        language_ = drawable ? wanted : i18n::Language::English;
        phone_shop::set_language(wanted);
    }

    void load_preferences() {
        DWORD value{};
        DWORD size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"VehicleSpeedUnit",
                RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS && value <= 1)
            speed_unit_ = static_cast<int>(value);
        value = 0;
        size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"VehicleSpeedometerOverlay",
                RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS)
            overlay_enabled_ = value != 0;
        value = 0;
        size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"ControllerShortcut",
                RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS)
            controller_shortcut_ = value != 0;
        value = 0;
        size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"MenuOpacity",
                RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS &&
                value >= static_cast<DWORD>(kMinOpacity) && value <= 100)
            menu_opacity_ = static_cast<int>(value);
        value = 0;
        size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"GameSpeed",
                RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS && value >= 10 && value <= 200)
            world_features::set_time_scale_target(static_cast<float>(value) / 100.0f);

        const auto load_hotkey = [](const wchar_t* name, UINT fallback) {
            DWORD stored{};
            DWORD stored_size = sizeof(stored);
            if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", name,
                    RRF_RT_REG_DWORD, nullptr, &stored, &stored_size) != ERROR_SUCCESS)
                return fallback;
            const auto found = std::find(std::begin(menu_hotkey_options), std::end(menu_hotkey_options), stored);
            return found == std::end(menu_hotkey_options) ? fallback : static_cast<UINT>(stored);
        };
        value = 0;
        size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"SuperJumpHeight",
                RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS && value >= 2 && value <= 50)
            super_jump_height_ = static_cast<float>(value);
        super_jump::set_height(super_jump_height_);
        value = 0;
        size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"NoclipSpeed",
                RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS && value >= 1 && value <= 100)
            noclip_speed_ = static_cast<float>(value) / 10.0f;
        noclip::set_speed(noclip_speed_);
        value = 0;
        size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"NoclipTransparency",
                RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS && value <= 100)
            noclip_transparency_ = static_cast<int>(value);
        noclip::set_transparency(noclip_transparency_);
        const auto load_percent = [](const wchar_t* name, float& amount) {
            DWORD percent{}, bytes = sizeof(percent);
            if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", name, RRF_RT_REG_DWORD, nullptr,
                    &percent, &bytes) == ERROR_SUCCESS && percent >= 10 && percent <= 100)
                amount = static_cast<float>(percent);
        };
        // Stored as percent + 100, so 100 is the character's own body.
        for (int character = 0; character < body_shape::character_count; ++character) {
            const auto load_shape = [](const wchar_t* name, int& percent) {
                DWORD stored{}, bytes = sizeof(stored);
                if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", name, RRF_RT_REG_DWORD, nullptr,
                        &stored, &bytes) == ERROR_SUCCESS && stored <= 200)
                    percent = static_cast<int>(stored) - 100;
            };
            body_controls::Shape shape;
            load_shape(body_fat_preferences_[character], shape.fat);
            load_shape(body_muscle_preferences_[character], shape.muscle);
            body_shape::set_shape(character, shape);
        }
        load_percent(L"SnowFalling", snow_falling_);
        load_percent(L"SnowGround", snow_ground_);
        snow::set_falling(snow_falling_ / 100.0f);
        snow::set_ground(snow_ground_ / 100.0f);
        value = 0;
        size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"ExplosiveAmmoType",
                RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS && value <= 80)
            explosive_ammo_type_ = static_cast<int>(value);
        game_features::set_explosive_ammo_type(explosive_ammo_type_);
        value = 0;
        size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"ExplosiveAmmoSize",
                RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS && value >= 1 && value <= 100)
            explosive_ammo_size_ = static_cast<float>(value) / 10.0f;
        game_features::set_explosive_ammo_size(explosive_ammo_size_);
        value = 0;
        size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"RemoveTrackerSpawned",
                RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS)
            spawn_remove_tracker_ = value != 0;
        trainer_features::set_remove_tracker_on_spawn(spawn_remove_tracker_);

        value = 0;
        size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"PhoneShopFilter",
                RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS && value <= property_catalog::category_count)
            phone_shop_filter_ = static_cast<int>(value);
        phone_shop::set_page(phone_shop_filter_, phone_shop_page_);

        size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"ShopAutoCollect",
                RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS)
            shop_auto_collect_ = value != 0;
        property_shop::set_auto_collect(shop_auto_collect_);

        load_option_hotkeys();  // Before the favorites: they save defaults of their own, see first_run.
        load_favorites();
        load_recent_searches();
        load_vehicle_lists();
        load_paint_preferences();
        menu_hotkey_primary_ = load_hotkey(L"MenuHotkeyPrimary", VK_INSERT);
        menu_hotkey_secondary_ = load_hotkey(L"MenuHotkeySecondary", VK_HOME);
        waypoint_hotkey_ = load_hotkey(L"WaypointHotkey", VK_END);
        if (menu_hotkey_primary_ == menu_hotkey_secondary_) {
            const auto replacement = std::find_if(std::begin(menu_hotkey_options), std::end(menu_hotkey_options),
                [this](UINT key) { return key != menu_hotkey_primary_; });
            if (replacement != std::end(menu_hotkey_options)) menu_hotkey_secondary_ = *replacement;
        }
        if (waypoint_hotkey_ == menu_hotkey_primary_ || waypoint_hotkey_ == menu_hotkey_secondary_) {
            const auto replacement = std::find_if(std::begin(menu_hotkey_options), std::end(menu_hotkey_options),
                [this](UINT key) { return key != menu_hotkey_primary_ && key != menu_hotkey_secondary_; });
            if (replacement != std::end(menu_hotkey_options)) waypoint_hotkey_ = *replacement;
        }
    }

    void save_preference(const wchar_t* name, DWORD value) {
        HKEY key{};
        if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\gta6master", 0, nullptr, 0,
                KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) {
            gta6master_log::write("Could not save preference " + utf8(name) + ".");
            return;
        }
        const auto result = RegSetValueExW(key, name, 0, REG_DWORD,
            reinterpret_cast<const BYTE*>(&value), sizeof(value));
        RegCloseKey(key);
        if (result != ERROR_SUCCESS)
            gta6master_log::write("Could not save preference " + utf8(name) + ".");
    }

    // Stored as a percentage (10-200) so the registry value is easy to read.
    void save_game_speed() {
        save_preference(L"GameSpeed", static_cast<DWORD>(std::lround(world_features::time_scale_target() * 100.0f)));
    }

    // A new installation (no Favorites value yet) starts with these favorites. Autostart stays
    // off by default, so they are only listed, not switched on.
    static constexpr const char* default_favorites[]{"auto_repair", "infinite_ammo_all", "infinite_ammo_clip",
        "infinite_ammo", "never_wanted", "nitro", "vehicle_invincible", "bulletproof_tyres", "infinite_fuel",
        "game_speed", "no_random_police", "fast_run", "keep_vitals", "auto_waypoint", "god_mode"};

    void load_favorites() {
        favorites_.clear();
        DWORD size{};
        const auto status = RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"Favorites",
            RRF_RT_REG_SZ, nullptr, nullptr, &size);
        if (status == ERROR_FILE_NOT_FOUND) {
            for (const auto* id : default_favorites) {
                const auto option = option_from_id(id);
                if (!option) {
                    gta6master_log::write(std::string("Default favorite ") + id + " is not a known option.");
                } else if (!is_favorite(*option)) {
                    favorites_.push_back(*option);
                }
            }
            save_favorites();
            gta6master_log::write("Favorites: new installation, added " + std::to_string(favorites_.size()) +
                " default favorite(s).");
        } else if (status == ERROR_SUCCESS && size > sizeof(wchar_t)) {
            std::wstring stored(size / sizeof(wchar_t), L'\0');
            if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"Favorites",
                    RRF_RT_REG_SZ, nullptr, stored.data(), &size) == ERROR_SUCCESS) {
                stored.resize(wcsnlen(stored.c_str(), stored.size()));
                const auto ids = utf8(stored);
                std::size_t start = 0;
                while (start <= ids.size()) {
                    const auto end = std::min(ids.find(',', start), ids.size());
                    if (const auto option = option_from_id(std::string_view(ids).substr(start, end - start));
                        option && !is_favorite(*option))
                        favorites_.push_back(*option);
                    start = end + 1;
                }
            }
        }
        DWORD value{};
        size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"FavoritesAutostart",
                RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS)
            favorites_autostart_ = value != 0;
        if (favorites_autostart_) {
            // Noclip never switches itself on: the game would start with a frozen, see-through character.
            for (const auto option : favorites_)
                if (option != Option::Noclip) autostart_pending_.push_back({option});
            if (!autostart_pending_.empty())
                gta6master_log::write("Favorites auto-start: " + std::to_string(autostart_pending_.size()) +
                    " option(s) will be turned on when the game is ready.");
        }
    }

    void save_favorites() {
        std::wstring ids;
        for (const auto option : favorites_) {
            if (!ids.empty()) ids += L',';
            for (const char* c = option_spec(option).id; *c; ++c) ids += static_cast<wchar_t>(*c);
        }
        const auto bytes = static_cast<DWORD>((ids.size() + 1) * sizeof(wchar_t));
        if (RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"Favorites", REG_SZ,
                ids.c_str(), bytes) != ERROR_SUCCESS)
            gta6master_log::write("Could not save preference Favorites.");
    }

    // REG_MULTI_SZ, most recent first.
    void load_recent_searches() {
        recent_searches_.clear();
        DWORD size{};
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"RecentSearches",
                RRF_RT_REG_MULTI_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS || size <= sizeof(wchar_t))
            return;
        std::wstring stored(size / sizeof(wchar_t), L'\0');
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"RecentSearches",
                RRF_RT_REG_MULTI_SZ, nullptr, stored.data(), &size) != ERROR_SUCCESS)
            return;
        stored.resize(size / sizeof(wchar_t));
        std::size_t start = 0;
        while (start < stored.size() && stored[start] != L'\0' && recent_searches_.size() < recent_search_limit) {
            const auto end = std::min(stored.find(L'\0', start), stored.size());
            recent_searches_.push_back(utf8(stored.substr(start, end - start)));
            start = end + 1;
        }
    }

    void save_recent_searches() {
        std::wstring data;
        for (const auto& entry : recent_searches_) {
            data += wide_text(entry);
            data += L'\0';
        }
        data += L'\0';
        const auto bytes = static_cast<DWORD>(data.size() * sizeof(wchar_t));
        if (RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"RecentSearches", REG_MULTI_SZ,
                data.c_str(), bytes) != ERROR_SUCCESS)
            gta6master_log::write("Could not save preference RecentSearches.");
    }

    bool is_favorite(Option option) const {
        return std::find(favorites_.begin(), favorites_.end(), option) != favorites_.end();
    }

    void toggle_favorite(Option option) {
        const auto found = std::find(favorites_.begin(), favorites_.end(), option);
        if (found == favorites_.end()) favorites_.push_back(option);
        else favorites_.erase(found);
        save_favorites();
    }

    bool autostart_pending(Option option) const {
        return std::any_of(autostart_pending_.begin(), autostart_pending_.end(),
            [option](const AutostartEntry& entry) { return entry.option == option; });
    }

    // Star + checkbox for a registered on/off option. Returns true when the checkbox was clicked.
    bool option_checkbox(Option option) {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        const auto& spec = option_spec(option);
        ImGui::PushID(spec.id);
        const bool favorite = is_favorite(option);
        if (favorite_star(favorite, text(favorite ? Text::FavoriteRemove : Text::FavoriteAdd)))
            toggle_favorite(option);
        ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
        bool value = spec.enabled();
        ImGui::BeginDisabled(!spec.available());
        const bool clicked = ImGui::Checkbox(text(spec.label), &value);
        if (clicked) spec.set(value);
        if (pad_favorite_pressed()) toggle_favorite(option);
        ImGui::EndDisabled();
        hotkey_context_menu(option);
        ImGui::PopID();
        return clicked;
    }

    // Button for a registered action; right-click gives it a hotkey, as for the options.
    bool action_button(Action action) {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        const auto& spec = action_spec(action);
        ImGui::PushID(spec.id);
        ImGui::BeginDisabled(!spec.available());
        const bool clicked = ImGui::Button(text(spec.label));
        if (clicked) spec.run();
        ImGui::EndDisabled();
        hotkey_context_menu(action);
        ImGui::PopID();
        return clicked;
    }

    // After the last item: its right-click menu (Set hotkey, Remove hotkey) and its key, if any.
    void hotkey_context_menu(HotkeyTarget target) {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        const auto* hotkey = option_hotkey(target);
        if (ImGui::BeginPopupContextItem("option_hotkey_menu")) {
            if (ImGui::MenuItem(text(Text::OptionHotkeySet))) begin_hotkey_capture(target);
            if (hotkey && ImGui::MenuItem(text(Text::OptionHotkeyRemove))) remove_option_hotkey(target);
            ImGui::EndPopup();
        }
        if (hotkey) {
            ImGui::SameLine();
            ImGui::TextDisabled("[%s]", hotkey_name(hotkey->key, hotkey->modifiers).c_str());
        }
    }

    // ---- Option hotkeys ----------------------------------------------------------------------

    const OptionHotkey* option_hotkey(HotkeyTarget target) const {
        for (const auto& hotkey : option_hotkeys_)
            if (hotkey.target == target) return &hotkey;
        return nullptr;
    }

    // Written by the loader (src/loader_gui.cpp) and by the language menu both share.
    static constexpr const wchar_t* loader_values[]{L"AutoAttachVodka", L"AutoPauseGame",
        L"AutoUpdateCheck", L"SkippedUpdate", L"Language"};

    bool hotkey_reserved(UINT key, UINT modifiers) const {
        return modifiers == 0 &&
            (key == menu_hotkey_primary_ || key == menu_hotkey_secondary_ || key == waypoint_hotkey_);
    }

    // True when the trainer was never used on this Windows account: no preference of the menu is saved
    // and no log of an earlier run is there. The loader's own values do not count, because it can
    // write them before the first injection.
    static bool first_run() {
        HKEY key{};
        if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\gta6master", 0, KEY_QUERY_VALUE, &key) == ERROR_SUCCESS) {
            bool used = false;
            for (DWORD index = 0; !used; ++index) {
                wchar_t name[256]{};
                DWORD length = static_cast<DWORD>(std::size(name));
                const auto result = RegEnumValueW(key, index, name, &length, nullptr, nullptr, nullptr, nullptr);
                if (result == ERROR_NO_MORE_ITEMS) break;
                used = result != ERROR_SUCCESS || std::none_of(std::begin(loader_values), std::end(loader_values),
                    [&](const wchar_t* value) { return _wcsicmp(value, name) == 0; });
            }
            RegCloseKey(key);
            if (used) return false;
        }
        const std::filesystem::path log(gta6master_log::file_path());
        if (log.empty()) return false;
        std::error_code failure;
        for (std::filesystem::directory_iterator file(log.parent_path(), failure), end; !failure && file != end;
                file.increment(failure))
            if (file->path().extension() == L".log" && _wcsicmp(file->path().filename().c_str(), log.filename().c_str()) != 0)
                return false;
        return !failure;
    }

    // Ctrl+F1 to Ctrl+F4 teleport to the contacts. Only for new players: a key that suddenly
    // teleports would surprise the others.
    void set_default_hotkeys() {
        constexpr Action contacts[]{Action::TeleportYasmani, Action::TeleportTyrone,
            Action::TeleportRandy, Action::TeleportMoses};
        for (std::size_t i = 0; i < std::size(contacts); ++i)
            option_hotkeys_.push_back({contacts[i], VK_F1 + static_cast<UINT>(i), kHotkeyCtrl});
        save_option_hotkeys();
        gta6master_log::write("Option hotkeys: first run, Ctrl+F1 to Ctrl+F4 teleport to the contacts.");
    }

    // "god_mode=7A,super_jump=178": the id, then (modifiers << 8 | key) in hex.
    void load_option_hotkeys() {
        option_hotkeys_.clear();
        DWORD size{};
        const auto found = RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"OptionHotkeys", RRF_RT_REG_SZ,
            nullptr, nullptr, &size);
        // An empty value stays empty: the player removed them all.
        if (found == ERROR_FILE_NOT_FOUND && first_run()) set_default_hotkeys();
        if (found != ERROR_SUCCESS || size <= sizeof(wchar_t)) return;
        std::wstring stored(size / sizeof(wchar_t), L'\0');
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"OptionHotkeys", RRF_RT_REG_SZ,
                nullptr, stored.data(), &size) != ERROR_SUCCESS)
            return;
        stored.resize(wcsnlen(stored.c_str(), stored.size()));
        const auto entries = utf8(stored);
        std::size_t start = 0;
        while (start < entries.size()) {
            const auto end = std::min(entries.find(',', start), entries.size());
            const auto entry = std::string_view(entries).substr(start, end - start);
            start = end + 1;
            const auto equals = entry.find('=');
            if (equals == std::string_view::npos) continue;
            const auto target = hotkey_target_from_id(entry.substr(0, equals));
            const auto code = std::string(entry.substr(equals + 1));
            char* parsed_end{};
            const auto value = std::strtoul(code.c_str(), &parsed_end, 16);
            if (!target || code.empty() || *parsed_end) continue;
            const UINT key = value & 0xFF, modifiers = (value >> 8) & 7;
            if (!hotkey_key_allowed(key) || option_hotkey(*target)) continue;
            option_hotkeys_.push_back({*target, key, modifiers});
        }
        if (!option_hotkeys_.empty())
            gta6master_log::write("Option hotkeys: " + std::to_string(option_hotkeys_.size()) + " loaded.");
    }

    void save_option_hotkeys() {
        std::wstring data;
        for (const auto& hotkey : option_hotkeys_) {
            wchar_t code[16]{};
            swprintf(code, std::size(code), L"%X", (hotkey.modifiers << 8) | hotkey.key);
            if (!data.empty()) data += L',';
            for (const char* c = hotkey_target_id(hotkey.target); *c; ++c) data += static_cast<wchar_t>(*c);
            data += L'=';
            data += code;
        }
        const auto bytes = static_cast<DWORD>((data.size() + 1) * sizeof(wchar_t));
        if (RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\gta6master", L"OptionHotkeys", REG_SZ,
                data.c_str(), bytes) != ERROR_SUCCESS)
            gta6master_log::write("Could not save preference OptionHotkeys.");
    }

    // One hotkey per option or action, one per key: the new one replaces both.
    void set_option_hotkey(HotkeyTarget target, UINT key, UINT modifiers) {
        std::erase_if(option_hotkeys_, [&](const OptionHotkey& hotkey) {
            return hotkey.target == target || (hotkey.key == key && hotkey.modifiers == modifiers);
        });
        option_hotkeys_.push_back({target, key, modifiers});
        option_hotkey_down_.clear();
        save_option_hotkeys();
        gta6master_log::write("Option hotkey " + hotkey_name(key, modifiers) +
            (std::holds_alternative<Action>(target) ? " now runs " : " now switches ") +
            hotkey_target_id(target) + ".");
    }

    void remove_option_hotkey(HotkeyTarget target) {
        if (!std::erase_if(option_hotkeys_, [target](const OptionHotkey& hotkey) { return hotkey.target == target; }))
            return;
        option_hotkey_down_.clear();
        save_option_hotkeys();
        gta6master_log::write(std::string("Option hotkey removed from ") + hotkey_target_id(target) + ".");
    }

    void begin_hotkey_capture(HotkeyTarget target) {
        hotkey_capture_ = target;
        hotkey_capture_armed_ = false;
        hotkey_capture_reserved_ = false;
        hotkey_capture_open_ = true;
    }

    // Main window, every frame: the "press a key" dialog. It waits until every key is up, then
    // takes the next allowed key with the modifiers held at that moment.
    void draw_hotkey_capture() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        if (!hotkey_capture_) return;
        const auto title = visible_label(text(Text::OptionHotkeySet)) + "###option_hotkey_capture";
        if (hotkey_capture_open_) {
            ImGui::OpenPopup(title.c_str());
            hotkey_capture_open_ = false;
        }
        if (!ImGui::BeginPopupModal(title.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            hotkey_capture_.reset();
            return;
        }
        const auto label = visible_label(text(hotkey_target_label(*hotkey_capture_)));
        ImGui::PushTextWrapPos(420.0f * dpi_scale_);
        ImGui::Text(text(Text::OptionHotkeyCapture), label.c_str());
        if (hotkey_capture_reserved_)
            ImGui::TextColored(ImVec4(0.95f, 0.55f, 0.30f, 1.0f), "%s", text(Text::OptionHotkeyReserved));
        ImGui::PopTextWrapPos();
        bool done = ImGui::Button(text(Text::OptionHotkeyCancel));
        UINT pressed = 0;
        bool any_down = key_down(VK_ESCAPE);
        for (UINT key = 1; key < 0xFF; ++key) {
            if (!hotkey_key_allowed(key) || !key_down(static_cast<int>(key))) continue;
            any_down = true;
            if (!pressed) pressed = key;
        }
        if (!hotkey_capture_armed_) {
            hotkey_capture_armed_ = !any_down;
        } else if (key_down(VK_ESCAPE)) {
            done = true;
        } else if (pressed) {
            const UINT modifiers = held_hotkey_modifiers();
            if (hotkey_reserved(pressed, modifiers)) {
                hotkey_capture_reserved_ = true;
                hotkey_capture_armed_ = false;
            } else {
                set_option_hotkey(*hotkey_capture_, pressed, modifiers);
                done = true;
            }
        }
        if (done) {
            hotkey_capture_.reset();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    // Menu thread, every loop: switches an option when its hotkey goes down while the game has
    // focus and the menu is closed. Key states are tracked always, so a key held while the menu
    // closes does not fire.
    void poll_option_hotkeys(HWND game, bool live) {
        if (option_hotkey_down_.size() != option_hotkeys_.size())
            option_hotkey_down_.assign(option_hotkeys_.size(), true);
        const UINT modifiers = held_hotkey_modifiers();
        std::optional<std::size_t> fire;
        for (std::size_t i = 0; i < option_hotkeys_.size(); ++i) {
            const auto& hotkey = option_hotkeys_[i];
            const bool down = key_down(static_cast<int>(hotkey.key));
            const bool pressed = down && !option_hotkey_down_[i];
            option_hotkey_down_[i] = down;
            if (!live || !pressed || fire || hotkey_reserved(hotkey.key, hotkey.modifiers)) continue;
            if (hotkey.modifiers == modifiers) {
                fire = i;
            } else if (hotkey.modifiers == 0 &&
                       std::none_of(option_hotkeys_.begin(), option_hotkeys_.end(), [&](const OptionHotkey& other) {
                           return other.key == hotkey.key && other.modifiers == modifiers;
                       })) {
                fire = i;
            }
        }
        if (fire) switch_option_from_hotkey(game, option_hotkeys_[*fire]);
    }

    void switch_option_from_hotkey(HWND game, const OptionHotkey& hotkey) {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        const auto key = hotkey_name(hotkey.key, hotkey.modifiers);
        char message[256]{};
        bool ok = false;
        if (const auto* action = std::get_if<Action>(&hotkey.target)) {
            const auto& spec = action_spec(*action);
            const auto label = visible_label(text(spec.label));
            if (!spec.available()) {
                snprintf(message, sizeof(message), text(Text::OptionHotkeyUnavailable), label.c_str());
                gta6master_log::write("Option hotkey " + key + ": " + spec.id + " is not available.");
            } else if (spec.run()) {
                ok = true;
                snprintf(message, sizeof(message), "%s", label.c_str());
                gta6master_log::write("Option hotkey " + key + " ran " + spec.id + ".");
            } else {
                snprintf(message, sizeof(message), text(Text::ActionHotkeyFailed), label.c_str());
                gta6master_log::write("Option hotkey " + key + ": " + spec.id + " could not start.");
            }
            show_toast(game, message, ok);
            return;
        }
        const auto& spec = option_spec(std::get<Option>(hotkey.target));
        const auto label = visible_label(text(spec.label));
        if (!spec.available()) {
            snprintf(message, sizeof(message), text(Text::OptionHotkeyUnavailable), label.c_str());
            gta6master_log::write("Option hotkey " + key + ": " + spec.id + " is not available.");
        } else {
            const bool wanted = !spec.enabled();
            if (!wanted && std::get<Option>(hotkey.target) == Option::Noclip && (hotkey.modifiers & kHotkeyCtrl))
                noclip::ctrl_was_for_hotkey();
            if (spec.set(wanted)) {
                ok = true;
                snprintf(message, sizeof(message), "%s: %s", label.c_str(), text(wanted ? Text::On : Text::Off));
                gta6master_log::write("Option hotkey " + key + " switched " + spec.id + (wanted ? " on." : " off."));
            } else {
                snprintf(message, sizeof(message), text(Text::OptionHotkeyFailed), label.c_str());
                gta6master_log::write("Option hotkey " + key + ": " + spec.id + " could not be switched.");
            }
        }
        show_toast(game, message, ok);
    }

    // The overlay's short message after a hotkey or a purchase in the phone.
    void show_toast(HWND game, const char* message, bool ok, ULONGLONG duration = 1800) {
        toast_text_ = message;
        toast_ok_ = ok;
        toast_until_ = GetTickCount64() + duration;
        show_overlay(game);
    }

    // The app only says "Sold"; this says where the player finds it.
    void announce_phone_purchase(HWND game, bool playing) {
        const auto purchase = property_shop::take_phone_purchase();
        if (!purchase || !playing) return;
        char message[256];
        snprintf(message, sizeof(message),
            i18n::utf8(language_, purchase->paid ? Text::PhonePurchaseDone : Text::PhonePurchaseNotPaid),
            property_shop::name(purchase->good, language_).c_str());
        show_toast(game, message, purchase->paid, 6000);
    }

    bool toast_visible() const { return toast_until_ && GetTickCount64() < toast_until_; }

    void hide_overlay() {
        overlay_active_ = false;
        overlay_layout_ = {};
        RemovePropW(window_, L"gta6master.speedometer.overlay");
        ShowWindow(window_, SW_HIDE);
    }

    // Section header inside a tab. The search shows it next to the controls below it.
    void section(const char* label) {
        ImGui::SeparatorText(label);
        menu_search::set_section(label);
    }

    // Menu thread: switches on favorites one at a time once the Native runtime is ready.
    void apply_autostart() {
        if (autostart_pending_.empty()) return;
        const auto now = GetTickCount64();
        if (!native_invoker::ready()) {
            autostart_ready_since_ = 0;
            return;
        }
        if (!autostart_ready_since_) autostart_ready_since_ = now;
        // Loading a save cuts its money to the game's limits, so this one can't wait: the player may still be in the main
        // menu now. It only sets a flag and needs no action queue.
        if (const auto limit = std::find_if(autostart_pending_.begin(), autostart_pending_.end(),
                [](const AutostartEntry& entry) { return entry.option == Option::NoMoneyLimit; });
            limit != autostart_pending_.end() && option_spec(Option::NoMoneyLimit).set(true)) {
            gta6master_log::write("Favorites auto-start turned on no_money_limit.");
            autostart_pending_.erase(limit);
        }
        // Give the runtime a moment to settle after it reports ready.
        if (now - autostart_ready_since_ < 3000 || now < next_autostart_) return;
        next_autostart_ = now + 250;
        if (now - autostart_ready_since_ > 180000) {
            for (const auto& entry : autostart_pending_)
                gta6master_log::write(std::string("Favorites auto-start gave up on ") +
                    option_spec(entry.option).id + ": the option did not become available.");
            autostart_pending_.clear();
            return;
        }
        if (game_features::queue_busy()) return;
        for (auto entry = autostart_pending_.begin(); entry != autostart_pending_.end();) {
            const auto& spec = option_spec(entry->option);
            if (spec.enabled()) {
                gta6master_log::write(std::string("Favorites auto-start turned on ") + spec.id + ".");
                entry = autostart_pending_.erase(entry);
                continue;
            }
            if (entry->attempts >= 5) {
                gta6master_log::write(std::string("Favorites auto-start could not turn on ") + spec.id +
                    " after 5 attempts.");
                entry = autostart_pending_.erase(entry);
                continue;
            }
            if (now < entry->next_try || !spec.available()) {
                ++entry;
                continue;
            }
            ++entry->attempts;
            entry->next_try = now + 2000;
            // Most options go through the single-slot action queue: start one per pass.
            if (spec.set(true)) break;
            ++entry;
        }
    }

    HRESULT create_device(D3D_DRIVER_TYPE driver, const DXGI_SWAP_CHAIN_DESC& desc) {
        return D3D11CreateDeviceAndSwapChain(nullptr, driver, nullptr, 0, nullptr, 0,
            D3D11_SDK_VERSION, &desc, swap_chain_.ReleaseAndGetAddressOf(),
            device_.ReleaseAndGetAddressOf(), nullptr, device_context_.ReleaseAndGetAddressOf());
    }

    void open(HWND game) {
        trainer_features::set_menu_window(window_);
        close_requested_ = false;
        const bool was_open = IsWindowVisible(window_) && !overlay_active_;
        overlay_active_ = false;
        RemovePropW(window_, L"gta6master.speedometer.overlay");
        set_window_interactive(true);
        set_gamepad_navigation(controller_shortcut_);
        if (!resize_window(width_, height_)) return;
        RECT bounds{};
        if (!GetWindowRect(game, &bounds)) return;
        MONITORINFO monitor{sizeof(MONITORINFO)};
        if (!GetMonitorInfoW(MonitorFromWindow(game, MONITOR_DEFAULTTONEAREST), &monitor)) return;
        const auto& work = monitor.rcWork;
        const auto x = std::clamp((bounds.left + bounds.right - width_) / 2,
            work.left, std::max(work.left, work.right - width_));
        const auto y = std::clamp((bounds.top + bounds.bottom - height_) / 2,
            work.top, std::max(work.top, work.bottom - height_));
        SetWindowPos(window_, HWND_NOTOPMOST, x, y, width_, height_, SWP_SHOWWINDOW);
        SetForegroundWindow(window_);
        refresh_language();
        if (!was_open) lua_scripts::emit_event("menu.open");
        draw();
    }

    // Gamepad navigation only while the menu is open: the speedometer overlay is drawn by the
    // same ImGui context while the player drives with the controller.
    void set_gamepad_navigation(bool enabled) {
        if (!context_) return;
        auto& io = ImGui::GetIO();
        if (enabled) io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
        else io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableGamepad;
    }

    void close(HWND game, bool allow_overlay = true) {
        set_gamepad_navigation(false);
        const bool was_open = IsWindowVisible(window_) && !overlay_active_;
        if (was_open) lua_scripts::emit_event("menu.close");
        const bool had_focus = GetForegroundWindow() == window_;
        // Closed with Esc: wait (briefly) for the key to be released before the game gets focus
        // back, so the game does not read it as a press of its own.
        if (was_open && had_focus)
            for (int i = 0; i < 50 && key_down(VK_ESCAPE); ++i) Sleep(10);
        if (allow_overlay && !wanted_overlay().empty() && IsWindow(game) && !IsIconic(game)) {
            show_overlay(game);
            if (had_focus) SetForegroundWindow(game);
        } else {
            overlay_active_ = false;
            if (had_focus && IsWindow(game)) SetForegroundWindow(game);
            ShowWindow(window_, SW_HIDE);
        }
        if (was_open) resume_game_after_menu(game);
    }

    // Menu and overlay opacity (Settings tab, HKCU\Software\gta6master\MenuOpacity, percent).
    static constexpr int kMinOpacity = 40;
    void apply_opacity() {
        const int percent = std::clamp(menu_opacity_, kMinOpacity, 100);
        SetLayeredWindowAttributes(window_, 0, static_cast<BYTE>(percent * 255 / 100), LWA_ALPHA);
    }

    void set_window_interactive(bool interactive) {
        auto extended_style = static_cast<LONG_PTR>(GetWindowLongPtrW(window_, GWL_EXSTYLE));
        if (interactive) extended_style &= ~static_cast<LONG_PTR>(WS_EX_NOACTIVATE);
        else extended_style |= WS_EX_NOACTIVATE;
        SetWindowLongPtrW(window_, GWL_EXSTYLE, extended_style);
    }

    bool resize_window(int width, int height) {
        if (width == buffer_width_ && height == buffer_height_) return true;
        target_.Reset();
        device_context_->OMSetRenderTargets(0, nullptr, nullptr);
        if (FAILED(swap_chain_->ResizeBuffers(0, static_cast<UINT>(width), static_cast<UINT>(height),
                DXGI_FORMAT_UNKNOWN, 0))) return false;
        ComPtr<ID3D11Texture2D> buffer;
        if (FAILED(swap_chain_->GetBuffer(0, IID_PPV_ARGS(&buffer))) ||
            FAILED(device_->CreateRenderTargetView(buffer.Get(), nullptr, &target_))) return false;
        buffer_width_ = width;
        buffer_height_ = height;
        return true;
    }

    // Key and button hints: small key caps, each group followed by what it does.
    struct Hint {
        std::vector<std::string> chips;
        std::string label;
    };

    // Works outside a frame too, for the size of the overlay window.
    static float hint_text_width(const std::string& value, float font_size) {
        return std::ceil(ImGui::GetIO().Fonts->Fonts[0]->CalcTextSizeA(font_size, FLT_MAX, 0.0f, value.c_str()).x);
    }

    float hints_width(const std::vector<Hint>& hints, float font_size) const {
        float width = 0.0f;
        for (const auto& hint : hints) {
            if (width > 0.0f) width += kHintGap * dpi_scale_;
            for (const auto& chip : hint.chips)
                width += hint_text_width(chip, font_size) + (kHintPadX * 2.0f + kHintChipGap) * dpi_scale_;
            width += (kHintLabelGap - kHintChipGap) * dpi_scale_ + hint_text_width(hint.label, font_size);
        }
        return width;
    }

    // Painted, not laid out as items. `center_y` is the middle of the line.
    void paint_hints(const std::vector<Hint>& hints, float x, float center_y, float font_size, ImU32 chip_text,
                     ImU32 label_text) const {
        auto* draw = ImGui::GetWindowDrawList();
        auto* font = ImGui::GetIO().Fonts->Fonts[0];
        const ImU32 chip_fill = ImGui::GetColorU32(ImGuiCol_FrameBg, 0.8f);
        const ImU32 chip_border = ImGui::GetColorU32(ImGuiCol_TextDisabled, 0.45f);
        const float pad_x = kHintPadX * dpi_scale_;
        const float pad_y = 1.0f * dpi_scale_;
        const float chip_height = font_size + pad_y * 2.0f;
        const float top = center_y - chip_height * 0.5f;
        for (const auto& hint : hints) {
            for (const auto& chip : hint.chips) {
                const float width = hint_text_width(chip, font_size) + pad_x * 2.0f;
                draw->AddRectFilled(ImVec2(x, top), ImVec2(x + width, top + chip_height), chip_fill, 3.0f * dpi_scale_);
                draw->AddRect(ImVec2(x, top), ImVec2(x + width, top + chip_height), chip_border, 3.0f * dpi_scale_);
                draw->AddText(font, font_size, ImVec2(x + pad_x, top + pad_y), chip_text, chip.c_str());
                x += width + kHintChipGap * dpi_scale_;
            }
            x += (kHintLabelGap - kHintChipGap) * dpi_scale_;
            draw->AddText(font, font_size, ImVec2(x, top + pad_y), label_text, hint.label.c_str());
            x += hint_text_width(hint.label, font_size) + kHintGap * dpi_scale_;
        }
    }

    // What the overlay window shows; it is resized when this changes.
    struct OverlayLayout {
        bool toast{};
        bool speedometer{};
        bool noclip{};
        bool pad{};            // The noclip controls are the controller's.
        float noclip_speed{};
        [[nodiscard]] bool empty() const { return !toast && !speedometer && !noclip; }
        bool operator==(const OverlayLayout&) const = default;
    };

    OverlayLayout wanted_overlay() const {
        OverlayLayout layout{toast_visible(), overlay_enabled_};
        if (noclip::enabled()) {
            layout.noclip = true;
            layout.pad = noclip_pad_;
            layout.noclip_speed = noclip::speed();
        }
        return layout;
    }

    // Which controls the noclip bar shows: those of the device used last. The runner turns the
    // keyboard and the mouse into a pad, so a pad only counts while no key is down, and for a
    // moment after one the readings may still be the key's.
    void update_noclip_pad() {
        if (!noclip::enabled()) return;
        const auto now = GetTickCount64();
        for (int key = VK_LBUTTON; key < 0xFF; ++key) {
            if (key >= VK_GAMEPAD_A && key <= VK_GAMEPAD_RIGHT_THUMBSTICK_LEFT) continue;
            if (!key_down(key)) continue;
            noclip_pad_ = false;
            noclip_key_time_ = now;
            return;
        }
        XINPUT_GAMEPAD pad{};
        if (noclip_pad_ || now - noclip_key_time_ < 300 || !pad_filter::latest(pad)) return;
        constexpr int stick = 10000;
        noclip_pad_ = pad.wButtons != 0 || pad.bLeftTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD ||
            pad.bRightTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD || std::abs(int{pad.sThumbLX}) > stick ||
            std::abs(int{pad.sThumbLY}) > stick;
    }

    std::string noclip_title() const {
        char speed[32]{};
        snprintf(speed, sizeof(speed), "  %.1fx", overlay_layout_.noclip_speed);
        return visible_label(i18n::utf8(language_, Text::Noclip)) + speed;
    }

    // The controls while noclip is on, as in Kerosene's bar.
    std::vector<Hint> noclip_hints() const {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        std::vector<Hint> hints;
        if (overlay_layout_.pad) {
            hints.push_back({{text(Text::NoclipPadStick)}, text(Text::NoclipHintMove)});
            hints.push_back({{"RT/R2", "LT/L2"}, text(Text::NoclipHintUpDown)});
            hints.push_back({{"A \xC3\x97"}, text(Text::NoclipHintFast)});  // ×
        } else {
            hints.push_back({{text(Text::NoclipKeyMove)}, text(Text::NoclipHintMove)});
            hints.push_back({{text(Text::NoclipKeyUp), text(Text::NoclipKeyDown)}, text(Text::NoclipHintUpDown)});
            hints.push_back({{text(Text::NoclipKeyFast)}, text(Text::NoclipHintFast)});
            hints.push_back({{"Alt"}, text(Text::NoclipHintSlow)});
        }
        if (const auto* hotkey = option_hotkey(Option::Noclip))
            hints.push_back({{hotkey_name(hotkey->key, hotkey->modifiers)}, text(Text::NoclipHintOff)});
        return hints;
    }

    float noclip_font_size() const { return std::round(14.0f * dpi_scale_); }

    float noclip_bar_width() const {
        const float size = noclip_font_size();
        return hint_text_width(noclip_title(), size) + kHintGap * dpi_scale_ + hints_width(noclip_hints(), size);
    }

    // The bottom row of the overlay window, with an accent line on top.
    void draw_noclip_bar() const {
        const auto display = ImGui::GetIO().DisplaySize;
        const float top = display.y - kNoclipBarHeight * dpi_scale_;
        const float size = noclip_font_size();
        const ImU32 accent = IM_COL32(110, 217, 222, 255);
        auto* draw = ImGui::GetWindowDrawList();
        // Over the window's border too, which is where the line is when the bar is alone.
        draw->PushClipRectFullScreen();
        draw->AddRectFilled(ImVec2(0.0f, top), ImVec2(display.x, top + 2.0f * dpi_scale_), accent);
        draw->PopClipRect();
        float x = std::max(0.0f, (display.x - noclip_bar_width()) * 0.5f);
        const float center = top + (kNoclipBarHeight * 0.5f + 1.0f) * dpi_scale_;
        const auto title = noclip_title();
        draw->AddText(ImGui::GetIO().Fonts->Fonts[0], size, ImVec2(x, center - size * 0.5f), accent, title.c_str());
        x += hint_text_width(title, size) + kHintGap * dpi_scale_;
        const ImU32 color = ImGui::GetColorU32(ImGuiCol_Text);
        paint_hints(noclip_hints(), x, center, size, color, color);
    }

    // The window below the game while the menu is closed. From top to bottom: for a moment after
    // an option hotkey, the option's new state; the speedometer (Vehicle tab); the noclip controls.
    void show_overlay(HWND game) {
        RECT bounds{};
        if (!GetWindowRect(game, &bounds)) return;
        const auto layout = wanted_overlay();
        if (layout.empty()) {
            hide_overlay();
            return;
        }
        overlay_layout_ = layout;
        float width = layout.toast ? 420.0f : layout.speedometer ? 320.0f : 0.0f;
        width *= dpi_scale_;
        if (layout.toast)
            width = std::max(width, hint_text_width(toast_text_, 16.0f * dpi_scale_) + 32.0f * dpi_scale_);
        if (layout.noclip) width = std::max(width, noclip_bar_width() + 32.0f * dpi_scale_);
        const int overlay_width = std::clamp(static_cast<int>(width), 1, std::max(1, static_cast<int>(bounds.right - bounds.left)));
        const int overlay_height = static_cast<int>(((layout.speedometer ? 82.0f : 0.0f) + (layout.toast ? 40.0f : 0.0f) +
            (layout.noclip ? kNoclipBarHeight : 0.0f)) * dpi_scale_);
        if (!resize_window(overlay_width, overlay_height)) return;
        overlay_active_ = true;
        SetPropW(window_, L"gta6master.speedometer.overlay", reinterpret_cast<HANDLE>(1));
        set_window_interactive(false);
        const int x = bounds.left + (bounds.right - bounds.left - overlay_width) / 2;
        const int y = bounds.bottom - overlay_height - static_cast<int>(36 * dpi_scale_);
        SetWindowPos(window_, HWND_TOPMOST, x, y, overlay_width, overlay_height,
            SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }

    void draw_weapon_acquisition() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::WeaponAcquireSection));
        const char* all_categories = text(Text::SpawnAllCategories);
        if (ImGui::BeginCombo(text(Text::WeaponCategory),
                weapon_category_ < 0 ? all_categories : text(weapon_categories[weapon_category_]))) {
            if (ImGui::Selectable(all_categories, weapon_category_ < 0)) weapon_category_ = -1;
            for (int i = 0; i < static_cast<int>(std::size(weapon_categories)); ++i) {
                if (ImGui::Selectable(text(weapon_categories[i]), weapon_category_ == i))
                    weapon_category_ = i;
            }
            ImGui::EndCombo();
        }
        weapon_filter_.Draw(text(Text::WeaponSearch));
        const auto matches = [this](const WeaponPreset& weapon) {
            return (weapon_category_ < 0 || weapon.category == weapon_category_) &&
                weapon_filter_.PassFilter(weapon.name);
        };
        if (selected_weapon_ && !matches(*selected_weapon_)) selected_weapon_ = nullptr;
        if (ImGui::BeginCombo(text(Text::WeaponSelection),
                selected_weapon_ ? selected_weapon_->name : text(Text::WeaponSelectPrompt),
                ImGuiComboFlags_HeightLarge)) {
            bool found = false;
            for (const auto& weapon : weapon_presets) {
                if (!matches(weapon)) continue;
                found = true;
                ImGui::PushID(&weapon);
                if (ImGui::Selectable(weapon.name, selected_weapon_ == &weapon)) selected_weapon_ = &weapon;
                if (selected_weapon_ == &weapon) ImGui::SetItemDefaultFocus();
                ImGui::PopID();
            }
            if (!found) ImGui::TextDisabled("%s", text(Text::WeaponNoMatches));
            ImGui::EndCombo();
        }
        const int maximum_ammo = selected_weapon_ && selected_weapon_->category == weapon_explosive_category ? 99 : 999;
        weapon_ammo_amount_ = std::clamp(weapon_ammo_amount_, 1, maximum_ammo);
        ImGui::SliderInt(text(Text::WeaponAmmoAmount), &weapon_ammo_amount_, 1, maximum_ammo);
        ImGui::BeginDisabled(!selected_weapon_ || !game_features::weapon_acquisition_available() ||
            game_features::weapon_acquisition_pending());
        if (ImGui::Button(text(Text::AcquireWeapon)) && selected_weapon_)
            game_features::acquire_weapon(selected_weapon_->key,
                static_cast<std::uint32_t>(weapon_ammo_amount_));
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!selected_weapon_ || !game_features::weapon_equip_available() ||
            game_features::weapon_acquisition_pending());
        if (ImGui::Button(text(Text::EquipWeapon)) && selected_weapon_)
            game_features::equip_weapon(selected_weapon_->key);
        ImGui::EndDisabled();
    }

    void draw_map() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::TeleportQuick));
        const auto now = GetTickCount64();
        if (coordinate_copy_pending_) {
            if (const auto position = game_features::current_target_position()) {
                coordinate_x_ = position->x;
                coordinate_y_ = position->y;
                coordinate_z_ = position->z;
                coordinate_copy_pending_ = false;
            } else if (now - coordinate_copy_started_ > 2000) {
                coordinate_copy_pending_ = false;
            }
        }
        if (now >= next_location_load_) {
            location_file_error_ = !saved_locations::load(locations_);
            next_location_load_ = now + 1000;
        }
        ImGui::BeginDisabled(!game_features::waypoint_teleport_available());
        if (ImGui::Button(text(Text::TeleportToWaypoint))) game_features::teleport_to_waypoint();
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!game_features::teleport_undo_available() || trainer_features::teleport_busy());
        if (ImGui::Button(text(Text::UndoTeleport))) game_features::undo_last_teleport();
        ImGui::EndDisabled();
        if (trainer_features::teleport_busy() && ImGui::Button(text(Text::CancelTeleport)))
            trainer_features::cancel_teleport();
        ImGui::BeginDisabled(!game_features::clear_waypoint_available());
        if (ImGui::Button(text(Text::ClearWaypoint))) game_features::clear_waypoint();
        ImGui::EndDisabled();
        option_checkbox(Option::AutoWaypoint);
        section(text(Text::ContactTeleports));
        ImGui::TextDisabled("%s", text(Text::ContactTeleportsHelp));
        for (const auto action : {Action::TeleportYasmani, Action::TeleportTyrone, Action::TeleportRandy,
                 Action::TeleportMoses})
            action_button(action);
        section(text(Text::TeleportQuick));
        ImGui::SliderFloat(text(Text::TeleportStep), &teleport_step_, 1.0f, 500.0f, "%.0f m");
        ImGui::BeginDisabled(!game_features::position_step_available(game_features::PositionStep::Forward));
        if (ImGui::Button(text(Text::TeleportForward)))
            game_features::step_current_target(game_features::PositionStep::Forward, teleport_step_);
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!game_features::position_step_available(game_features::PositionStep::Up));
        if (ImGui::Button(text(Text::TeleportUp)))
            game_features::step_current_target(game_features::PositionStep::Up, teleport_step_);
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!game_features::position_step_available(game_features::PositionStep::Down));
        if (ImGui::Button(text(Text::TeleportDown)))
            game_features::step_current_target(game_features::PositionStep::Down, teleport_step_);
        ImGui::EndDisabled();
        section(text(Text::TeleportCoordinates));
        ImGui::SliderFloat(text(Text::CoordinateX), &coordinate_x_, -20000.0f, 20000.0f, "%.1f");
        ImGui::SliderFloat(text(Text::CoordinateY), &coordinate_y_, -20000.0f, 20000.0f, "%.1f");
        ImGui::SliderFloat(text(Text::CoordinateZ), &coordinate_z_, -500.0f, 5000.0f, "%.1f");
        ImGui::BeginDisabled(!game_features::coordinate_teleport_available() || coordinate_copy_pending_);
        if (ImGui::Button(text(Text::CopyTargetCoordinates))) {
            coordinate_copy_pending_ = true;
            coordinate_copy_started_ = now;
            game_features::refresh_current_target_position();
        }
        ImGui::SameLine();
        if (ImGui::Button(text(Text::ApplyCoordinates)))
            game_features::teleport_current_target(coordinate_x_, coordinate_y_, coordinate_z_);
        ImGui::EndDisabled();
        ImGui::SliderFloat(text(Text::TargetHeading), &target_heading_, 0.0f, 359.0f, "%.0f°");
        ImGui::BeginDisabled(!game_features::set_target_heading_available());
        if (ImGui::Button(text(Text::ApplyTargetHeading)))
            game_features::set_current_target_heading(target_heading_);
        ImGui::EndDisabled();
        section(text(Text::SavedLocations));
        ImGui::InputText(text(Text::LocationName), location_name_, sizeof(location_name_));
        note_text_field();
        ImGui::BeginDisabled(!game_features::location_controls_available());
        if (ImGui::Button(text(Text::SaveCurrentLocation))) game_features::save_current_location(location_name_);
        ImGui::EndDisabled();
        if (location_file_error_) ImGui::TextWrapped("%s", text(Text::LocationFileFailed));
        if (ImGui::BeginListBox("##locations", ImVec2(-1, 160 * dpi_scale_))) {
            for (const auto& location : locations_) {
                if (ImGui::Selectable(location.name.c_str(), selected_location_ == location.name)) {
                    selected_location_ = location.name;
                }
            }
            ImGui::EndListBox();
        }
        const auto selected = std::find_if(locations_.begin(), locations_.end(), [this](const auto& location) {
            return location.name == selected_location_;
        });
        ImGui::BeginDisabled(selected == locations_.end() || !game_features::location_controls_available());
        if (ImGui::Button(text(Text::TeleportSavedLocation)) && selected != locations_.end()) {
            game_features::teleport_to_location(*selected);
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(selected == locations_.end());
        if (ImGui::Button(text(Text::DeleteSavedLocation))) game_features::remove_saved_location(selected_location_);
        ImGui::EndDisabled();
    }

    static Text weather_group_text(world_features::WeatherGroup group) {
        using world_features::WeatherGroup;
        switch (group) {
        case WeatherGroup::Winter: return Text::WeatherGroupWinter;
        case WeatherGroup::Spring: return Text::WeatherGroupSpring;
        case WeatherGroup::Summer: return Text::WeatherGroupSummer;
        case WeatherGroup::Autumn: return Text::WeatherGroupAutumn;
        case WeatherGroup::Missions: return Text::WeatherGroupMissions;
        default: return Text::WeatherGroupGeneral;
        }
    }

    // "Fog, cool nights", and with_group "Fog, cool nights (Winter)".
    std::string weather_text(std::uint32_t hash, bool with_group) const {
        const auto text = [this](Text key) { return std::string(i18n::utf8(language_, key)); };
        const auto label = world_features::weather_label(hash);
        if (!label) {
            char buffer[128]{};
            sprintf_s(buffer, "%s (0x%08X)", text(world_features::weather_name(hash)).c_str(), hash);
            return buffer;
        }
        // Arabic texts are already in visual order, so their parts go right to left.
        const bool rtl = language_ == i18n::Language::Arabic;
        auto result = label->mission ? std::string(label->mission) : text(label->label);
        if (label->detail != Text::Count)
            result = rtl ? text(label->detail) + " \xD8\x8C" + result : result + ", " + text(label->detail);
        if (label->variant) {
            const auto number = std::to_string(label->variant);
            result = rtl ? number + " " + result : result + " " + number;
        }
        if (with_group && label->group != world_features::WeatherGroup::General) {
            const auto group = "(" + text(weather_group_text(label->group)) + ")";
            result = rtl ? group + " " + result : result + " " + group;
        }
        return result;
    }

    void draw_world() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        const auto now = GetTickCount64();
        if (now >= next_world_refresh_) {
            world_features::refresh();
            next_world_refresh_ = now + 500;
        }
        const auto state = world_features::state();
        section(text(Text::ClockControlSection));
        if (state && state->hour >= 0 && state->hour < 24 && state->minute >= 0 && state->minute < 60) {
            ImGui::Text(text(Text::GameClock), state->hour, state->minute);
        }
        ImGui::SliderInt(text(Text::ClockHour), &clock_hour_, 0, 23);
        ImGui::SliderInt(text(Text::ClockMinute), &clock_minute_, 0, 59);
        ImGui::BeginDisabled(!world_features::clock_available());
        if (ImGui::Button(text(Text::ApplyClock))) world_features::set_clock(clock_hour_, clock_minute_);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::ClockPlusHour)) && state && state->hour >= 0)
            world_features::set_clock((state->hour + 1) % 24, state->minute);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::ClockMinusHour)) && state && state->hour >= 0)
            world_features::set_clock((state->hour + 23) % 24, state->minute);
        if (ImGui::BeginCombo(text(Text::ClockPreset), text(clock_preset_keys_[clock_preset_]))) {
            for (int preset = 0; preset < static_cast<int>(std::size(clock_preset_keys_)); ++preset) {
                if (ImGui::Selectable(text(clock_preset_keys_[preset]), clock_preset_ == preset))
                    clock_preset_ = preset;
            }
            ImGui::EndCombo();
        }
        if (ImGui::Button(text(Text::ApplyClockPreset))) {
            static constexpr int preset_times[][2]{{6, 0}, {9, 0}, {12, 0}, {16, 0}, {19, 30}, {0, 0}};
            world_features::set_clock(preset_times[clock_preset_][0], preset_times[clock_preset_][1]);
        }
        bool hold_clock = world_features::clock_hold_enabled();
        if (ImGui::Checkbox(text(Text::ClockHold), &hold_clock))
            world_features::set_clock_hold(hold_clock, clock_hour_, clock_minute_);
        ImGui::EndDisabled();
        option_checkbox(Option::FollowSystemClock);
        option_checkbox(Option::ClockPause);
        section(text(Text::TimeModifiersSection));
        if (state && state->milliseconds_per_game_minute > 0)
            ImGui::Text(text(Text::ClockInterval), state->milliseconds_per_game_minute);
        ImGui::SliderFloat(text(Text::ClockSpeed), &clock_speed_, 0.1f, 30.0f, "%.1fx");
        ImGui::BeginDisabled(!world_features::clock_speed_available());
        if (ImGui::Button(text(Text::ApplyClockSpeed))) world_features::set_clock_speed(clock_speed_);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::RestoreClockSpeed))) world_features::restore_clock_speed();
        ImGui::EndDisabled();
        section(text(Text::TimeScale));
        option_checkbox(Option::GameSpeed);
        // The slider changes the speed live while the switch is on; Ctrl+click to type a value.
        float game_speed = world_features::time_scale_target();
        if (ImGui::SliderFloat(text(Text::GameSpeedMultiplier), &game_speed, world_features::kMinTimeScale,
                world_features::time_scale_max(), "%.2fx", ImGuiSliderFlags_AlwaysClamp))
            world_features::set_time_scale_target(game_speed);
        if (ImGui::IsItemDeactivatedAfterEdit()) save_game_speed();
        ImGui::SameLine();
        if (ImGui::Button(text(Text::GameSpeedNormal))) {
            world_features::set_time_scale_target(1.0f);
            save_game_speed();
        }
        ImGui::TextWrapped("%s", text(!native_invoker::ready() || world_features::time_scale_max() > 1.0f ?
            Text::GameSpeedHelp : Text::GameSpeedFastUnavailable));
        section(text(Text::WorldDensitySection));
        ImGui::SliderFloat(text(Text::TrafficDensity), &traffic_density_, 0.0f, 3.0f, "%.1f");
        world_features::set_world_density_multiplier(world_features::WorldDensity::Traffic, traffic_density_);
        bool traffic_density_enabled = world_features::world_density_enabled(world_features::WorldDensity::Traffic);
        ImGui::BeginDisabled(!world_features::world_density_available(world_features::WorldDensity::Traffic));
        if (ImGui::Checkbox(text(Text::ApplyTrafficDensity), &traffic_density_enabled))
            world_features::set_world_density_enabled(world_features::WorldDensity::Traffic, traffic_density_enabled);
        ImGui::EndDisabled();
        ImGui::SliderFloat(text(Text::PedestrianDensity), &pedestrian_density_, 0.0f, 3.0f, "%.1f");
        world_features::set_world_density_multiplier(world_features::WorldDensity::Pedestrians, pedestrian_density_);
        bool pedestrian_density_enabled = world_features::world_density_enabled(world_features::WorldDensity::Pedestrians);
        ImGui::BeginDisabled(!world_features::world_density_available(world_features::WorldDensity::Pedestrians));
        if (ImGui::Checkbox(text(Text::ApplyPedestrianDensity), &pedestrian_density_enabled))
            world_features::set_world_density_enabled(world_features::WorldDensity::Pedestrians, pedestrian_density_enabled);
        ImGui::EndDisabled();
        bool ambient_density_enabled = world_features::world_density_enabled(world_features::WorldDensity::AmbientPedestrians);
        ImGui::BeginDisabled(!world_features::world_density_available(world_features::WorldDensity::AmbientPedestrians));
        if (ImGui::Checkbox(text(Text::ApplyAmbientDensity), &ambient_density_enabled))
            world_features::set_world_density_enabled(world_features::WorldDensity::AmbientPedestrians, ambient_density_enabled);
        ImGui::EndDisabled();
        option_checkbox(Option::RandomPedsFlee);
        section(text(Text::RandomWorldSection));
        for (const auto option : {Option::NoRandomPolice, Option::NoRandomTrains, Option::NoRandomBoats})
            option_checkbox(option);
        section(text(Text::SnowSection));
        option_checkbox(Option::Snow);
        const bool snow_supported = snow::supported();
        if (!snow_supported) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.55f, 0.30f, 1.0f));
            ImGui::TextWrapped("%s", text(Text::SnowNativeBuild));
            ImGui::PopStyleColor();
        }
        ImGui::BeginDisabled(!snow_supported);
        ImGui::SetNextItemWidth(220.0f * dpi_scale_);
        if (ImGui::SliderFloat(text(Text::SnowFalling), &snow_falling_, 10.0f, 100.0f, "%.0f%%", ImGuiSliderFlags_AlwaysClamp))
            snow::set_falling(snow_falling_ / 100.0f);
        if (ImGui::IsItemDeactivatedAfterEdit())
            save_preference(L"SnowFalling", static_cast<DWORD>(std::lround(snow_falling_)));
        ImGui::SetNextItemWidth(220.0f * dpi_scale_);
        if (ImGui::SliderFloat(text(Text::SnowGround), &snow_ground_, 10.0f, 100.0f, "%.0f%%", ImGuiSliderFlags_AlwaysClamp))
            snow::set_ground(snow_ground_ / 100.0f);
        if (ImGui::IsItemDeactivatedAfterEdit())
            save_preference(L"SnowGround", static_cast<DWORD>(std::lround(snow_ground_)));
        ImGui::EndDisabled();
        if (snow_supported) ImGui::TextWrapped("%s", text(Text::SnowHelp));
        section(text(Text::WorldWeatherSection));
        if (state && !state->weather_types.empty()) {
            if (weather_menu_source_ != state->weather_types) {
                weather_menu_source_ = state->weather_types;
                weather_menu_ = world_features::menu_weather_types(weather_menu_source_);
            }
            if (std::find(weather_menu_.begin(), weather_menu_.end(), selected_weather_) == weather_menu_.end()) {
                selected_weather_ = weather_menu_.front();
                if (world_features::weather_hold_enabled())
                    world_features::set_weather_hold_enabled(true, selected_weather_);
            }
            if (ImGui::BeginCombo(text(Text::WeatherType), weather_text(selected_weather_, true).c_str(),
                    ImGuiComboFlags_HeightLarge)) {
                std::optional<world_features::WeatherGroup> group;
                for (const auto hash : weather_menu_) {
                    const auto label = world_features::weather_label(hash);
                    if (label && group != label->group) {
                        group = label->group;
                        ImGui::SeparatorText(text(weather_group_text(*group)));
                    }
                    ImGui::PushID(static_cast<int>(hash));
                    if (ImGui::Selectable(weather_text(hash, false).c_str(), selected_weather_ == hash)) {
                        selected_weather_ = hash;
                        if (world_features::weather_hold_enabled())
                            world_features::set_weather_hold_enabled(true, selected_weather_);
                    }
                    // The name scripts use.
                    if (const auto* name = world_features::weather_internal_name(hash)) ImGui::SetItemTooltip("%s", name);
                    if (ImGui::IsWindowAppearing() && selected_weather_ == hash) ImGui::SetScrollHereY();
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
            bool hold_weather = world_features::weather_hold_enabled();
            ImGui::BeginDisabled(!world_features::weather_hold_available());
            if (ImGui::Checkbox(text(Text::HoldWeather), &hold_weather))
                world_features::set_weather_hold_enabled(hold_weather, selected_weather_);
            ImGui::EndDisabled();
            ImGui::BeginDisabled(!world_features::weather_available());
            if (ImGui::Button(text(Text::ApplyWeather))) world_features::set_weather(selected_weather_);
            ImGui::EndDisabled();
        } else {
            ImGui::TextWrapped("%s", text(Text::WeatherUnavailable));
        }
        ImGui::BeginDisabled(!world_features::weather_available());
        if (ImGui::Button(text(Text::RestoreWeather))) world_features::restore_weather();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!world_features::random_weather_available());
        if (ImGui::Button(text(Text::RandomWeather))) world_features::set_random_weather();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!world_features::clear_weather_override_available());
        if (ImGui::Button(text(Text::ClearWeatherOverride))) world_features::clear_weather_override();
        ImGui::EndDisabled();
        ImGui::SetNextItemWidth(220.0f * dpi_scale_);
        ImGui::BeginDisabled(!world_features::wind_direction_available());
        ImGui::SliderFloat(text(Text::WindDirection), &wind_direction_, 0.0f, 6.28f, "%.2f rad");
        if (ImGui::Button(text(Text::ApplyWindDirection))) world_features::set_wind_direction(wind_direction_);
        ImGui::EndDisabled();
        if (ImGui::BeginCombo(text(Text::GravityLevel), text(gravity_level_keys_[gravity_level_]))) {
            for (int level = 0; level < static_cast<int>(std::size(gravity_level_keys_)); ++level) {
                if (ImGui::Selectable(text(gravity_level_keys_[level]), gravity_level_ == level))
                    gravity_level_ = level;
            }
            ImGui::EndCombo();
        }
        ImGui::BeginDisabled(!world_features::gravity_level_available());
        if (ImGui::Button(text(Text::ApplyGravityLevel))) world_features::set_gravity_level(gravity_level_);
        ImGui::EndDisabled();
        option_checkbox(Option::PauseGame);
        option_checkbox(Option::Blackout);
        section(text(Text::WorldAreaSection));
        ImGui::SliderFloat(text(Text::WorldAreaRadius), &world_area_radius_, 5.0f, 300.0f, "%.0f m");
        ImGui::BeginDisabled(!game_features::world_clear_area_available());
        if (ImGui::Button(text(Text::ClearWorldArea)))
            game_features::clear_area_around_player(world_area_radius_);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::stop_fires_available());
        if (ImGui::Button(text(Text::StopFiresInArea)))
            game_features::stop_fires_around_player(world_area_radius_);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::repair_nearby_vehicles_available());
        if (ImGui::Button(text(Text::RepairNearbyVehicles)))
            game_features::repair_nearby_vehicles(world_area_radius_);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::launch_nearby_vehicles_available());
        if (ImGui::Button(text(Text::LaunchNearbyVehicles)))
            game_features::launch_nearby_vehicles(world_area_radius_);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::explode_nearby_vehicles_available());
        if (ImGui::Button(text(Text::ExplodeNearbyVehicles)))
            game_features::explode_nearby_vehicles(world_area_radius_);
        ImGui::EndDisabled();
        section(text(Text::EffectsSection));
        ImGui::SliderFloat(text(Text::CameraShakeAmplitude), &camera_shake_amplitude_, 0.0f, 5.0f, "%.2f");
        ImGui::BeginDisabled(!game_features::set_camera_shake_available());
        if (ImGui::Button(text(Text::ApplyCameraShake))) game_features::set_camera_shake(camera_shake_amplitude_);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::stop_camera_shaking_available());
        if (ImGui::Button(text(Text::StopCameraShake))) game_features::stop_camera_shaking();
        ImGui::EndDisabled();
        ImGui::SliderFloat(text(Text::TimecycleStrength), &timecycle_strength_, 0.0f, 2.0f, "%.2f");
        ImGui::BeginDisabled(!game_features::set_timecycle_strength_available());
        if (ImGui::Button(text(Text::ApplyTimecycleStrength)))
            game_features::set_timecycle_strength(timecycle_strength_);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::clear_screen_effects_available());
        if (ImGui::Button(text(Text::ClearScreenEffects))) game_features::clear_screen_effects();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::skip_radio_station_available());
        if (ImGui::Button(text(Text::SkipRadioStation))) game_features::skip_radio_station();
        ImGui::EndDisabled();
        ImGui::SliderInt(text(Text::ExplosionType), &world_explosion_type_, 0, 80);
        ImGui::BeginDisabled(!game_features::create_explosion_ahead_available());
        if (ImGui::Button(text(Text::ExplosionAhead)))
            game_features::create_explosion_ahead(world_explosion_type_);
        ImGui::EndDisabled();
    }

    void draw_player_tab() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        ImGui::Spacing();
        const auto now = GetTickCount64();
        if (now >= next_health_refresh_) {
            game_features::refresh_player_health();
            game_features::refresh_player_wanted_level();
            next_health_refresh_ = now + 500;
        }
        section(text(Text::PlayerHealthSection));
        if (const auto health = game_features::player_health()) {
            ImGui::Text(text(Text::PlayerHealth), health->current, health->maximum);
            if (health->stamina && health->maximum_stamina) {
                ImGui::Text(text(Text::PlayerStamina), *health->stamina, *health->maximum_stamina);
            }
        }
        option_checkbox(Option::GodMode);
        ImGui::BeginDisabled(!game_features::health_available());
        if (ImGui::Button(text(Text::RestoreHealth))) game_features::restore_health();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::vitals_available());
        if (ImGui::Button(text(Text::RestoreAllVitals))) game_features::restore_vitals();
        ImGui::EndDisabled();
        option_checkbox(Option::KeepVitals);
        ImGui::SliderInt(text(Text::VitalIndex), &player_vital_index_, 0, 5);
        ImGui::SliderFloat(text(Text::VitalFraction), &player_vital_fraction_, 0.0f, 1.0f, "%.2f");
        ImGui::BeginDisabled(!game_features::set_player_vital_available());
        if (ImGui::Button(text(Text::ApplyVital)))
            game_features::set_player_vital(player_vital_index_, player_vital_fraction_);
        ImGui::EndDisabled();
        ImGui::SliderInt(text(Text::PlayerMaxHealth), &player_max_health_, 100, 10000);
        ImGui::BeginDisabled(!game_features::set_player_max_health_available());
        if (ImGui::Button(text(Text::ApplyPlayerMaxHealth)))
            game_features::set_player_max_health(player_max_health_);
        ImGui::EndDisabled();
        ImGui::SliderFloat(text(Text::HealthRechargeMultiplier), &health_recharge_multiplier_, 0.0f, 20.0f, "%.1fx");
        ImGui::BeginDisabled(!game_features::set_health_recharge_multiplier_available());
        if (ImGui::Button(text(Text::ApplyHealthRechargeMultiplier)))
            game_features::set_health_recharge_multiplier(health_recharge_multiplier_);
        ImGui::EndDisabled();
        section(text(Text::PlayerAppearanceSection));
        ImGui::SliderInt(text(Text::PlayerOpacity), &player_opacity_, 0, 255);
        ImGui::BeginDisabled(!game_features::set_player_opacity_available());
        if (ImGui::Button(text(Text::ApplyPlayerOpacity))) game_features::set_player_opacity(player_opacity_);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::player_clean_available());
        if (ImGui::Button(text(Text::CleanPlayer))) game_features::clean_player();
        ImGui::EndDisabled();
        section(text(Text::PlayerAbilitiesSection));
        ImGui::BeginDisabled(!game_features::special_ability_activate_available());
        if (ImGui::Button(text(Text::ActivateSpecialAbility))) game_features::activate_special_ability();
        ImGui::EndDisabled();
        for (const auto option : {Option::DisableSpecialAbility, Option::OneShotKill, Option::TeleportGun,
                Option::AutoWalk, Option::DrunkEffect, Option::FirstPerson, Option::InfiniteFocus})
            option_checkbox(option);
        const bool focus_available = native_invoker::ready() && focus_lock::available();
        ImGui::TextWrapped("%s", text(focus_available ? Text::InfiniteFocusHelp : Text::InfiniteFocusUnavailable));
        section(text(Text::PlayerCombatSection));
        ImGui::BeginDisabled(!game_features::launch_upward_available());
        if (ImGui::Button(text(Text::LaunchUpward))) game_features::launch_upward();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::jump_player_available());
        if (ImGui::Button(text(Text::PlayerJump))) game_features::jump_player();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::suicide_player_available());
        ImGui::SameLine();
        if (ImGui::Button(text(Text::PlayerSuicide))) game_features::suicide_player();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::extinguish_player_available());
        ImGui::SameLine();
        if (ImGui::Button(text(Text::PlayerExtinguish))) game_features::extinguish_player();
        ImGui::EndDisabled();
        ImGui::SetNextItemWidth(220.0f * dpi_scale_);
        ImGui::BeginDisabled(!game_features::player_accuracy_available());
        if (ImGui::SliderInt(text(Text::PlayerAccuracy), &player_accuracy_, 0, 100))
            game_features::set_player_accuracy(player_accuracy_);
        ImGui::EndDisabled();
        ImGui::SetNextItemWidth(220.0f * dpi_scale_);
        ImGui::BeginDisabled(!game_features::player_sweat_available());
        if (ImGui::SliderFloat(text(Text::PlayerSweat), &player_sweat_, 0.0f, 100.0f, "%.0f"))
            game_features::set_player_sweat(player_sweat_);
        ImGui::EndDisabled();
        section(text(Text::PlayerMovementSection));
        ImGui::SetNextItemWidth(220.0f * dpi_scale_);
        if (ImGui::SliderFloat(text(Text::MoveRate), &move_rate_, 0.2f, 5.0f, "%.1fx"))
            game_features::set_move_rate_multiplier(move_rate_);
        for (const auto option : {Option::FastRun, Option::NoGravity, Option::EntityNoGravity})
            option_checkbox(option);
        option_checkbox(Option::SuperJump);
        ImGui::SetNextItemWidth(220.0f * dpi_scale_);
        if (ImGui::SliderFloat(text(Text::SuperJumpHeight), &super_jump_height_, 2.0f, 50.0f, "%.0f m",
                ImGuiSliderFlags_AlwaysClamp))
            super_jump::set_height(super_jump_height_);
        if (ImGui::IsItemDeactivatedAfterEdit())
            save_preference(L"SuperJumpHeight", static_cast<DWORD>(std::lround(super_jump_height_)));
        option_checkbox(Option::SuperJumpExplosiveLanding);
        ImGui::TextWrapped("%s", text(Text::SuperJumpHelp));
        option_checkbox(Option::Noclip);
        ImGui::SetNextItemWidth(220.0f * dpi_scale_);
        if (ImGui::SliderFloat(text(Text::NoclipSpeed), &noclip_speed_, 0.1f, 10.0f, "%.1fx",
                ImGuiSliderFlags_AlwaysClamp))
            noclip::set_speed(noclip_speed_);
        if (ImGui::IsItemDeactivatedAfterEdit())
            save_preference(L"NoclipSpeed", static_cast<DWORD>(std::lround(noclip_speed_ * 10.0f)));
        ImGui::SetNextItemWidth(220.0f * dpi_scale_);
        if (ImGui::SliderInt(text(Text::NoclipTransparency), &noclip_transparency_, 0, 100, "%d%%",
                ImGuiSliderFlags_AlwaysClamp))
            noclip::set_transparency(noclip_transparency_);
        if (ImGui::IsItemDeactivatedAfterEdit())
            save_preference(L"NoclipTransparency", static_cast<DWORD>(noclip_transparency_));
        ImGui::TextWrapped("%s", text(Text::NoclipHelp));
        section(text(Text::PlayerProtectionSection));
        ImGui::BeginDisabled(!trainer_features::armour_available());
        if (ImGui::Button(text(Text::RefillArmour))) trainer_features::refill_armour();
        ImGui::EndDisabled();
        for (const auto option : {Option::NoRagdoll, Option::Invisible, Option::InfiniteBreath,
                Option::AutoHeal, Option::NoDamage, Option::FreezePosition, Option::NoCollision,
                Option::OnlyPlayerDamage})
            option_checkbox(option);
        const bool invincible = game_features::invincibility_enabled();
        ImGui::TextUnformatted(text(Text::Invincibility));
        ImGui::TextColored(invincible ? ImVec4(0.38f, 0.88f, 0.56f, 1.0f)
                                      : ImVec4(0.68f, 0.70f, 0.75f, 1.0f),
            "%s", text(invincible ? Text::On : Text::Off));
        ImGui::BeginDisabled(!game_features::invincibility_available());
        if (ImGui::Button(text(invincible ? Text::DisableInvincibility : Text::EnableInvincibility))) {
            game_features::toggle_invincibility();
        }
        ImGui::EndDisabled();
        ImGui::TextWrapped("%s", text(Text::InvincibilityHelp));
        section(text(Text::PlayerActionsSection));
        section(text(Text::PedSpawnSection));
        if (trainer_features::ped_spawn_blocked())
            ImGui::TextWrapped("%s", text(Text::PedSpawnFaulted));
        ImGui::BeginDisabled(!trainer_features::spawn_player_clone_available() ||
            trainer_features::ped_spawn_pending() || trainer_features::ped_spawn_blocked());
        if (ImGui::Button(text(Text::PedCloneCurrent))) trainer_features::spawn_player_clone();
        ImGui::EndDisabled();
        ImGui::InputText(text(Text::PedModelName), ped_model_name_, sizeof(ped_model_name_));
        note_text_field();
        ImGui::BeginDisabled(!trainer_features::ped_spawn_available() ||
            trainer_features::ped_spawn_pending() || trainer_features::ped_spawn_blocked() ||
            ped_model_name_[0] == '\0');
        if (ImGui::Button(text(Text::PedSpawnButton)))
            trainer_features::spawn_ped(ped_model_name_);
        ImGui::EndDisabled();
        ImGui::Text(text(Text::PedSpawnCount),
            static_cast<unsigned>(trainer_features::spawned_ped_count()));
        ImGui::SameLine();
        ImGui::BeginDisabled(!trainer_features::ped_spawn_available() ||
            (!trainer_features::ped_spawn_pending() && trainer_features::spawned_ped_count() == 0));
        if (ImGui::Button(text(Text::PedSpawnCleanup)))
            trainer_features::delete_spawned_peds();
        ImGui::EndDisabled();
        ImGui::TextWrapped("%s", text(Text::PedSpawnHelp));
        ImGui::Spacing();
        ImGui::BeginDisabled(!game_features::stamina_available());
        if (ImGui::Button(text(Text::RestoreStamina))) game_features::restore_stamina();
        ImGui::EndDisabled();
        ImGui::SameLine();
        option_checkbox(Option::InfiniteStamina);
        ImGui::TextWrapped("%s", text(Text::InfiniteStaminaHelp));
        ImGui::BeginDisabled(!game_features::get_unstuck_available());
        if (ImGui::Button(text(Text::GetUnstuck))) game_features::get_unstuck();
        ImGui::EndDisabled();
        ImGui::TextWrapped("%s", text(Text::GetUnstuckHelp));
        ImGui::BeginDisabled(!game_features::secondary_player_available());
        if (ImGui::Button(text(Text::BringSecondaryPlayer))) game_features::bring_secondary_player(spawn_distance_);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::TeleportToSecondaryPlayer))) game_features::teleport_to_secondary_player();
        ImGui::EndDisabled();
        if (ImGui::CollapsingHeader(text(Text::StaminaModifiers))) {
            ImGui::SliderFloat(text(Text::StaminaDepletion), &stamina_depletion_, 0.0f, 5.0f, "%.2fx");
            ImGui::SliderFloat(text(Text::StaminaRecharge), &stamina_recharge_, 0.0f, 5.0f, "%.2fx");
            ImGui::BeginDisabled(!game_features::stamina_modifiers_available());
            if (ImGui::Button(text(Text::ApplyStaminaModifiers))) {
                game_features::set_stamina_modifiers(stamina_depletion_, stamina_recharge_);
            }
            ImGui::SameLine();
            if (ImGui::Button(text(Text::RestoreStaminaModifiers))) game_features::reset_stamina_modifiers();
            ImGui::EndDisabled();
        }
        section(text(Text::PlayerWantedSection));
        ImGui::BeginDisabled(!game_features::wanted_level_available());
        if (ImGui::Button(text(Text::ClearWantedLevel))) game_features::clear_wanted_level();
        ImGui::EndDisabled();
        if (const auto wanted_level = game_features::player_wanted_level())
            ImGui::Text(text(Text::CurrentWantedLevel), *wanted_level);
        for (const auto option : {Option::NeverWanted, Option::DisableWantedSystem, Option::EveryoneIgnore,
                Option::PoliceIgnore})
            option_checkbox(option);
        ImGui::SliderInt(text(Text::WantedLevel), &wanted_level_, 0, 5);
        ImGui::BeginDisabled(!game_features::wanted_level_available());
        if (ImGui::Button(text(Text::SetWantedLevel))) {
            game_features::set_wanted_level(wanted_level_);
        }
        ImGui::EndDisabled();
        ImGui::SliderInt(text(Text::MaxWantedLevel), &max_wanted_level_, 0, 6);
        ImGui::BeginDisabled(!game_features::wanted_level_available());
        if (ImGui::Button(text(Text::ApplyWantedLevel))) {
            game_features::set_max_wanted_level(max_wanted_level_);
        }
        ImGui::EndDisabled();
        section(text(Text::PlayerEconomySection));
        option_checkbox(Option::NoMoneyLimit);
        ImGui::TextWrapped("%s", text(Text::NoMoneyLimitHelp));
        ImGui::SetNextItemWidth(220.0f * dpi_scale_);
        ImGui::InputScalar(text(Text::CashAmount), ImGuiDataType_S64, &cash_amount_);
        ImGui::BeginDisabled(!player_progress::cash_transactions_available() ||
            player_progress::cash_busy() || cash_amount_ <= 0 ||
            cash_amount_ > player_progress::cash_limit());
        if (ImGui::Button(text(Text::AddCash))) player_progress::add_cash(cash_amount_);
        ImGui::EndDisabled();
        section(text(Text::PlayerBankSection));
        if (const auto balance = player_progress::bank_balance(); balance >= 0)
            ImGui::Text(text(Text::BankBalance), dollars(balance).c_str());
        else
            ImGui::TextUnformatted(text(Text::BankBalanceUnavailable));
        ImGui::SetNextItemWidth(220.0f * dpi_scale_);
        ImGui::InputScalar(text(Text::BankAmount), ImGuiDataType_S64, &bank_amount_);
        ImGui::BeginDisabled(!player_progress::bank_available() || player_progress::cash_busy() ||
            bank_amount_ <= 0 || bank_amount_ > player_progress::bank_limit());
        if (ImGui::Button(text(Text::AddBank))) player_progress::add_bank(bank_amount_);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::SetBank))) player_progress::set_bank(bank_amount_);
        ImGui::EndDisabled();
        ImGui::TextWrapped("%s", text(Text::BankHelp));
        const auto runtime_status = utf8(native_invoker::status());
        ImGui::TextWrapped(text(Text::NativeRuntime), runtime_status.c_str());
    }

    // Everything (0) or one category (property_catalog::Category + 1).
    bool shop_category_combo(Text label, int& filter) {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        constexpr Text names[]{Text::ShopEverything, Text::ShopHomes, Text::ShopBusinesses, Text::ShopBoats,
            Text::ShopCars, Text::ShopBikes, Text::ShopAircraft};
        static_assert(std::size(names) == property_catalog::category_count + 1);
        bool changed = false;
        ImGui::SetNextItemWidth(220.0f * dpi_scale_);
        if (ImGui::BeginCombo(text(label), text(names[filter]))) {
            for (int i = 0; i < static_cast<int>(std::size(names)); ++i)
                if (ImGui::Selectable(text(names[i]), filter == i)) {
                    filter = i;
                    changed = true;
                }
            ImGui::EndCombo();
        }
        return changed;
    }

    // One line: the name, and `detail` at the right edge.
    bool shop_row(std::size_t good, bool selected, const std::string& detail) {
        ImGui::PushID(static_cast<int>(good));
        const bool chosen = ImGui::Selectable(property_shop::name(good, language_).c_str(), selected);
        const auto min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
        const auto size = ImGui::CalcTextSize(detail.c_str());
        ImGui::GetWindowDrawList()->AddText(ImVec2(max.x - size.x - ImGui::GetStyle().FramePadding.x,
            (min.y + max.y - size.y) * 0.5f), ImGui::GetColorU32(ImGuiCol_TextDisabled), detail.c_str());
        ImGui::PopID();
        return chosen;
    }

    // The question behind the button drawn just before. True when the player confirms it.
    bool shop_confirmed(const char* id, bool pressed, Text question, std::size_t good, std::int64_t amount, Text answer) {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        if (pressed) ImGui::OpenPopup(id);
        if (!ImGui::BeginPopup(id)) return false;
        ImGui::Text(text(question), property_shop::name(good, language_).c_str(), dollars(amount).c_str());
        const bool confirmed = ImGui::Button(text(answer));
        ImGui::SameLine();
        if (ImGui::Button(text(Text::OptionHotkeyCancel)) || confirmed) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return confirmed;
    }

    float shop_list_height(std::size_t rows, float most) const {
        return std::min(static_cast<float>(rows), most) * ImGui::GetTextLineHeightWithSpacing() +
            ImGui::GetStyle().WindowPadding.y * 2.0f;
    }

    // What the phone's Vice City Real Estate app sells besides garages. It can be bought here too, and this is
    // where the player finds what they bought. The lists stay out of the menu search, like the vehicle browser's.
    void draw_shop_tab() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::ShopPhoneSection));
        ImGui::TextWrapped("%s", text(Text::PhoneShopHelp));
        ImGui::TextWrapped("%s", text(Text::ShopLocationHelp));
        option_checkbox(Option::PhoneShop);
        if (shop_category_combo(Text::PhoneShopFilter, phone_shop_filter_)) {
            phone_shop_page_ = 1;
            phone_shop::set_page(phone_shop_filter_, phone_shop_page_);
            save_preference(L"PhoneShopFilter", static_cast<DWORD>(phone_shop_filter_));
        }
        const int pages = property_catalog::phone_page(phone_shop_filter_, phone_shop_page_).pages;
        if (pages > 1) {
            char format[32];
            std::snprintf(format, sizeof(format), "%%d / %d", pages);
            ImGui::SetNextItemWidth(220.0f * dpi_scale_);
            if (ImGui::SliderInt(text(Text::PhoneShopPage), &phone_shop_page_, 1, pages, format,
                    ImGuiSliderFlags_AlwaysClamp))
                phone_shop::set_page(phone_shop_filter_, phone_shop_page_);
        }
        if (property_shop::unreadable())
            ImGui::TextColored(ImVec4(0.95f, 0.55f, 0.30f, 1.0f), "%s", text(Text::ShopFileUnreadable));
        draw_shop_owned();
        draw_shop_sale();
    }

    void draw_shop_owned() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::ShopOwnedSection));
        const auto income = property_shop::income();
        ImGui::Text(text(Text::ShopSafe), dollars(static_cast<std::int64_t>(income.safe)).c_str(),
            dollars(std::llround(income.hourly)).c_str());
        ImGui::BeginDisabled(income.safe < 1.0 || !player_progress::cash_transactions_available() ||
            player_progress::cash_busy());
        if (ImGui::Button(text(Text::ShopCollect))) property_shop::collect();
        ImGui::EndDisabled();
        if (ImGui::Checkbox(text(Text::ShopAutoCollect), &shop_auto_collect_)) {
            property_shop::set_auto_collect(shop_auto_collect_);
            save_preference(L"ShopAutoCollect", shop_auto_collect_ ? 1u : 0u);
        }
        const auto goods = property_catalog::goods();
        std::vector<std::size_t> rows;
        for (std::size_t i = 0; i < goods.size(); ++i)
            if (property_shop::owned(i)) rows.push_back(i);
        if (rows.empty()) {
            ImGui::TextDisabled("%s", text(Text::ShopNothingOwned));
        } else if (!search_indexing_) {
            ImGui::BeginChild("##shop_owned", ImVec2(0.0f, shop_list_height(rows.size(), 8.0f)),
                ImGuiChildFlags_Borders | ImGuiChildFlags_NavFlattened);
            for (const auto good : rows) {
                const auto hourly = property_catalog::hourly_income(*goods[good].entry, goods[good].entry->price);
                if (shop_row(good, shop_owned_selected_ == static_cast<int>(good),
                        hourly > 0.0 ? "+" + dollars(std::llround(hourly)) + "/h" : std::string{}))
                    shop_owned_selected_ = static_cast<int>(good);
            }
            ImGui::EndChild();
        }
        const bool chosen = shop_owned_selected_ >= 0 && property_shop::owned(shop_owned_selected_);
        if (!chosen && !search_indexing_) return;
        const auto good = static_cast<std::size_t>(chosen ? shop_owned_selected_ : 0);
        const auto& entry = *goods[good].entry;
        if (chosen) ImGui::TextUnformatted(property_shop::name(good, language_).c_str());
        const auto model = goods[good].model;
        if (model || search_indexing_) {
            const bool large = entry.category == property_catalog::Category::Boat ||
                entry.category == property_catalog::Category::Aircraft;
            ImGui::BeginDisabled(!chosen || !vehicle_spawn::available() || vehicle_spawn::busy() ||
                vehicle_spawn::unlock_pending());
            if (ImGui::Button(text(Text::ShopDeliver))) {
                std::optional<vehicle_paint::Scheme> paint;
                if (const auto found = favorite_paints_.find(model); found != favorite_paints_.end())
                    paint = found->second;
                vehicle_spawn::spawn_model(model, large ? std::max(spawn_distance_, 15.0f) : spawn_distance_, false,
                    vehicle_spawn::unlocked_spawn_available(), paint);
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
        }
        if (!model || search_indexing_) {
            ImGui::BeginDisabled(!chosen || !property_shop::can_visit(good));
            if (ImGui::Button(text(Text::ShopVisit))) property_shop::visit(good);
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::BeginDisabled(!chosen || !game_features::location_controls_available());
            if (ImGui::Button(text(Text::ShopSetAddress))) property_shop::set_address_here(good);
            ImGui::EndDisabled();
            ImGui::SameLine();
        }
        ImGui::BeginDisabled(!chosen || player_progress::cash_busy());
        const bool sell = ImGui::Button(text(Text::ShopSell));
        ImGui::EndDisabled();
        if (shop_confirmed("##shop_sell_question", sell, Text::ShopSellQuestion, good, property_shop::sale_value(good),
                Text::ShopSell))
            property_shop::sell(good);
        if (!chosen) return;
        if (entry.category == property_catalog::Category::Boat) ImGui::TextDisabled("%s", text(Text::ShopBoatHint));
        if (!model && !property_shop::has_address(good)) ImGui::TextDisabled("%s", text(Text::ShopNoAddress));
    }

    void draw_shop_sale() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::ShopSaleSection));
        const auto cash = player_progress::cash_now();
        if (cash >= 0) ImGui::Text(text(Text::ShopCash), dollars(cash).c_str());
        else ImGui::TextDisabled("%s", text(Text::ShopCashUnknown));
        shop_category_combo(Text::ShopCategory, shop_filter_);
        const auto goods = property_catalog::goods();
        const auto listed = [&](std::size_t good) {
            return !property_shop::owned(good) &&
                (!shop_filter_ || static_cast<int>(goods[good].entry->category) + 1 == shop_filter_);
        };
        if (!search_indexing_) {
            ImGui::BeginChild("##shop_sale", ImVec2(0.0f, shop_list_height(goods.size(), 12.0f)),
                ImGuiChildFlags_Borders | ImGuiChildFlags_NavFlattened);
            for (std::size_t i = 0; i < goods.size(); ++i)
                if (listed(i) && shop_row(i, shop_selected_ == static_cast<int>(i), dollars(goods[i].entry->price)))
                    shop_selected_ = static_cast<int>(i);
            ImGui::EndChild();
        }
        const bool chosen = shop_selected_ >= 0 && listed(shop_selected_);
        const auto good = static_cast<std::size_t>(chosen ? shop_selected_ : 0);
        const auto& entry = *goods[good].entry;
        if (chosen) {
            constexpr Text about[]{Text::ShopHomeAbout, Text::ShopBusinessAbout, Text::ShopBoatAbout, Text::ShopCarAbout,
                Text::ShopBikeAbout, Text::ShopAircraftAbout};
            static_assert(std::size(about) == property_catalog::category_count);
            ImGui::TextUnformatted(property_shop::name(good, language_).c_str());
            ImGui::TextWrapped("%s", text(about[static_cast<std::size_t>(entry.category)]));
            if (const auto hourly = property_catalog::hourly_income(entry, entry.price); hourly > 0.0)
                ImGui::Text(text(Text::ShopEarns), dollars(std::llround(hourly)).c_str());
        }
        ImGui::BeginDisabled(!chosen || !property_shop::available() || player_progress::cash_busy() ||
            game_features::queue_busy() || (cash >= 0 && cash < entry.price));
        const bool buy = ImGui::Button(text(Text::ShopBuy));
        ImGui::EndDisabled();
        // A place can be looked at before it is bought. The owned part has the same button, hence the scope.
        if (!goods[good].model || search_indexing_) {
            ImGui::SameLine();
            ImGui::PushID("sale");
            ImGui::BeginDisabled(!chosen || !property_shop::can_visit(good));
            if (ImGui::Button(text(Text::ShopVisit))) property_shop::visit(good);
            ImGui::EndDisabled();
            ImGui::PopID();
        }
        if (chosen && cash >= 0 && cash < entry.price) {
            ImGui::SameLine();
            ImGui::TextDisabled("%s", text(Text::NotEnoughCash));
        }
        if (shop_confirmed("##shop_buy_question", buy, Text::ShopBuyQuestion, good, entry.price, Text::ShopBuy))
            property_shop::buy(good);
    }

    void draw_attributes_tab() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::PlayerProgressSection));
        ImGui::TextWrapped("%s", text(Text::ProgressHelp));
        ImGui::RadioButton(text(Text::CharacterLucia), &progress_character_, 0);
        ImGui::SameLine();
        ImGui::RadioButton(text(Text::CharacterJason), &progress_character_, 1);
        const Text labels[]{Text::AttributeHealth, Text::AttributeStamina, Text::AttributeMelee, Text::AttributeFocus};
        for (int i = 0; i < 4; ++i)
            ImGui::SliderInt(text(labels[i]), &attribute_ranks_[progress_character_][i], 0, 100);
        ImGui::BeginDisabled(!player_progress::attributes_available());
        if (ImGui::Button(text(Text::ApplyAttributes)))
            player_progress::set_attributes(progress_character_, attribute_ranks_[progress_character_]);
        ImGui::EndDisabled();
        draw_body_shape();
        draw_criminal_profiles();
        section(text(Text::RelationshipPoints));
        ImGui::TextWrapped("%s", text(Text::RelationshipHelp));
        const float relation = player_progress::relationship_now();
        const int low = player_progress::relationship_low(), high = player_progress::relationship_high();
        if (!std::isfinite(relation)) ImGui::TextDisabled("%s", text(Text::RelationshipNowUnknown));
        else if (low >= 0) ImGui::Text(text(Text::RelationshipNow), relation, low, high);
        else ImGui::Text(text(Text::RelationshipNowValue), relation);
        // The value starts on the game's and follows it until edited.
        if (!relationship_edited_ && std::isfinite(relation))
            relationship_points_ = std::clamp(static_cast<int>(std::lround(relation)), 0, 100);
        if (ImGui::SliderInt(text(Text::RelationshipPoints), &relationship_points_, 0, 100)) relationship_edited_ = true;
        ImGui::BeginDisabled(!player_progress::relationship_available());
        if (ImGui::Button(text(Text::ApplyRelationship)) && player_progress::set_relationship(relationship_points_))
            relationship_edited_ = false;
        ImGui::EndDisabled();
        option_checkbox(Option::LockRelationship);
    }

    // Body shape: fat and muscle per character. A slider that is moved while it's off switches it on.
    void draw_body_shape() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::BodyShapeSection));
        ImGui::TextWrapped("%s", text(Text::BodyShapeHelp));
        option_checkbox(Option::BodyShape);
        struct Row { Text fat, muscle; };
        const Row rows[body_shape::character_count]{{Text::LuciaFat, Text::LuciaMuscle}, {Text::JasonFat, Text::JasonMuscle}};
        const auto save = [this](int character) {
            const auto shape = body_shape::shape(character);
            save_preference(body_fat_preferences_[character], static_cast<DWORD>(shape.fat + 100));
            save_preference(body_muscle_preferences_[character], static_cast<DWORD>(shape.muscle + 100));
        };
        ImGui::BeginDisabled(!body_shape::available());
        for (int character = 0; character < body_shape::character_count; ++character) {
            auto shape = body_shape::shape(character);
            const auto slider = [&](Text label, int& value) {
                ImGui::SetNextItemWidth(220.0f * dpi_scale_);
                if (ImGui::SliderInt(text(label), &value, body_controls::percent_min, body_controls::percent_max, "%+d%%",
                        ImGuiSliderFlags_AlwaysClamp)) {
                    body_shape::set_shape(character, shape);
                    if (!body_shape::enabled()) body_shape::set_enabled(true);
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) save(character);
            };
            slider(rows[character].fat, shape.fat);
            slider(rows[character].muscle, shape.muscle);
        }
        if (ImGui::Button(text(Text::ResetBodyShape)))
            for (int character = 0; character < body_shape::character_count; ++character) {
                body_shape::set_shape(character, {});
                save(character);
            }
        ImGui::EndDisabled();
    }

    // Criminal profile per character: what the game has now, a profile list that applies at once,
    // the exact score and the lock.
    void draw_criminal_profiles() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::CriminalProfileSection));
        ImGui::TextWrapped("%s", text(Text::CriminalProfileHelp));
        const bool available = player_progress::criminal_record_available();
        const Text names[]{Text::ProfileProfessional, Text::ProfileHardened, Text::ProfileViolent,
            Text::ProfilePsycho, Text::ProfileIrredeemable};
        static_assert(std::size(names) == player_progress::criminal_profile_count);
        struct Row { Text name, profile, score; Option lock; };
        const Row rows[]{{Text::CharacterLucia, Text::LuciaProfile, Text::LuciaScore, Option::LockLuciaProfile},
            {Text::CharacterJason, Text::JasonProfile, Text::JasonScore, Option::LockJasonProfile}};
        for (int character = 0; character < 2; ++character) {
            const auto& row = rows[character];
            ImGui::PushID(character);
            const int profile = player_progress::criminal_profile(character);
            const float score = player_progress::criminal_score(character);
            std::string name = text(row.name);
            if (const auto id = name.find("##"); id != std::string::npos) name.resize(id);
            ImGui::TextUnformatted(name.c_str());
            ImGui::SameLine();
            if (profile >= 0 && std::isfinite(score))
                ImGui::TextDisabled(text(Text::CriminalProfileNow), text(names[profile]), score);
            else
                ImGui::TextDisabled("%s", text(Text::CriminalProfileUnknown));
            ImGui::BeginDisabled(!available);
            // The list shows the game's profile; picking one applies it.
            int pick = std::max(profile, 0);
            if (ImGui::BeginCombo(text(row.profile), profile >= 0 ? text(names[pick]) : "")) {
                for (int i = 0; i < player_progress::criminal_profile_count; ++i) {
                    if (ImGui::Selectable(text(names[i]), i == profile)) player_progress::set_criminal_profile(character, i);
                    if (i == profile) ImGui::SetItemDefaultFocus();
                }
                ImGui::EndCombo();
            }
            if (!criminal_score_edited_[character] && std::isfinite(score))
                criminal_score_[character] = std::clamp(static_cast<int>(std::lround(score)),
                    player_progress::criminal_score_min, player_progress::criminal_score_max);
            if (ImGui::SliderInt(text(row.score), &criminal_score_[character], player_progress::criminal_score_min,
                    player_progress::criminal_score_max))
                criminal_score_edited_[character] = true;
            ImGui::SameLine();
            if (ImGui::Button(text(Text::ApplyCriminalScore)) &&
                player_progress::set_criminal_score(character, criminal_score_[character]))
                criminal_score_edited_[character] = false;
            ImGui::EndDisabled();
            option_checkbox(row.lock);
            ImGui::PopID();
        }
    }

    // Vehicle browser: Favorites, Recent, All and the catalog's classes on the left, the matching
    // vehicles on the right. Favorites and recent spawns are stored as model keys, so they survive
    // catalog changes; a key missing from the catalog shows as hex until the runtime scan finds it.
    struct SpawnRow {
        std::uint64_t model{};
        std::size_t preset{};
    };

    std::string vehicle_name(std::uint64_t model, std::size_t preset) const {
        if (preset) return vehicle_spawn::preset_name(preset, language_);
        char key[24];
        std::snprintf(key, sizeof(key), "0x%016llX", static_cast<unsigned long long>(model));
        return key;
    }

    void sort_by_name(std::vector<SpawnRow>& rows) const {
        std::sort(rows.begin(), rows.end(), [this](const SpawnRow& a, const SpawnRow& b) {
            return vehicle_name(a.model, a.preset) < vehicle_name(b.model, b.preset);
        });
    }

    bool favorites_tab_visible() const { return !favorites_.empty() || !vehicle_favorites_.empty(); }

    // Primary colour, with the secondary one in the lower right half.
    static void draw_paint_swatch(const vehicle_paint::Scheme& scheme, ImVec2 min, float size) {
        const auto color = [](vehicle_paint::Color c) {
            return ImGui::GetColorU32(ImVec4(c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, 1.0f));
        };
        const ImVec2 max(min.x + size, min.y + size);
        auto* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(min, max, color(scheme.primary));
        if (scheme.paint_secondary)
            draw->AddTriangleFilled(ImVec2(max.x, min.y), max, ImVec2(min.x, max.y), color(scheme.secondary));
        draw->AddRect(min, max, ImGui::GetColorU32(ImGuiCol_TextDisabled));
    }

    // Right-click menu of a vehicle in the Favorites tab and the spawn list.
    void draw_favorite_vehicle_menu(std::uint64_t model) {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        if (ImGui::MenuItem(text(is_vehicle_favorite(model) ? Text::FavoriteRemove : Text::FavoriteAdd)))
            toggle_vehicle_favorite(model);
        ImGui::Separator();
        draw_favorite_color(model);
    }

    // Popup contents: the colours a favorite vehicle spawns in. Starts from the Paint section's
    // colours; changing one turns the option on and makes the vehicle a favorite.
    void draw_favorite_color(std::uint64_t model) {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        const auto saved = favorite_paints_.find(model);
        bool painted = saved != favorite_paints_.end();
        if (ImGui::IsWindowAppearing()) {
            const auto start = painted ? saved->second : vehicle_paint::Scheme{paint_color(paint_primary_),
                paint_color(paint_secondary_), paint_secondary_enabled_};
            set_paint(favorite_primary_, rgb_dword(start.primary));
            set_paint(favorite_secondary_, rgb_dword(start.secondary));
            favorite_secondary_enabled_ = start.paint_secondary;
        }
        const auto scheme = [this] {
            return vehicle_paint::Scheme{paint_color(favorite_primary_), paint_color(favorite_secondary_),
                favorite_secondary_enabled_};
        };
        const auto before = scheme();
        const bool toggled = ImGui::Checkbox(text(Text::FavoriteVehicleColorOn), &painted);
        // Not on the menu's first row: there, A would remove the favorite.
        ImGui::SetItemDefaultFocus();
        ImGui::PushItemWidth(240.0f * dpi_scale_);
        draw_paint_colors(favorite_primary_, favorite_secondary_, favorite_secondary_enabled_);
        ImGui::PopItemWidth();
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 26.0f);
        ImGui::TextDisabled("%s", text(Text::FavoriteVehicleColorHelp));
        ImGui::PopTextWrapPos();
        const bool edited = !(scheme() == before);
        if (edited || (toggled && painted)) {
            if (!is_vehicle_favorite(model)) toggle_vehicle_favorite(model);
            favorite_paints_[model] = scheme();
            favorite_paints_dirty_ = true;
        } else if (toggled) {
            favorite_paints_.erase(model);
            favorite_paints_dirty_ = true;
        }
    }

    // Favorites tab: one button per favorite vehicle, wrapped to the page width. Spawns with the
    // Vehicle tab's distance, enter and unlocked settings.
    void draw_favorite_vehicles() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::FavoriteVehiclesSection));
        if (vehicle_favorites_.empty()) {
            ImGui::TextDisabled("%s", text(Text::FavoriteVehiclesEmpty));
            return;
        }
        std::vector<SpawnRow> rows;
        for (const auto model : vehicle_favorites_) rows.push_back({model, vehicle_spawn::find_preset(model)});
        sort_by_name(rows);
        const bool can_spawn = vehicle_spawn::available() && !vehicle_spawn::busy() && !vehicle_spawn::unlock_pending();
        const auto& style = ImGui::GetStyle();
        const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        for (std::size_t i = 0; i < rows.size(); ++i) {
            const auto& row = rows[i];
            const auto name = vehicle_name(row.model, row.preset);
            const auto paint = favorite_paints_.find(row.model);
            const bool painted = paint != favorite_paints_.end();
            const float swatch = ImGui::GetFontSize() * 0.8f;
            const float width = ImGui::CalcTextSize(name.c_str()).x + style.FramePadding.x * 2.0f +
                (painted ? swatch + style.ItemInnerSpacing.x : 0.0f);
            if (i > 0 && ImGui::GetItemRectMax().x + style.ItemSpacing.x + width <= right) ImGui::SameLine();
            ImGui::PushID(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(row.model)));
            ImGui::BeginDisabled(!can_spawn);
            ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.0f, 0.5f));
            if (ImGui::Button(name.c_str(), ImVec2(width, 0.0f))) spawn_vehicle_model(row.model);
            ImGui::PopStyleVar();
            if (painted) {
                const auto min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
                draw_paint_swatch(paint->second, ImVec2(max.x - style.FramePadding.x - swatch,
                    (min.y + max.y - swatch) * 0.5f), swatch);
            }
            ImGui::EndDisabled();
            if (pad_favorite_pressed()) toggle_vehicle_favorite(row.model);
            if (pad_menu_pressed(Text::PadHintColors)) ImGui::OpenPopup("##favorite_vehicle_menu");
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("%s\n%s", row.preset ? vehicle_spawn::preset_internal_name(row.preset) : name.c_str(),
                    text(Text::FavoriteVehicleTooltip));
            if (ImGui::BeginPopupContextItem("##favorite_vehicle_menu")) {
                draw_favorite_vehicle_menu(row.model);
                ImGui::EndPopup();
            }
            ImGui::PopID();
        }
        ImGui::BeginDisabled(!can_spawn);
        ImGui::BeginDisabled(!vehicle_spawn::seat_available());
        ImGui::Checkbox(text(Text::EnterSpawnedVehicle), &spawn_enter_vehicle_);
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!vehicle_spawn::unlocked_spawn_available());
        ImGui::Checkbox(text(Text::SpawnUnlocked), &spawn_unlocked_);
        ImGui::EndDisabled();
        draw_spawn_remove_tracker();
        ImGui::EndDisabled();
        if (vehicle_spawn::busy() && ImGui::Button(text(Text::StopVehicleSpawn))) vehicle_spawn::cancel();
    }

    // Saved at once, like Paint spawned vehicles: it is a lasting preference, unlike the other
    // spawn options.
    void draw_spawn_remove_tracker() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        ImGui::BeginDisabled(!trainer_features::tracker_available());
        if (ImGui::Checkbox(text(Text::SpawnRemoveTracker), &spawn_remove_tracker_)) {
            trainer_features::set_remove_tracker_on_spawn(spawn_remove_tracker_);
            save_preference(L"RemoveTrackerSpawned", spawn_remove_tracker_ ? 1u : 0u);
        }
        ImGui::EndDisabled();
    }

    void spawn_vehicle_model(std::uint64_t model) {
        std::optional<vehicle_paint::Scheme> paint;
        if (const auto found = favorite_paints_.find(model); found != favorite_paints_.end()) paint = found->second;
        if (!vehicle_spawn::spawn_model(model, spawn_distance_, spawn_enter_vehicle_, spawn_unlocked_, paint)) return;
        if (!model) return;
        recent_vehicles_.erase(std::remove(recent_vehicles_.begin(), recent_vehicles_.end(), model),
            recent_vehicles_.end());
        recent_vehicles_.insert(recent_vehicles_.begin(), model);
        if (recent_vehicles_.size() > recent_vehicle_limit) recent_vehicles_.resize(recent_vehicle_limit);
        save_model_list(L"RecentVehicles", recent_vehicles_);
    }

    bool is_vehicle_favorite(std::uint64_t model) const {
        return std::find(vehicle_favorites_.begin(), vehicle_favorites_.end(), model) != vehicle_favorites_.end();
    }

    void toggle_vehicle_favorite(std::uint64_t model) {
        const auto found = std::find(vehicle_favorites_.begin(), vehicle_favorites_.end(), model);
        const bool add = found == vehicle_favorites_.end();
        if (add) vehicle_favorites_.push_back(model);
        else {
            vehicle_favorites_.erase(found);
            if (favorite_paints_.erase(model)) favorite_paints_dirty_ = true;
        }
        save_model_list(L"VehicleFavorites", vehicle_favorites_);
        gta6master_log::write(std::string(add ? "Vehicle favorite added: " : "Vehicle favorite removed: ") +
            vehicle_name(model, vehicle_spawn::find_preset(model)));
    }

    static std::wstring load_string(const wchar_t* name) {
        DWORD size{};
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", name, RRF_RT_REG_SZ, nullptr, nullptr,
                &size) != ERROR_SUCCESS || size <= sizeof(wchar_t))
            return {};
        std::wstring stored(size / sizeof(wchar_t), L'\0');
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", name, RRF_RT_REG_SZ, nullptr,
                stored.data(), &size) != ERROR_SUCCESS)
            return {};
        stored.resize(wcsnlen(stored.c_str(), stored.size()));
        return stored;
    }

    static void save_string(const wchar_t* name, const std::wstring& data) {
        const auto bytes = static_cast<DWORD>((data.size() + 1) * sizeof(wchar_t));
        if (RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\gta6master", name, REG_SZ, data.c_str(), bytes) !=
                ERROR_SUCCESS)
            gta6master_log::write("Could not save preference " + utf8(name) + ".");
    }

    // REG_SZ of comma-separated hex model keys.
    static std::vector<std::uint64_t> load_model_list(const wchar_t* name, std::size_t limit) {
        std::vector<std::uint64_t> models;
        const auto stored = load_string(name);
        std::size_t start = 0;
        while (start < stored.size() && models.size() < limit) {
            const auto end = std::min(stored.find(L',', start), stored.size());
            const auto item = stored.substr(start, end - start);
            wchar_t* parsed_end{};
            const auto model = std::wcstoull(item.c_str(), &parsed_end, 16);
            if (model && parsed_end && *parsed_end == L'\0' &&
                std::find(models.begin(), models.end(), model) == models.end())
                models.push_back(model);
            start = end + 1;
        }
        return models;
    }

    static void save_model_list(const wchar_t* name, const std::vector<std::uint64_t>& models) {
        std::wstring data;
        for (const auto model : models) {
            wchar_t key[24];
            std::swprintf(key, std::size(key), L"0x%016llX", static_cast<unsigned long long>(model));
            if (!data.empty()) data += L',';
            data += key;
        }
        save_string(name, data);
    }

    // REG_SZ of comma-separated "0xMODEL=RRGGBB" or "0xMODEL=RRGGBB/RRGGBB" (with a secondary
    // colour). Kept apart from VehicleFavorites so older versions still read that list.
    void load_favorite_paints() {
        favorite_paints_.clear();
        const auto stored = load_string(L"VehicleFavoriteColors");
        std::size_t start = 0;
        while (start < stored.size()) {
            const auto end = std::min(stored.find(L',', start), stored.size());
            const auto item = stored.substr(start, end - start);
            start = end + 1;
            wchar_t* at{};
            const auto model = std::wcstoull(item.c_str(), &at, 16);
            if (!is_vehicle_favorite(model) || *at != L'=') continue;
            const auto primary = std::wcstoul(at + 1, &at, 16);
            const bool two = *at == L'/';
            const auto secondary = two ? std::wcstoul(at + 1, &at, 16) : 0ul;
            if (*at != L'\0' || primary > 0xFFFFFF || secondary > 0xFFFFFF) continue;
            favorite_paints_[model] = {rgb_color(primary), rgb_color(secondary), two};
        }
    }

    void save_favorite_paints() {
        favorite_paints_dirty_ = false;
        std::wstring data;
        for (const auto model : vehicle_favorites_) {
            const auto found = favorite_paints_.find(model);
            if (found == favorite_paints_.end()) continue;
            wchar_t entry[48];
            std::swprintf(entry, std::size(entry), L"0x%016llX=%06lX", static_cast<unsigned long long>(model),
                rgb_dword(found->second.primary));
            if (!data.empty()) data += L',';
            data += entry;
            if (found->second.paint_secondary) {
                std::swprintf(entry, std::size(entry), L"/%06lX", rgb_dword(found->second.secondary));
                data += entry;
            }
        }
        save_string(L"VehicleFavoriteColors", data);
        gta6master_log::write("Favorite vehicle colours saved (" + std::to_string(favorite_paints_.size()) + ").");
    }

    void load_vehicle_lists() {
        vehicle_favorites_ = load_model_list(L"VehicleFavorites", 512);
        load_favorite_paints();
        recent_vehicles_ = load_model_list(L"RecentVehicles", recent_vehicle_limit);
        spawn_view_ = vehicle_favorites_.empty() ? spawn_view_all : spawn_view_favorites;
    }

    static vehicle_paint::Color paint_color(const float (&rgb)[3]) {
        const auto byte = [](float v) { return static_cast<std::uint8_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f)); };
        return {byte(rgb[0]), byte(rgb[1]), byte(rgb[2])};
    }
    static DWORD rgb_dword(vehicle_paint::Color c) {
        return (DWORD{c.r} << 16) | (DWORD{c.g} << 8) | c.b;
    }
    static vehicle_paint::Color rgb_color(DWORD value) {
        return {static_cast<std::uint8_t>(value >> 16), static_cast<std::uint8_t>(value >> 8),
            static_cast<std::uint8_t>(value)};
    }
    static DWORD paint_dword(const float (&rgb)[3]) { return rgb_dword(paint_color(rgb)); }
    static void set_paint(float (&rgb)[3], DWORD value) {
        rgb[0] = static_cast<float>((value >> 16) & 0xFF) / 255.0f;
        rgb[1] = static_cast<float>((value >> 8) & 0xFF) / 255.0f;
        rgb[2] = static_cast<float>(value & 0xFF) / 255.0f;
    }

    void sync_spawn_paint() {
        vehicle_paint::set_spawn_paint(paint_spawned_, paint_color(paint_primary_), paint_color(paint_secondary_),
            paint_secondary_enabled_);
    }

    void save_paint_preferences() {
        save_preference(L"PaintPrimary", paint_dword(paint_primary_));
        save_preference(L"PaintSecondary", paint_dword(paint_secondary_));
        save_preference(L"PaintSecondaryEnabled", paint_secondary_enabled_ ? 1u : 0u);
        save_preference(L"PaintSpawnedVehicles", paint_spawned_ ? 1u : 0u);
        sync_spawn_paint();
    }

    void load_paint_preferences() {
        const auto load = [](const wchar_t* name) -> std::optional<DWORD> {
            DWORD value{};
            DWORD size = sizeof(value);
            if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\gta6master", name, RRF_RT_REG_DWORD, nullptr, &value,
                    &size) != ERROR_SUCCESS)
                return std::nullopt;
            return value;
        };
        if (const auto value = load(L"PaintPrimary"); value && *value <= 0xFFFFFF) set_paint(paint_primary_, *value);
        if (const auto value = load(L"PaintSecondary"); value && *value <= 0xFFFFFF) set_paint(paint_secondary_, *value);
        if (const auto value = load(L"PaintSecondaryEnabled")) paint_secondary_enabled_ = *value != 0;
        if (const auto value = load(L"PaintSpawnedVehicles")) paint_spawned_ = *value != 0;
        sync_spawn_paint();
    }

    // The colour fields and preset swatches of the Paint section and of a favorite vehicle's menu.
    // Returns true when a change is finished (a dragged colour only once it is let go).
    bool draw_paint_colors(float (&primary)[3], float (&secondary)[3], bool& secondary_enabled) {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        struct Preset {
            Text name;
            DWORD rgb;
        };
        static constexpr Preset presets[]{
            {Text::PaintPresetRed, 0xC81414}, {Text::PaintPresetOrange, 0xE6640A}, {Text::PaintPresetYellow, 0xF0C814},
            {Text::PaintPresetLime, 0x78C81E}, {Text::PaintPresetGreen, 0x146E28}, {Text::PaintPresetTeal, 0x14A0A0},
            {Text::PaintPresetBlue, 0x1E46C8}, {Text::PaintPresetNavy, 0x0F1E4B}, {Text::PaintPresetPurple, 0x6E28B4},
            {Text::PaintPresetPink, 0xE65AA0}, {Text::PaintPresetWhite, 0xF0F0F0}, {Text::PaintPresetSilver, 0x9BA0A5},
            {Text::PaintPresetBlack, 0x0C0C0E},
        };
        bool changed = false;
        const ImGuiColorEditFlags edit_flags = ImGuiColorEditFlags_DisplayRGB | ImGuiColorEditFlags_InputRGB;
        ImGui::ColorEdit3(text(Text::PaintPrimary), primary, edit_flags);
        if (ImGui::IsItemDeactivatedAfterEdit()) changed = true;
        ImGui::BeginDisabled(!secondary_enabled);
        ImGui::ColorEdit3(text(Text::PaintSecondary), secondary, edit_flags);
        if (ImGui::IsItemDeactivatedAfterEdit()) changed = true;
        ImGui::EndDisabled();
        if (ImGui::Checkbox(text(Text::PaintSecondaryEnabled), &secondary_enabled)) changed = true;

        const float swatch = ImGui::GetFrameHeight();
        const float right_edge = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        for (std::size_t i = 0; i < std::size(presets); ++i) {
            ImGui::PushID(static_cast<int>(i));
            float rgb[3];
            set_paint(rgb, presets[i].rgb);
            if (ImGui::ColorButton("##paint_preset", ImVec4(rgb[0], rgb[1], rgb[2], 1.0f),
                    ImGuiColorEditFlags_NoTooltip, ImVec2(swatch, swatch))) {
                std::copy(std::begin(rgb), std::end(rgb), primary);
                changed = true;
            }
            if (ImGui::IsItemClicked(ImGuiMouseButton_Right) || pad_menu_pressed(Text::PaintSecondary)) {
                std::copy(std::begin(rgb), std::end(rgb), secondary);
                secondary_enabled = true;
                changed = true;
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s (#%06lX)\n%s", text(presets[i].name), static_cast<unsigned long>(presets[i].rgb),
                    text(Text::PaintPresetsTooltip));
            ImGui::PopID();
            const float next = ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + swatch;
            if (i + 1 < std::size(presets) && next < right_edge) ImGui::SameLine();
        }
        return changed;
    }

    void draw_vehicle_paint() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        if (draw_paint_colors(paint_primary_, paint_secondary_, paint_secondary_enabled_)) save_paint_preferences();

        const bool available = vehicle_paint::available();
        ImGui::BeginDisabled(!available || game_features::queue_busy());
        // queue_action reports its own refusal in the footer.
        if (ImGui::Button(text(Text::PaintApply)))
            vehicle_paint::paint_current(paint_color(paint_primary_), paint_color(paint_secondary_),
                paint_secondary_enabled_);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::PaintRestore))) vehicle_paint::restore_current();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!available);
        if (ImGui::Checkbox(text(Text::PaintSpawned), &paint_spawned_)) save_paint_preferences();
        ImGui::EndDisabled();

        switch (vehicle_paint::catalog_state()) {
        case vehicle_paint::CatalogState::Ready:
            ImGui::TextDisabled(text(Text::PaintCatalogCount), static_cast<unsigned>(vehicle_paint::catalog_count()));
            break;
        case vehicle_paint::CatalogState::Loading: ImGui::TextDisabled("%s", text(Text::PaintCatalogLoading)); break;
        case vehicle_paint::CatalogState::Failed: ImGui::TextDisabled("%s", text(Text::PaintCatalogFailed)); break;
        default: ImGui::TextDisabled("%s", text(Text::PaintCatalogNotLoaded)); break;
        }
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("%s", text(Text::PaintHelp));
        ImGui::PopTextWrapPos();
    }

    void draw_vehicle_browser() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        const bool search_changed = ImGui::InputText(text(Text::SpawnSearch), spawn_search_, sizeof(spawn_search_));
        note_text_field();
        const auto model_count = vehicle_spawn::preset_count();
        const auto category_count = vehicle_spawn::category_count();
        std::vector<unsigned> category_matches(category_count);
        unsigned all_matches{};
        for (std::size_t i = 1; i < model_count; ++i) {
            if (!vehicle_spawn::preset_matches(i, spawn_search_)) continue;
            ++all_matches;
            ++category_matches[std::min(vehicle_spawn::preset_category(i), category_count - 1)];
        }
        const auto list_rows = [this](const std::vector<std::uint64_t>& models) {
            std::vector<SpawnRow> rows;
            for (const auto model : models) {
                const auto preset = vehicle_spawn::find_preset(model);
                if (preset ? vehicle_spawn::preset_matches(preset, spawn_search_) : !spawn_search_[0])
                    rows.push_back({model, preset});
            }
            return rows;
        };
        auto favorite_rows = list_rows(vehicle_favorites_);
        auto recent_rows = list_rows(recent_vehicles_);
        const auto view_count = [&](int view) -> unsigned {
            if (view == spawn_view_favorites) return static_cast<unsigned>(favorite_rows.size());
            if (view == spawn_view_recent) return static_cast<unsigned>(recent_rows.size());
            if (view == spawn_view_all) return all_matches;
            return category_matches[static_cast<std::size_t>(view)];
        };
        if (spawn_view_ >= static_cast<int>(category_count)) spawn_view_ = spawn_view_all;
        // A search that finds nothing in the open category looks through every vehicle instead.
        if (search_changed && spawn_search_[0] && !view_count(spawn_view_) && all_matches)
            spawn_view_ = spawn_view_all;
        ImGui::TextDisabled(text(Text::SpawnModelCount), all_matches, static_cast<unsigned>(model_count - 1));

        // The lists are left out of the menu search: they would add hundreds of vehicle names, and
        // the clipper would only report the rows visible in the off-screen window anyway.
        if (!search_indexing_) {
            const float row_height = ImGui::GetFrameHeight();
            const float pane_height = (row_height + ImGui::GetStyle().ItemSpacing.y) * 13.0f;
            // Flattened: the D-pad moves on to the rest of the page. Right on a category opens it
            // and enters the vehicle list, Left on a vehicle goes back to the open category.
            bool enter_models = false;
            constexpr ImGuiChildFlags pane_flags = ImGuiChildFlags_Borders | ImGuiChildFlags_NavFlattened;
            ImGui::BeginChild("##spawn_categories", ImVec2(190.0f * dpi_scale_, pane_height), pane_flags);
            const auto category_row = [&](int view, const char* name, bool always_enabled) {
                const auto count = view_count(view);
                char label[192];
                std::snprintf(label, sizeof(label), "%s (%u)###spawn_view_%d", name, count, view);
                ImGui::BeginDisabled(!always_enabled && !count && spawn_view_ != view);
                if (ImGui::Selectable(label, spawn_view_ == view)) spawn_view_ = view;
                if (focus_spawn_category_ && spawn_view_ == view) {
                    menu_search::focus_last_item();
                    focus_spawn_category_ = false;
                } else if ((always_enabled || count) && menu_search::take_nav_move(ImGuiDir_Right)) {
                    spawn_view_ = view;
                    enter_models = true;
                }
                ImGui::EndDisabled();
            };
            category_row(spawn_view_favorites, text(Text::SpawnFavoritesCategory), true);
            category_row(spawn_view_recent, text(Text::SpawnRecentCategory), true);
            ImGui::Separator();
            category_row(spawn_view_all, text(Text::SpawnAllCategories), true);
            for (std::size_t i = 0; i < category_count; ++i)
                category_row(static_cast<int>(i), text(vehicle_spawn::category_name(i)), false);
            ImGui::EndChild();
            ImGui::SameLine();

            std::vector<SpawnRow> rows;
            if (spawn_view_ == spawn_view_favorites) {
                rows = std::move(favorite_rows);
                sort_by_name(rows);
            } else if (spawn_view_ == spawn_view_recent) {
                rows = std::move(recent_rows);
            } else {
                for (std::size_t i = 1; i < model_count; ++i)
                    if ((spawn_view_ == spawn_view_all ||
                            vehicle_spawn::preset_category(i) == static_cast<std::size_t>(spawn_view_)) &&
                        vehicle_spawn::preset_matches(i, spawn_search_))
                        rows.push_back({vehicle_spawn::preset_model(i), i});
            }
            ImGui::BeginChild("##spawn_models", ImVec2(0.0f, pane_height), pane_flags);
            if (rows.empty()) {
                ImGui::PushTextWrapPos(0.0f);
                ImGui::TextDisabled("%s", text(spawn_search_[0] ? Text::SpawnNoMatches :
                    spawn_view_ == spawn_view_favorites ? Text::SpawnFavoritesEmpty :
                    spawn_view_ == spawn_view_recent ? Text::SpawnRecentEmpty : Text::SpawnNoMatches));
                ImGui::PopTextWrapPos();
            }
            const bool show_category = spawn_view_ < 0;
            const auto& style = ImGui::GetStyle();
            ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, ImVec2(0.0f, 0.5f));
            ImGuiListClipper clipper;
            clipper.Begin(static_cast<int>(rows.size()), row_height + style.ItemSpacing.y);
            int enter_row = -1;
            if (enter_models && !rows.empty()) {
                const auto selected = std::find_if(rows.begin(), rows.end(),
                    [this](const SpawnRow& row) { return row.model == spawn_model_; });
                enter_row = selected == rows.end() ? 0 : static_cast<int>(selected - rows.begin());
                clipper.IncludeItemByIndex(enter_row);
            }
            while (clipper.Step()) {
                for (int r = clipper.DisplayStart; r < clipper.DisplayEnd; ++r) {
                    const auto& row = rows[static_cast<std::size_t>(r)];
                    ImGui::PushID(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(row.model)));
                    const bool favorite = is_vehicle_favorite(row.model);
                    if (favorite_star(favorite, text(favorite ? Text::FavoriteRemove : Text::FavoriteAdd)))
                        toggle_vehicle_favorite(row.model);
                    ImGui::SameLine(0.0f, style.ItemInnerSpacing.x);
                    const auto name = vehicle_name(row.model, row.preset);
                    const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
                    if (ImGui::Selectable(name.c_str(), spawn_model_ == row.model,
                            ImGuiSelectableFlags_AllowDoubleClick, ImVec2(0.0f, row_height))) {
                        spawn_model_ = row.model;
                        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) spawn_vehicle_model(row.model);
                    }
                    if (r == enter_row) menu_search::focus_last_item();
                    else if (menu_search::take_nav_move(ImGuiDir_Left)) focus_spawn_category_ = true;
                    if (pad_favorite_pressed()) toggle_vehicle_favorite(row.model);
                    if (pad_menu_pressed(Text::PadHintColors)) ImGui::OpenPopup("##favorite_vehicle_menu");
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
                        ImGui::SetTooltip("%s\n%s", row.preset ? vehicle_spawn::preset_internal_name(row.preset) :
                            name.c_str(), text(Text::SpawnDoubleClickTooltip));
                    const auto paint = favorite_paints_.find(row.model);
                    const bool painted = paint != favorite_paints_.end();
                    const float swatch = ImGui::GetFontSize() * 0.8f;
                    if (painted) {
                        const auto min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
                        draw_paint_swatch(paint->second, ImVec2(min.x + ImGui::CalcTextSize(name.c_str()).x +
                            style.ItemSpacing.x * 2.0f, (min.y + max.y - swatch) * 0.5f), swatch);
                    }
                    if (show_category && row.preset) {
                        const char* category = text(vehicle_spawn::category_name(vehicle_spawn::preset_category(row.preset)));
                        const auto min = ImGui::GetItemRectMin();
                        const auto category_size = ImGui::CalcTextSize(category);
                        const float name_end = min.x + ImGui::CalcTextSize(name.c_str()).x + style.ItemSpacing.x * 2.0f +
                            (painted ? swatch + style.ItemSpacing.x : 0.0f);
                        const float x = right - category_size.x - style.FramePadding.x;
                        if (x > name_end)
                            ImGui::GetWindowDrawList()->AddText(ImVec2(x, min.y + (row_height - category_size.y) * 0.5f),
                                ImGui::GetColorU32(ImGuiCol_TextDisabled), category);
                    }
                    if (ImGui::BeginPopupContextItem("##favorite_vehicle_menu")) {
                        draw_favorite_vehicle_menu(row.model);
                        ImGui::EndPopup();
                    }
                    ImGui::PopID();
                }
            }
            ImGui::PopStyleVar();
            ImGui::EndChild();
        }

        const auto selected_preset = vehicle_spawn::find_preset(spawn_model_);
        const auto selected_name = spawn_model_ ? vehicle_name(spawn_model_, selected_preset) :
            std::string(text(Text::SpawnNoneSelected));
        ImGui::TextWrapped(text(Text::SpawnSelected), selected_name.c_str());
        ImGui::BeginDisabled(!vehicle_spawn::available() || vehicle_spawn::busy() || vehicle_spawn::unlock_pending());
        ImGui::BeginDisabled(!spawn_model_);
        if (ImGui::Button(text(Text::SpawnVehicle))) spawn_vehicle_model(spawn_model_);
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (spawn_model_) {
            const bool favorite = is_vehicle_favorite(spawn_model_);
            if (ImGui::Button(text(favorite ? Text::SpawnFavoriteRemoveSelected : Text::SpawnFavoriteAddSelected)))
                toggle_vehicle_favorite(spawn_model_);
            ImGui::SameLine();
            // The same colours as the list's right-click menu, within reach of a controller.
            if (ImGui::Button(text(Text::FavoriteVehicleColor))) ImGui::OpenPopup("##favorite_color");
            if (ImGui::BeginPopup("##favorite_color")) {
                draw_favorite_color(spawn_model_);
                ImGui::EndPopup();
            }
            // Four buttons do not fit one line in every language.
            const auto& style = ImGui::GetStyle();
            const float copy_width = ImGui::CalcTextSize(text(Text::SpawnCopyCurrent), nullptr, true).x +
                style.FramePadding.x * 2.0f;
            const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
            if (ImGui::GetItemRectMax().x + style.ItemSpacing.x + copy_width <= right) ImGui::SameLine();
        }
        if (ImGui::Button(text(Text::SpawnCopyCurrent))) spawn_vehicle_model(0);
        ImGui::BeginDisabled(!vehicle_spawn::seat_available());
        ImGui::Checkbox(text(Text::EnterSpawnedVehicle), &spawn_enter_vehicle_);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!vehicle_spawn::unlocked_spawn_available());
        ImGui::Checkbox(text(Text::SpawnUnlocked), &spawn_unlocked_);
        ImGui::EndDisabled();
        draw_spawn_remove_tracker();
        ImGui::SliderFloat(text(Text::SpawnDistance), &spawn_distance_, 1.0f, 50.0f, "%.0f");
        ImGui::EndDisabled();
        if (vehicle_spawn::busy() && ImGui::Button(text(Text::StopVehicleSpawn))) vehicle_spawn::cancel();
        ImGui::BeginDisabled(!vehicle_spawn::runtime_catalog_available() ||
            vehicle_spawn::runtime_catalog_refresh_pending() || vehicle_spawn::busy());
        if (ImGui::Button(text(Text::RefreshRuntimeVehicleCatalog))) vehicle_spawn::refresh_runtime_catalog();
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!vehicle_spawn::collect_nearby_vehicle_models_available());
        if (ImGui::Button(text(Text::CollectNearbyVehicleModels))) vehicle_spawn::collect_nearby_vehicle_models();
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (vehicle_spawn::runtime_catalog_refresh_pending()) {
            ImGui::TextDisabled("%s", text(Text::RuntimeVehicleCatalogPending));
        } else {
            ImGui::TextDisabled(text(Text::RuntimeVehicleCatalogCount),
                static_cast<unsigned>(vehicle_spawn::runtime_catalog_count()));
        }
        ImGui::TextWrapped("%s", text(Text::SpawnBrowserHelp));
        ImGui::TextWrapped("%s", text(Text::SpawnHelp));
        ImGui::TextWrapped("%s", text(Text::SpawnSpecialHelp));
    }

    void draw_vehicle_tab() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::VehicleStatusSection));
        if (ImGui::Checkbox(text(Text::VehicleSpeedometerOverlay), &overlay_enabled_))
            save_preference(L"VehicleSpeedometerOverlay", overlay_enabled_ ? 1u : 0u);
        if (ImGui::BeginCombo(text(Text::VehicleSpeedUnit),
                text(speed_unit_ == 0 ? Text::Mph : Text::Kmh))) {
            if (ImGui::Selectable(text(Text::Mph), speed_unit_ == 0)) {
                speed_unit_ = 0;
                save_preference(L"VehicleSpeedUnit", 0);
            }
            if (ImGui::Selectable(text(Text::Kmh), speed_unit_ == 1)) {
                speed_unit_ = 1;
                save_preference(L"VehicleSpeedUnit", 1);
            }
            ImGui::EndCombo();
        }
        if (const auto speed_kmh = trainer_features::current_vehicle_speed_kmh()) {
            const auto speed = speed_unit_ == 0 ? *speed_kmh * (1.0f / 1.609344f) : *speed_kmh;
            ImGui::Text(text(speed_unit_ == 0 ? Text::VehicleSpeedMph : Text::VehicleSpeedKmh), speed);
        }
        if (const auto condition = trainer_features::current_vehicle_engine_condition())
            ImGui::Text(text(Text::VehicleEngineCondition), condition->current, condition->maximum,
                100.0f * condition->current / condition->maximum);
        section(text(Text::SpawnVehicleSection));
        draw_vehicle_browser();
        section(text(Text::PaintSection));
        draw_vehicle_paint();
        section(text(Text::VehicleMaintenanceSection));
        ImGui::BeginDisabled(!game_features::vehicle_repair_available());
        if (ImGui::Button(text(Text::RepairVehicle))) game_features::repair_current_vehicle();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::burst_vehicle_tyres_available());
        if (ImGui::Button(text(Text::BurstVehicleTyres))) game_features::burst_current_vehicle_tyres();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::explode_vehicle_available());
        if (ImGui::Button(text(Text::ExplodeVehicle))) game_features::explode_current_vehicle();
        ImGui::EndDisabled();
        option_checkbox(Option::AutoRepair);
        ImGui::BeginDisabled(!trainer_features::tracker_available() || trainer_features::tracker_pending());
        if (ImGui::Button(text(Text::RemoveTracker))) trainer_features::remove_vehicle_tracker();
        ImGui::EndDisabled();
        if (trainer_features::tracker_pending()) ImGui::TextDisabled("%s", text(Text::TrackerPending));
        ImGui::BeginDisabled(!vehicle_spawn::unlocked_spawn_available() || vehicle_spawn::unlock_pending() ||
            vehicle_spawn::busy());
        if (ImGui::Button(text(Text::UnlockCurrentVehicle))) vehicle_spawn::unlock_current_vehicle();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!vehicle_spawn::warp_nearest_available() ||
            vehicle_spawn::warp_nearest_pending() || vehicle_spawn::busy());
        if (ImGui::Button(text(Text::WarpNearestVehicle))) vehicle_spawn::warp_into_nearest_vehicle();
        ImGui::EndDisabled();
        ImGui::TextWrapped("%s", text(Text::WarpNearestVehicleHelp));
        section(text(Text::VehiclePerformanceSection));
        ImGui::SetNextItemWidth(220.0f * dpi_scale_);
        if (ImGui::SliderFloat(text(Text::VehicleBoostSpeed), &vehicle_boost_speed_, 5.0f, 150.0f, "%.0f m/s"))
            game_features::set_vehicle_boost_speed(vehicle_boost_speed_);
        ImGui::BeginDisabled(!game_features::vehicle_boost_available());
        if (ImGui::Button(text(Text::VehicleBoost))) game_features::boost_current_vehicle();
        ImGui::SameLine();
        if (ImGui::Button(text(Text::VehicleStop))) game_features::stop_current_vehicle();
        ImGui::EndDisabled();
        ImGui::SetNextItemWidth(220.0f * dpi_scale_);
        ImGui::BeginDisabled(!game_features::set_vehicle_power_increase_available());
        if (ImGui::SliderFloat(text(Text::VehiclePowerIncrease), &vehicle_power_increase_, 0.5f, 10.0f, "%.1f"))
            game_features::set_vehicle_power_increase(vehicle_power_increase_);
        ImGui::EndDisabled();
        ImGui::SetNextItemWidth(220.0f * dpi_scale_);
        ImGui::BeginDisabled(!game_features::set_vehicle_max_speed_available());
        if (ImGui::SliderFloat(text(Text::VehicleMaxSpeed), &vehicle_max_speed_, 5.0f, 300.0f, "%.0f m/s"))
            game_features::set_vehicle_max_speed(vehicle_max_speed_);
        ImGui::EndDisabled();
        ImGui::SetNextItemWidth(220.0f * dpi_scale_);
        ImGui::BeginDisabled(!game_features::set_vehicle_steer_bias_available());
        if (ImGui::SliderFloat(text(Text::VehicleSteerBias), &vehicle_steer_bias_, -1.0f, 1.0f, "%.1f"))
            game_features::set_vehicle_steer_bias(vehicle_steer_bias_);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::vehicle_controls_available());
        if (ImGui::Button(text(Text::EngineOn))) game_features::set_vehicle_engine(true);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::EngineOff))) game_features::set_vehicle_engine(false);
        ImGui::BeginDisabled(!game_features::kill_vehicle_engine_available());
        if (ImGui::Button(text(Text::KillVehicleEngine))) game_features::kill_current_vehicle_engine();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::vehicle_fuel_value_available());
        if (ImGui::Button(text(Text::FillVehicleFuel))) game_features::set_current_vehicle_fuel_value(1.0f);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::EmptyVehicleFuel))) game_features::set_current_vehicle_fuel_value(0.0f);
        ImGui::EndDisabled();
        ImGui::EndDisabled();
        option_checkbox(Option::InfiniteFuel);
        ImGui::BeginDisabled(!game_features::vehicle_controls_available());
        if (ImGui::Button(text(Text::CleanVehicle))) game_features::clean_current_vehicle();
        if (ImGui::Button(text(Text::DirtyVehicle))) game_features::dirty_current_vehicle();
        if (ImGui::Button(text(Text::UprightVehicle))) game_features::upright_current_vehicle();
        ImGui::EndDisabled();
        option_checkbox(Option::AutoUpright);
        ImGui::BeginDisabled(!game_features::launch_vehicle_available());
        if (ImGui::Button(text(Text::LaunchVehicle))) game_features::launch_current_vehicle();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::mark_vehicle_owned_available());
        if (ImGui::Button(text(Text::MarkVehicleOwned))) game_features::mark_current_vehicle_owned();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::extinguish_vehicle_available());
        if (ImGui::Button(text(Text::VehicleExtinguish))) game_features::extinguish_current_vehicle();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::vehicle_handbrake_available());
        if (ImGui::Button(text(Text::HandbrakeOn))) game_features::set_vehicle_handbrake(true);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::HandbrakeOff))) game_features::set_vehicle_handbrake(false);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::vehicle_burnout_available());
        if (ImGui::Button(text(Text::BurnoutOn))) game_features::set_vehicle_burnout(true);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::BurnoutOff))) game_features::set_vehicle_burnout(false);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::vehicle_alarm_available());
        if (ImGui::Button(text(Text::AlarmOn))) game_features::set_vehicle_alarm(true);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::AlarmOff))) game_features::set_vehicle_alarm(false);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::vehicle_seatbelt_available());
        if (ImGui::Button(text(Text::SeatbeltOn))) game_features::set_vehicle_seatbelt(true);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::SeatbeltOff))) game_features::set_vehicle_seatbelt(false);
        ImGui::EndDisabled();
        section(text(Text::VehicleLightingDoorsSection));
        if (ImGui::BeginCombo(text(Text::VehicleLights), text(vehicle_light_mode_keys_[vehicle_light_mode_]))) {
            for (int mode = 0; mode < static_cast<int>(std::size(vehicle_light_mode_keys_)); ++mode) {
                if (ImGui::Selectable(text(vehicle_light_mode_keys_[mode]), vehicle_light_mode_ == mode))
                    vehicle_light_mode_ = mode;
            }
            ImGui::EndCombo();
        }
        ImGui::BeginDisabled(!game_features::vehicle_lights_available());
        if (ImGui::Button(text(Text::ApplyVehicleLights)))
            game_features::set_vehicle_lights(vehicle_light_mode_);
        ImGui::EndDisabled();
        if (ImGui::BeginCombo(text(Text::VehicleDoorLock), text(vehicle_door_lock_keys_[vehicle_door_lock_]))) {
            for (int status = 0; status < static_cast<int>(std::size(vehicle_door_lock_keys_)); ++status) {
                if (ImGui::Selectable(text(vehicle_door_lock_keys_[status]), vehicle_door_lock_ == status))
                    vehicle_door_lock_ = status;
            }
            ImGui::EndCombo();
        }
        ImGui::BeginDisabled(!game_features::set_vehicle_door_lock_available());
        if (ImGui::Button(text(Text::ApplyVehicleDoorLock)))
            game_features::set_vehicle_door_lock(vehicle_door_lock_);
        ImGui::EndDisabled();
        section(text(Text::VehicleDrivingSection));
        ImGui::BeginDisabled(!game_features::set_vehicle_fullbeam_available());
        if (ImGui::Checkbox(text(Text::VehicleFullbeam), &vehicle_fullbeam_))
            game_features::set_vehicle_fullbeam(vehicle_fullbeam_);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::vehicle_doors_available());
        if (ImGui::Button(text(Text::OpenVehicleDoors))) game_features::open_vehicle_doors();
        ImGui::SameLine();
        if (ImGui::Button(text(Text::CloseVehicleDoors))) game_features::close_vehicle_doors();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::break_vehicle_doors_available());
        if (ImGui::Button(text(Text::BreakVehicleDoors))) game_features::break_current_vehicle_doors();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::vehicle_hazards_available());
        if (ImGui::Button(text(Text::HazardsOn))) game_features::set_vehicle_hazards(true);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::HazardsOff))) game_features::set_vehicle_hazards(false);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::vehicle_interior_light_available());
        if (ImGui::Button(text(Text::InteriorLightOn))) game_features::set_vehicle_interior_light(true);
        ImGui::SameLine();
        if (ImGui::Button(text(Text::InteriorLightOff))) game_features::set_vehicle_interior_light(false);
        ImGui::EndDisabled();
        option_checkbox(Option::VehicleNoGravity);
        option_checkbox(Option::VehicleInvisible);
        option_checkbox(Option::Nitro);
        ImGui::TextWrapped("%s", text(Text::NitroHelp));
        section(text(Text::VehicleProtectionSection));
        option_checkbox(Option::BulletproofTyres);
        option_checkbox(Option::VehicleInvincible);
    }

    void draw_weapons_tab() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        draw_weapon_acquisition();
        section(text(Text::WeaponAmmoSection));
        const auto ammo_type_count = game_features::ammo_type_count();
        const auto ammo_type_label = game_features::ammo_type_name(ammo_type_index_);
        if (ImGui::BeginCombo(text(Text::AmmoType), ammo_type_label.empty() ? "" : ammo_type_label.data())) {
            for (std::size_t index = 0; index < ammo_type_count; ++index) {
                const auto label = game_features::ammo_type_name(index);
                if (ImGui::Selectable(label.data(), ammo_type_index_ == index)) ammo_type_index_ = index;
            }
            ImGui::EndCombo();
        }
        ImGui::SliderInt(text(Text::AmmoTypeAmount), &ammo_type_amount_, 0, 9999);
        ImGui::BeginDisabled(!game_features::set_ammo_by_type_available());
        if (ImGui::Button(text(Text::SetAmmoByType)))
            game_features::set_ammo_by_type(ammo_type_index_, ammo_type_amount_);
        ImGui::EndDisabled();
        const auto collection_count = game_features::weapon_collection_count();
        const auto collection_label = game_features::weapon_collection_name(weapon_collection_index_);
        if (ImGui::BeginCombo(text(Text::WeaponCollection), collection_label.empty() ? "" : collection_label.data())) {
            for (std::size_t index = 0; index < collection_count; ++index) {
                const auto label = game_features::weapon_collection_name(index);
                if (ImGui::Selectable(label.data(), weapon_collection_index_ == index))
                    weapon_collection_index_ = index;
            }
            ImGui::EndCombo();
        }
        ImGui::BeginDisabled(!game_features::give_weapon_collection_available());
        if (ImGui::Button(text(Text::GiveWeaponCollection)))
            game_features::give_weapon_collection(weapon_collection_index_);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::weapon_collection_scan_available() ||
            game_features::weapon_collection_scan_pending());
        if (ImGui::Button(text(Text::GiveLargestWeaponCollection))) game_features::give_largest_weapon_collection();
        ImGui::EndDisabled();
        if (game_features::weapon_collection_scan_pending())
            ImGui::TextWrapped("%s", text(Text::WeaponCollectionScanning));
        section(text(Text::WeaponActionsSection));
        ImGui::BeginDisabled(!game_features::ammo_refill_available());
        if (ImGui::Button(text(Text::RefillCurrentWeapon))) game_features::refill_current_weapon();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::fill_best_weapon_clip_available());
        if (ImGui::Button(text(Text::FillBestWeaponClip))) game_features::fill_best_weapon_clip();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::weapon_drop_available());
        if (ImGui::Button(text(Text::DropCurrentWeapon))) game_features::drop_current_weapon();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::remove_all_ammo_available());
        if (ImGui::Button(text(Text::RemoveAllAmmo))) game_features::remove_all_ammo();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!game_features::hide_carried_weapons_available());
        if (ImGui::Button(text(Text::HideCarriedWeapons))) game_features::hide_carried_weapons();
        ImGui::EndDisabled();
        section(text(Text::WeaponModifiersSection));
        for (const auto option : {Option::InfiniteAmmoAllWeapons, Option::KeepWeaponsOnDeath,
                Option::AutoRefillAmmo, Option::InfiniteAmmoClip, Option::InfiniteAmmo})
            option_checkbox(option);
        option_checkbox(Option::ExplosiveAmmo);
        ImGui::SetNextItemWidth(220.0f * dpi_scale_);
        if (ImGui::SliderInt(text(Text::ExplosiveAmmoType), &explosive_ammo_type_, 0, 80, "%d",
                ImGuiSliderFlags_AlwaysClamp))
            game_features::set_explosive_ammo_type(explosive_ammo_type_);
        if (ImGui::IsItemDeactivatedAfterEdit())
            save_preference(L"ExplosiveAmmoType", static_cast<DWORD>(explosive_ammo_type_));
        ImGui::SetNextItemWidth(220.0f * dpi_scale_);
        if (ImGui::SliderFloat(text(Text::ExplosiveAmmoSize), &explosive_ammo_size_, 0.1f, 10.0f, "%.1fx",
                ImGuiSliderFlags_AlwaysClamp))
            game_features::set_explosive_ammo_size(explosive_ammo_size_);
        if (ImGui::IsItemDeactivatedAfterEdit())
            save_preference(L"ExplosiveAmmoSize", static_cast<DWORD>(std::lround(explosive_ammo_size_ * 10.0f)));
        ImGui::TextWrapped("%s", text(Text::ExplosiveAmmoHelp));
    }

    void draw_favorites_tab() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        ImGui::Spacing();
        draw_favorite_vehicles();
        ImGui::Spacing();
        if (ImGui::Checkbox(text(Text::FavoritesAutostart), &favorites_autostart_)) {
            save_preference(L"FavoritesAutostart", favorites_autostart_ ? 1u : 0u);
            // The setting applies to the next start; unticking it also cancels a start in progress.
            if (!favorites_autostart_) autostart_pending_.clear();
        }
        ImGui::TextWrapped("%s", text(Text::FavoritesAutostartHelp));
        section(text(Text::FavoritesSection));
        // Copy: clicking a star edits favorites_ while it is drawn.
        const auto favorites = favorites_;
        for (const auto option : favorites) {
            option_checkbox(option);
            if (autostart_pending(option)) {
                ImGui::SameLine();
                ImGui::TextDisabled("%s", text(Text::FavoritesAutostartWaiting));
            }
        }
        ImGui::Spacing();
        ImGui::TextDisabled("%s", text(Text::FavoritesHelp));
    }

    void draw_session_tab() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        ImGui::Spacing();
        ImGui::Text("Runner PID  %lu", GetCurrentProcessId());
        const auto path = gta6master_log::file_path();
        if (!path.empty()) {
            ImGui::Spacing();
            ImGui::TextUnformatted(text(Text::LogFile));
            const auto log_path = utf8(path);
            ImGui::TextWrapped("%s", log_path.c_str());
        }
    }

    void draw_logs_tab() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        const auto lines = gta6master_log::recent();
        ImGui::BeginChild("Log output", ImVec2(0, 0), ImGuiChildFlags_Borders);
        for (const auto& line : lines) {
            ImGui::TextWrapped("%s", line.c_str());
        }
        if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 8.0f) {
            ImGui::SetScrollHereY(1.0f);
        }
        ImGui::EndChild();
    }

    void draw_scripts_tab() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        lua_scripts::draw_manager_tab(language_);
    }

    void draw_settings_tab() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        const auto option_index = [](UINT key) {
            const auto found = std::find(std::begin(menu_hotkey_options), std::end(menu_hotkey_options), key);
            return found == std::end(menu_hotkey_options) ? 0 :
                static_cast<int>(found - std::begin(menu_hotkey_options));
        };
        int primary_index = option_index(menu_hotkey_primary_);
        int secondary_index = option_index(menu_hotkey_secondary_);
        int waypoint_index = option_index(waypoint_hotkey_);
        bool hotkey_conflict = false;
        if (ImGui::Combo(text(Text::MenuHotkeyPrimary), &primary_index,
                menu_hotkey_names, static_cast<int>(std::size(menu_hotkey_names)))) {
            const auto selected = menu_hotkey_options[primary_index];
            if (selected != menu_hotkey_secondary_ && selected != waypoint_hotkey_) {
                menu_hotkey_primary_ = selected;
                save_preference(L"MenuHotkeyPrimary", selected);
            } else hotkey_conflict = true;
        }
        if (ImGui::Combo(text(Text::MenuHotkeySecondary), &secondary_index,
                menu_hotkey_names, static_cast<int>(std::size(menu_hotkey_names)))) {
            const auto selected = menu_hotkey_options[secondary_index];
            if (selected != menu_hotkey_primary_ && selected != waypoint_hotkey_) {
                menu_hotkey_secondary_ = selected;
                save_preference(L"MenuHotkeySecondary", selected);
            } else hotkey_conflict = true;
        }
        if (ImGui::Combo(text(Text::WaypointHotkey), &waypoint_index,
                menu_hotkey_names, static_cast<int>(std::size(menu_hotkey_names)))) {
            const auto selected = menu_hotkey_options[waypoint_index];
            if (selected != menu_hotkey_primary_ && selected != menu_hotkey_secondary_) {
                waypoint_hotkey_ = selected;
                save_preference(L"WaypointHotkey", selected);
            } else hotkey_conflict = true;
        }
        if (hotkey_conflict) ImGui::TextColored(ImVec4(0.95f, 0.55f, 0.30f, 1.0f),
            "%s", text(Text::HotkeyConflict));
        ImGui::TextWrapped("%s", text(Text::HotkeyHelp));
        if (ImGui::Checkbox(text(Text::ControllerShortcut), &controller_shortcut_)) {
            save_preference(L"ControllerShortcut", controller_shortcut_ ? 1u : 0u);
            set_gamepad_navigation(controller_shortcut_);
        }
        draw_controller_buttons();
        ImGui::TextWrapped("%s", text(Text::ControllerShortcutHelp));
        if (ImGui::SliderInt(text(Text::MenuOpacity), &menu_opacity_, kMinOpacity, 100, "%d%%",
                ImGuiSliderFlags_AlwaysClamp)) apply_opacity();
        if (ImGui::IsItemDeactivatedAfterEdit())
            save_preference(L"MenuOpacity", static_cast<DWORD>(menu_opacity_));
        draw_option_hotkeys();
    }

    // Settings tab: pick an option and give it a key, and the list of option hotkeys.
    void draw_option_hotkeys() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        section(text(Text::OptionHotkeysSection));
        ImGui::TextWrapped("%s", text(Text::OptionHotkeysHelp));
        hotkey_settings_option_ = std::clamp(hotkey_settings_option_, 0, hotkey_target_count - 1);
        const auto selected = hotkey_target_at(hotkey_settings_option_);
        ImGui::SetNextItemWidth(320.0f * dpi_scale_);
        if (ImGui::BeginCombo(text(Text::OptionHotkeyOption),
                visible_label(text(hotkey_target_label(selected))).c_str())) {
            for (int i = 0; i < hotkey_target_count; ++i) {
                ImGui::PushID(i);
                const auto label = visible_label(text(hotkey_target_label(hotkey_target_at(i))));
                if (ImGui::Selectable(label.c_str(), i == hotkey_settings_option_)) hotkey_settings_option_ = i;
                if (i == hotkey_settings_option_) ImGui::SetItemDefaultFocus();
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        if (ImGui::Button(text(Text::OptionHotkeySet))) begin_hotkey_capture(selected);
        if (option_hotkeys_.empty()) {
            ImGui::TextDisabled("%s", text(Text::OptionHotkeyNone));
            return;
        }
        // Copy: Remove edits the list while it is drawn.
        const auto hotkeys = option_hotkeys_;
        if (!ImGui::BeginTable("option_hotkeys", 3, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg))
            return;
        for (const auto& hotkey : hotkeys) {
            ImGui::PushID(hotkey_target_id(hotkey.target));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(hotkey_name(hotkey.key, hotkey.modifiers).c_str());
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(visible_label(text(hotkey_target_label(hotkey.target))).c_str());
            ImGui::TableNextColumn();
            if (ImGui::SmallButton(text(Text::OptionHotkeyRemove))) remove_option_hotkey(hotkey.target);
            ImGui::PopID();
        }
        ImGui::EndTable();
    }

    // Call right after an InputText: the footer's hints treat a focused text field apart from
    // sliders (both are Inputable items).
    void note_text_field() {
        if (ImGui::IsItemFocused()) text_field_focused_ = true;
    }

    // Settings tab: what each controller button does, with the Xbox and PlayStation names. Plain
    // text only, so the D-pad passes over the table.
    void draw_controller_buttons() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        const std::string dpad_left = text(Text::ControllerDpadLeft);
        const std::string sideways = text(Text::ControllerDpadOrStickSideways);
        const auto ps = [&](const char* symbol, Text name) { return std::string(symbol) + " " + text(name); };
        struct Row {
            Text action;
            std::string xbox;
            std::string playstation;
        };
        const Row table[]{
            {Text::ControllerOpenMenu, "RT + " + dpad_left, "R2 + " + dpad_left},
            {Text::ControllerMove, text(Text::ControllerDpadOrStick), text(Text::ControllerDpadOrStick)},
            {Text::ControllerSelect, "A", ps("\xC3\x97", Text::ControllerCross)},            // ×
            {Text::ControllerBack, "B", ps("\xE2\x97\x8B", Text::ControllerCircle)},        // ○
            {Text::ControllerSwitchTabs, "LB / RB", "L1 / R1"},
            {Text::ControllerFavorite, "Y", ps("\xE2\x96\xB3", Text::ControllerTriangle)},  // △
            {Text::ControllerVehicleColors, "X", ps("\xE2\x96\xA1", Text::ControllerSquare)},  // □
            {Text::ControllerAdjust, sideways, sideways},
        };
        constexpr ImGuiTableFlags flags = ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingFixedFit |
            ImGuiTableFlags_PadOuterX | ImGuiTableFlags_NoSavedSettings;
        if (!ImGui::BeginTable("##controller_buttons", 3, flags)) return;
        ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
        for (const char* header : {text(Text::ControllerAction), "Xbox", "PlayStation"}) {
            ImGui::TableNextColumn();
            ImGui::TextDisabled("%s", header);
        }
        for (const auto& row : table) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(text(row.action));
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(row.xbox.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(row.playstation.c_str());
        }
        ImGui::EndTable();
    }

    // Footer: the status message, and while the controller drives the menu, small dimmed button
    // hints on the right (Xbox and PlayStation names). The hints are painted, not laid out as
    // items, so the footer keeps its size and the D-pad never lands on them. They hide again on
    // mouse or keyboard input, and when the window is too narrow for them.
    void draw_status_line() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        const auto& io = ImGui::GetIO();
        bool keyboard = false;
        for (int key = ImGuiKey_NamedKey_BEGIN; key < ImGuiKey_GamepadStart && !keyboard; ++key)
            keyboard = ImGui::IsKeyPressed(static_cast<ImGuiKey>(key), false);
        if (keyboard || io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f || ImGui::IsAnyMouseDown() ||
            io.MouseWheel != 0.0f)
            pad_hints_ = false;

        std::vector<Hint> hints;
        if (pad_hints_ && controller_shortcut_ && controller_.connected()) {
            if (menu_search::focused_item_inputable() && !text_field_focused_)
                hints.push_back({{"\xE2\x86\x90 \xE2\x86\x92"}, text(Text::PadHintAdjust)});  // ← →
            if (pad_favorite_focused) hints.push_back({{"Y \xE2\x96\xB3"}, text(Text::PadHintFavorite)});  // △
            if (pad_menu_hint) hints.push_back({{"X \xE2\x96\xA1"}, visible_label(text(*pad_menu_hint))});  // □
            hints.push_back({{"A \xC3\x97"}, text(Text::ControllerSelect)});                       // ×
            hints.push_back({{"B \xE2\x97\x8B"}, text(Text::PadHintBack)});                       // ○
            hints.push_back({{"LB/L1", "RB/R1"}, text(Text::PadHintTabs)});
        }

        // Too narrow: the status comes first, and the general hints go before the item's own.
        const float font_size = std::round(13.0f * dpi_scale_);
        const float available = ImGui::GetContentRegionAvail().x;
        float width = hints_width(hints, font_size);
        while (!hints.empty() && width > available * 0.7f) {
            hints.pop_back();
            width = hints_width(hints, font_size);
        }

        const ImVec2 line = ImGui::GetCursorScreenPos();
        const float line_height = ImGui::GetTextLineHeight();
        if (hints.empty()) {
            ImGui::TextWrapped("%s", text(game_features::status()));
            return;
        }
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + available - width - kHintGap * dpi_scale_);
        ImGui::TextUnformatted(text(game_features::status()));
        ImGui::PopTextWrapPos();

        paint_hints(hints, line.x + available - width, line.y + line_height * 0.5f, font_size,
            ImGui::GetColorU32(ImGuiCol_Text, 0.75f), ImGui::GetColorU32(ImGuiCol_TextDisabled));
    }

    // Selects the previous (-1) or next (1) tab of the current tab bar, wrapping around, and
    // puts the gamepad cursor on it so the D-pad continues from there. Lua script tabs count
    // too, so this walks the tabs submitted this frame (in submission order) instead of MenuTab.
    void step_tab(int step) {
        pad_tab_step_ = 0;
        if (step == 0) return;
        auto* tab_bar = ImGui::GetCurrentTabBar();
        if (!tab_bar) return;
        const int frame = ImGui::GetFrameCount();
        std::vector<ImGuiTabItem*> tabs;
        for (auto& tab : tab_bar->Tabs) {
            if (tab.LastFrameVisible == frame) tabs.push_back(&tab);
        }
        if (tabs.size() < 2) return;
        std::sort(tabs.begin(), tabs.end(),
            [](const ImGuiTabItem* a, const ImGuiTabItem* b) { return a->BeginOrder < b->BeginOrder; });
        const auto current = std::find_if(tabs.begin(), tabs.end(),
            [tab_bar](const ImGuiTabItem* tab) { return tab->ID == tab_bar->SelectedTabId; });
        const int count = static_cast<int>(tabs.size());
        const int index = current == tabs.end() ? 0 : static_cast<int>(current - tabs.begin());
        auto* target = tabs[static_cast<std::size_t>(((index + step) % count + count) % count)];
        ImGui::TabBarQueueFocus(tab_bar, target);
        ImGui::SetFocusID(target->ID, ImGui::GetCurrentWindow());
        ImGui::SetNavCursorVisible(true);
    }

    void draw_tab_contents(MenuTab tab) {
        switch (tab) {
        case MenuTab::Favorites: draw_favorites_tab(); break;
        case MenuTab::Player: draw_player_tab(); break;
        case MenuTab::Attributes: draw_attributes_tab(); break;
        case MenuTab::Vehicle: draw_vehicle_tab(); break;
        case MenuTab::Weapons: draw_weapons_tab(); break;
        case MenuTab::Map: draw_map(); break;
        case MenuTab::World: draw_world(); break;
        case MenuTab::Shop: draw_shop_tab(); break;
        case MenuTab::Session: draw_session_tab(); break;
        case MenuTab::Logs: draw_logs_tab(); break;
        case MenuTab::Scripts: draw_scripts_tab(); break;
        case MenuTab::Settings: draw_settings_tab(); break;
        case MenuTab::Count: break;
        }
    }

    // Draws the searchable tabs once, off screen, and records their labelled widgets. Runs when
    // the search box is focused, so the index follows the language and the current game state.
    void rebuild_search_index() {
        search_index_dirty_ = false;
        std::unordered_map<std::string, Text> keys;
        for (std::size_t i = 0; i < static_cast<std::size_t>(Text::Count); ++i) {
            const auto key = static_cast<Text>(i);
            keys.emplace(std::string(menu_search::visible_label(i18n::utf8(language_, key))), key);
        }
        const auto& io = ImGui::GetIO();
        ImGui::SetNextWindowPos(ImVec2(-4.0f * io.DisplaySize.x - 1000.0f, 0.0f));
        ImGui::SetNextWindowSize(io.DisplaySize);
        constexpr auto index_flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
            ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
            ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoBackground;
        ImGui::Begin("##search_index", nullptr, index_flags);
        menu_search::begin_capture();
        search_indexing_ = true;
        for (const auto tab : searchable_tabs) {
            if (tab == MenuTab::Favorites && !favorites_tab_visible()) continue;
            ImGui::PushID(static_cast<int>(tab));
            menu_search::set_scope(static_cast<int>(tab));
            draw_tab_contents(tab);
            ImGui::PopID();
        }
        search_indexing_ = false;
        auto items = menu_search::end_capture();
        ImGui::End();

        search_index_.clear();
        search_index_.reserve(items.size());
        for (auto& item : items) {
            SearchEntry entry{static_cast<MenuTab>(item.tab), std::move(item.label), std::move(item.section)};
            // Match the label as shown, as typed (Arabic is drawn shaped and reordered) and in English.
            entry.haystack = menu_search::normalize(entry.label);
            if (const auto found = keys.find(entry.label); found != keys.end()) {
                entry.option = option_from_label(found->second);
                const auto logical = utf8(i18n::wide(language_, found->second));
                entry.haystack += '\n';
                entry.haystack += menu_search::normalize(menu_search::visible_label(logical));
                if (language_ != i18n::Language::English) {
                    entry.haystack += '\n';
                    entry.haystack += menu_search::normalize(
                        menu_search::visible_label(i18n::utf8(i18n::Language::English, found->second)));
                }
            }
            search_index_.push_back(std::move(entry));
        }
        if (search_index_.size() != search_index_logged_) {
            search_index_logged_ = search_index_.size();
            gta6master_log::write("Menu search indexed " + std::to_string(search_index_.size()) + " controls.");
        }
    }

    static int search_box_callback(ImGuiInputTextCallbackData* data) {
        auto* menu = static_cast<Menu*>(data->UserData);
        if (data->EventFlag == ImGuiInputTextFlags_CallbackHistory) {
            // With an empty box the rows are recent searches, and none is picked until an arrow key.
            const int first = data->BufTextLen == 0 ? -1 : 0;
            const int last = std::max(first, menu->search_row_count_ - 1);
            const int step = data->EventKey == ImGuiKey_UpArrow ? -1 : 1;
            menu->search_cursor_ = std::clamp(menu->search_cursor_ + step, first, last);
            menu->search_cursor_moved_ = true;
        }
        return 0;
    }

    void draw_search_box(float width) {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        if (search_focus_request_) {
            search_focus_request_ = false;
            ImGui::SetKeyboardFocusHere();
        }
        ImGui::SetNextItemWidth(width);
        search_enter_ = menu_search::search_input("##global_search", text(Text::SearchHint), search_query_,
            sizeof(search_query_), std::exchange(search_clear_request_, false),
            ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackHistory,
            &Menu::search_box_callback, this);
        search_box_active_ = ImGui::IsItemActive();
        note_text_field();
        if (search_query_[0] && menu_search::take_pad_right()) focus_cancel_request_ = true;
        if (ImGui::IsItemActivated()) search_index_dirty_ = true;
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip) && !search_box_active_)
            ImGui::SetTooltip("%s", text(Text::SearchTooltip));
        const ImVec2 min = ImGui::GetItemRectMin();
        const ImVec2 max = ImGui::GetItemRectMax();
        search_box_rect = {static_cast<LONG>(min.x), static_cast<LONG>(min.y),
            static_cast<LONG>(max.x) + 1, static_cast<LONG>(max.y) + 1};
        if (search_last_query_ != search_query_) {
            search_last_query_ = search_query_;
            search_cursor_ = search_query_[0] ? 0 : -1;
        }
    }

    void remember_search() {
        menu_search::remember(recent_searches_, search_query_, recent_search_limit);
        save_recent_searches();
    }

    // Esc or B from run(), or the Cancel button: back from the search to the tabs. False when there
    // is no search to leave, so a second Esc or B closes the menu.
    bool leave_search() {
        if (search_query_[0] == '\0' && !search_box_active_) return false;
        search_query_[0] = '\0';
        search_clear_request_ = true;
        search_view_hold_ = false;
        // What the controller was on goes away with the results.
        focus_tab_request_ = pad_hints_;
        return true;
    }

    // Next to the search box while the search view replaces the tabs.
    void draw_search_cancel(const std::string& label) {
        ImGui::SameLine();
        if (ImGui::Button(label.c_str())) leave_search();
        if (focus_cancel_request_) menu_search::focus_last_item();
        const ImVec2 min = ImGui::GetItemRectMin();
        const ImVec2 max = ImGui::GetItemRectMax();
        search_cancel_rect = {static_cast<LONG>(min.x), static_cast<LONG>(min.y),
            static_cast<LONG>(max.x) + 1, static_cast<LONG>(max.y) + 1};
    }

    // Replaces the tab bar while the search box has text, or while it is focused with recent searches.
    bool search_view_visible() const {
        if (search_query_[0] != '\0' || search_view_hold_) return true;
        return search_box_active_ && !recent_searches_.empty();
    }

    void draw_search_view() {
        const auto terms = menu_search::terms(search_query_);
        if (terms.empty()) draw_recent_searches();
        else draw_search_results(terms);
        search_cursor_moved_ = false;
        search_enter_ = false;
    }

    void draw_recent_searches() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        search_row_count_ = static_cast<int>(recent_searches_.size());
        search_cursor_ = std::clamp(search_cursor_, -1, search_row_count_ - 1);
        const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("%s", text(Text::RecentSearches));
        const char* clear = text(Text::ClearRecentSearches);
        const float clear_width = ImGui::CalcTextSize(clear, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2.0f;
        ImGui::SameLine();
        ImGui::SameLine(std::max(ImGui::GetCursorPosX(), right - clear_width));
        if (ImGui::SmallButton(clear)) {
            recent_searches_.clear();
            save_recent_searches();
            search_cursor_ = -1;
            search_focus_request_ = true;
            gta6master_log::write("Menu search: recent searches cleared.");
            return;
        }
        ImGui::Separator();
        for (int i = 0; i < search_row_count_; ++i) {
            ImGui::PushID(i);
            const bool current = i == search_cursor_;
            if (ImGui::Selectable(recent_searches_[static_cast<std::size_t>(i)].c_str(), current) ||
                (current && search_enter_)) {
                const auto& entry = recent_searches_[static_cast<std::size_t>(i)];
                const auto length = std::min(entry.size(), sizeof(search_query_) - 1);
                entry.copy(search_query_, length);
                search_query_[length] = '\0';
                search_focus_request_ = true;
            }
            if (current && search_cursor_moved_ && !ImGui::IsItemVisible()) ImGui::SetScrollHereY(0.5f);
            ImGui::PopID();
        }
    }

    void draw_search_results(const std::vector<std::string>& terms) {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        if (search_index_.empty()) search_index_dirty_ = true;
        std::vector<const SearchEntry*> results;
        for (const auto& entry : search_index_)
            if (menu_search::matches(entry.haystack, terms)) results.push_back(&entry);
        // Labels that start with the first word come first; otherwise menu order.
        std::stable_partition(results.begin(), results.end(),
            [&terms](const SearchEntry* entry) { return entry->haystack.starts_with(terms.front()); });
        search_row_count_ = static_cast<int>(results.size());
        search_cursor_ = std::clamp(search_cursor_, 0, std::max(0, search_row_count_ - 1));
        if (results.empty()) {
            ImGui::Spacing();
            ImGui::TextDisabled("%s", search_index_.empty() ? "..." : text(Text::SearchNoMatches));
            return;
        }
        const auto& style = ImGui::GetStyle();
        for (int i = 0; i < search_row_count_; ++i) {
            const auto& entry = *results[static_cast<std::size_t>(i)];
            const bool current = i == search_cursor_;
            ImGui::PushID(i);
            const ImVec2 row_min = ImGui::GetCursorScreenPos();
            const float row_right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
            float label_end{};
            if (entry.option) {
                const auto& spec = option_spec(*entry.option);
                // enabled() changes once the game thread applies the request, so log the request.
                const bool was_enabled = spec.enabled();
                bool toggled = option_checkbox(*entry.option);
                if (current && search_enter_ && spec.available()) {
                    spec.set(!spec.enabled());
                    toggled = true;
                    search_focus_request_ = true;
                }
                label_end = ImGui::GetItemRectMax().x;
                if (current) {
                    ImGui::GetWindowDrawList()->AddRectFilled(row_min,
                        ImVec2(row_min.x + ImGui::GetContentRegionAvail().x, ImGui::GetItemRectMax().y),
                        ImGui::GetColorU32(ImGuiCol_Header, 0.6f), style.FrameRounding);
                }
                if (toggled) {
                    remember_search();
                    gta6master_log::write(std::string("Menu search: switched ") + spec.id +
                        (was_enabled ? " off." : " on."));
                }
            } else {
                if (ImGui::Selectable(entry.label.c_str(), current) || (current && search_enter_))
                    jump_to_search_result(entry);
                label_end = row_min.x + ImGui::CalcTextSize(entry.label.c_str()).x;
            }
            if (current && search_cursor_moved_ && !ImGui::IsItemVisible()) ImGui::SetScrollHereY(0.5f);
            // Where the control lives, dimmed and right-aligned: "Tab / Section".
            std::string crumb(menu_search::visible_label(text(menu_tab_labels[static_cast<int>(entry.tab)])));
            if (!entry.section.empty()) crumb += "  /  " + entry.section;
            const float crumb_width = ImGui::CalcTextSize(crumb.c_str()).x;
            const float window_x = ImGui::GetWindowPos().x - ImGui::GetScrollX();
            ImGui::SameLine(std::max(row_right - crumb_width, label_end - window_x + style.ItemSpacing.x * 2.0f));
            ImGui::TextDisabled("%s", crumb.c_str());
            ImGui::PopID();
        }
    }

    void jump_to_search_result(const SearchEntry& entry) {
        remember_search();
        menu_search::request_jump(static_cast<int>(entry.tab), entry.label);
        select_tab_ = entry.tab;
        search_query_[0] = '\0';
        search_clear_request_ = true;
        gta6master_log::write("Menu search: opened \"" + entry.label + "\".");
    }

    HRESULT draw() {
        const auto text = [this](Text key) { return i18n::utf8(language_, key); };
        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        // The pad drives the menu only while it has focus: the game gets the pad otherwise.
        controller_.feed_imgui(ImGui::GetIO(), controller_shortcut_ && GetForegroundWindow() == window_);
        ImGui::NewFrame();
        pad_navigation::glide();
        // X belongs to pad_menu_pressed: without an owner, ImGui would also move the focus to the
        // title bar on a tap.
        ImGui::SetKeyOwner(ImGuiKey_GamepadFaceLeft, ImHashStr("##pad_menu_button"));
        pad_favorite_focused = false;
        pad_menu_hint.reset();
        text_field_focused_ = false;
        if (overlay_active_) {
            ImGui::SetNextWindowPos(ImVec2(0, 0));
            ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
            constexpr auto overlay_flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoInputs;
            ImGui::Begin("gta6master-speedometer", nullptr, overlay_flags);
            if (overlay_layout_.toast) {
                ImGui::TextColored(toast_ok_ ? ImVec4(0.43f, 0.85f, 0.87f, 1.0f) : ImVec4(0.95f, 0.55f, 0.30f, 1.0f),
                    "%s", toast_text_.c_str());
            }
            if (!overlay_layout_.speedometer) {
            } else if (const auto speed_kmh = trainer_features::current_vehicle_speed_kmh()) {
                const auto speed = speed_unit_ == 0 ? *speed_kmh * (1.0f / 1.609344f) : *speed_kmh;
                ImGui::Text(text(speed_unit_ == 0 ? Text::VehicleSpeedMph : Text::VehicleSpeedKmh), speed);
            } else {
                ImGui::TextDisabled("%s", text(Text::SpeedometerNoVehicle));
            }
            if (const auto condition = overlay_layout_.speedometer ? trainer_features::current_vehicle_engine_condition() :
                    std::nullopt) {
                const auto percent = std::min(100, static_cast<int>(
                    condition->current * 100.0f / condition->maximum + 0.5f));
                ImGui::SameLine();
                ImGui::Text(text(Text::VehicleEnginePercent), percent);
            }
            if (overlay_layout_.noclip) draw_noclip_bar();
            ImGui::End();
            ImGui::Render();
            constexpr float overlay_background[] = {0.071f, 0.078f, 0.094f, 1.0f};
            device_context_->OMSetRenderTargets(1, target_.GetAddressOf(), nullptr);
            device_context_->ClearRenderTargetView(target_.Get(), overlay_background);
            ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
            return swap_chain_->Present(0, 0);
        }
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
        constexpr auto flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoSavedSettings;
        if (search_index_dirty_) rebuild_search_index();
        ImGui::Begin("gta6master", nullptr, flags);
        if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_F)) search_focus_request_ = true;
        const auto& style = ImGui::GetStyle();
        ImGui::AlignTextToFramePadding();
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.43f, 0.85f, 0.87f, 1.0f));
        ImGui::TextUnformatted(text(Text::AppTitle));
        ImGui::PopStyleColor();
        // Search box after the title; close button in the top-right corner with the hotkey hint
        // to its left. The hint gives way when the window is too narrow for both.
        const float close_size = ImGui::GetFrameHeight();
        const float close_x = ImGui::GetWindowWidth() - style.WindowPadding.x - close_size;
        ImGui::SameLine(0.0f, style.ItemSpacing.x * 3.0f);
        const float search_x = ImGui::GetCursorPosX();
        const float hint_x = close_x - style.ItemSpacing.x - ImGui::CalcTextSize(text(Text::MenuHotkeys)).x;
        float search_width = std::min(300.0f * dpi_scale_, hint_x - style.ItemSpacing.x * 3.0f - search_x);
        bool show_hint = search_width >= 160.0f * dpi_scale_;
        if (!show_hint) search_width = std::min(300.0f * dpi_scale_, close_x - style.ItemSpacing.x - search_x);
        // During a search, Cancel takes the hint's place.
        const std::string cancel = visible_label(text(Text::OptionHotkeyCancel)) + "###search_cancel";
        const float cancel_room = close_x - style.ItemSpacing.x * 2.0f - search_x -
            ImGui::CalcTextSize(cancel.c_str(), nullptr, true).x - style.FramePadding.x * 2.0f;
        const bool show_cancel = search_view_visible() && cancel_room >= 60.0f * dpi_scale_;
        if (show_cancel) {
            show_hint = false;
            search_width = std::min(search_width, cancel_room);
        }
        // A click on the search view takes the focus from the box, and with an empty box that would
        // hide the recent searches before the click reaches them. Hold the view from the first
        // frame of the click, using where the view was drawn last frame.
        if (search_view_shown_ && ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
            search_view_rect_.Contains(ImGui::GetIO().MousePos))
            search_view_hold_ = true;
        draw_search_box(std::max(60.0f * dpi_scale_, search_width));
        search_cancel_rect = {};
        if (show_cancel) draw_search_cancel(cancel);
        focus_cancel_request_ = false;
        if (show_hint) {
            ImGui::SameLine(hint_x);
            ImGui::TextDisabled("%s", text(Text::MenuHotkeys));
        }
        ImGui::SameLine(close_x);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.75f, 0.20f, 0.20f, 0.85f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.60f, 0.12f, 0.12f, 1.0f));
        if (ImGui::Button("X###CloseMenu", ImVec2(close_size, close_size))) close_requested_ = true;
        ImGui::PopStyleColor(3);
        {
            const ImVec2 min = ImGui::GetItemRectMin();
            const ImVec2 max = ImGui::GetItemRectMax();
            close_button_rect = {static_cast<LONG>(min.x), static_cast<LONG>(min.y),
                static_cast<LONG>(max.x) + 1, static_cast<LONG>(max.y) + 1};
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", text(Text::CloseMenu));
        ImGui::Separator();
        const float footer_height = 38.0f * dpi_scale_;
        const float page_height = std::max(140.0f,
            ImGui::GetContentRegionAvail().y - footer_height - ImGui::GetStyle().ItemSpacing.y);
        ImGui::BeginChild("MenuPages", ImVec2(0.0f, page_height), ImGuiChildFlags_Borders);
        search_view_shown_ = search_view_visible();
        if (search_view_shown_) {
            const ImVec2 pos = ImGui::GetWindowPos();
            const ImVec2 size = ImGui::GetWindowSize();
            search_view_rect_ = ImRect(pos.x, pos.y, pos.x + size.x, pos.y + size.y);
            menu_search::enter_page_at_top();
            draw_search_view();
        } else if (ImGui::BeginTabBar("Sections", ImGuiTabBarFlags_FittingPolicyScroll)) {
            for (int i = 0; i < static_cast<int>(MenuTab::Count); ++i) {
                const auto tab = static_cast<MenuTab>(i);
                if (tab == MenuTab::Favorites && !favorites_tab_visible()) continue;
                const ImGuiTabItemFlags tab_flags = select_tab_ == tab ? ImGuiTabItemFlags_SetSelected : 0;
                if (ImGui::BeginTabItem(text(menu_tab_labels[i]), nullptr, tab_flags)) {
                    menu_search::set_scope(i);
                    draw_tab_contents(tab);
                    menu_search::set_scope(-1);
                    ImGui::EndTabItem();
                }
            }
            select_tab_ = MenuTab::Count;
            lua_scripts::draw_registered_tabs();
            step_tab(pad_tab_step_);
            if (std::exchange(focus_tab_request_, false)) menu_search::focus_selected_tab();
            menu_search::scroll_top_on_tab_change();
            ImGui::EndTabBar();
        }
        ImGui::EndChild();
        ImGui::Separator();
        ImGui::BeginChild("MenuStatus", ImVec2(0.0f, footer_height), ImGuiChildFlags_Borders);
        draw_status_line();
        // Once the mouse lets go: a dragged colour changes every frame.
        if (favorite_paints_dirty_ && !ImGui::IsAnyItemActive()) save_favorite_paints();
        ImGui::EndChild();
        draw_hotkey_capture();
        ImGui::End();
        if (search_view_hold_ && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) search_view_hold_ = false;
        ImGui::Render();

        constexpr float background[] = {0.071f, 0.078f, 0.094f, 1.0f};
        device_context_->OMSetRenderTargets(1, target_.GetAddressOf(), nullptr);
        device_context_->ClearRenderTargetView(target_.Get(), background);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        return swap_chain_->Present(0, 0);
    }

    struct AutostartEntry {
        Option option;
        int attempts{};
        ULONGLONG next_try{};
    };

    HINSTANCE instance_;
    HWND window_{};
    std::vector<Option> favorites_;
    char search_query_[128]{};
    std::string search_last_query_;
    std::vector<std::string> recent_searches_;
    std::vector<SearchEntry> search_index_;
    std::size_t search_index_logged_{};
    bool search_index_dirty_{};
    bool search_box_active_{};
    bool search_focus_request_{};
    bool search_clear_request_{};
    bool focus_cancel_request_{};  // D-pad Right in the search box: on to the Cancel button.
    bool focus_tab_request_{};  // The controller left the search: its focus goes to the open tab.
    bool search_view_hold_{};  // A click on the search view is in progress.
    bool search_view_shown_{}; // The search view replaced the tabs in the last frame,
    ImRect search_view_rect_{}; // at this screen rectangle.
    bool search_enter_{};      // Enter was pressed in the box this frame.
    bool search_cursor_moved_{};
    int search_cursor_{-1};    // Row picked with Up/Down; -1 for none.
    int search_row_count_{};
    MenuTab select_tab_{MenuTab::Count}; // Tab to open on the next frame after a jump.
    int pad_tab_step_{};                 // Controller LB (-1) / RB (1) tap for this frame.
    bool favorites_autostart_{};
    std::vector<AutostartEntry> autostart_pending_;
    ULONGLONG autostart_ready_since_{};
    ULONGLONG next_autostart_{};
    bool overlay_enabled_{};
    bool overlay_active_{};
    int wanted_level_{};
    int max_wanted_level_{5};
    int player_accuracy_{100};
    std::int64_t cash_amount_{999999};
    std::int64_t bank_amount_{1000000};
    ULONGLONG next_health_refresh_{};
    ULONGLONG next_world_refresh_{};
    ULONGLONG next_location_load_{};
    std::vector<saved_locations::Location> locations_;
    std::string selected_location_;
    char location_name_[128]{};
    bool location_file_error_{};
    int clock_hour_{12};
    int clock_minute_{};
    int clock_preset_{};
    static constexpr Text clock_preset_keys_[]{Text::ClockPresetDawn, Text::ClockPresetMorning,
        Text::ClockPresetNoon, Text::ClockPresetAfternoon, Text::ClockPresetDusk, Text::ClockPresetMidnight};
    float wind_direction_{};
    float clock_speed_{1.0f};
    float world_area_radius_{30.0f};
    float teleport_step_{5.0f};
    float coordinate_x_{};
    float coordinate_y_{};
    float coordinate_z_{50.0f};
    float target_heading_{};
    bool coordinate_copy_pending_{};
    ULONGLONG coordinate_copy_started_{};
    int gravity_level_{};
    static constexpr Text gravity_level_keys_[]{Text::GravityNormal, Text::GravityLow,
        Text::GravityVeryLow, Text::GravityNone};
    float camera_shake_amplitude_{};
    float timecycle_strength_{1.0f};
    int world_explosion_type_{};
    float super_jump_height_{5.0f};
    static constexpr const wchar_t* body_fat_preferences_[body_shape::character_count]{L"BodyFatLucia", L"BodyFatJason"};
    static constexpr const wchar_t* body_muscle_preferences_[body_shape::character_count]{L"BodyMuscleLucia", L"BodyMuscleJason"};
    float noclip_speed_{10.0f};
    int noclip_transparency_{60};
    float snow_falling_{80.0f};
    float snow_ground_{100.0f};
    int phone_shop_filter_{};  // 0 everything, otherwise property_catalog::Category + 1; the same for shop_filter_
    int phone_shop_page_{1};
    bool shop_auto_collect_{};
    int shop_filter_{};
    int shop_selected_{-1}, shop_owned_selected_{-1};  // indices into property_catalog::goods()
    int explosive_ammo_type_{};
    float explosive_ammo_size_{1.0f};
    std::vector<OptionHotkey> option_hotkeys_;
    std::vector<bool> option_hotkey_down_;  // Last loop's key state, one per option_hotkeys_ entry.
    std::optional<HotkeyTarget> hotkey_capture_;  // The option or action the "press a key" dialog is for.
    bool hotkey_capture_open_{};
    bool hotkey_capture_armed_{};           // Every key was up once since the dialog opened.
    bool hotkey_capture_reserved_{};
    int hotkey_settings_option_{};
    std::string toast_text_;                // The overlay's message after an option hotkey.
    bool toast_ok_{};
    ULONGLONG toast_until_{};
    OverlayLayout overlay_layout_{};        // What the overlay is sized for and draws.
    bool noclip_pad_{};                     // The controller was used last while flying.
    ULONGLONG noclip_key_time_{};           // When a key was last down while flying.
    // Hint sizes before DPI scaling.
    static constexpr float kHintPadX = 5.0f;
    static constexpr float kHintChipGap = 4.0f;
    static constexpr float kHintLabelGap = 5.0f;
    static constexpr float kHintGap = 14.0f;
    static constexpr float kNoclipBarHeight = 38.0f;
    float traffic_density_{1.0f};
    float pedestrian_density_{1.0f};
    float stamina_depletion_{1.0f};
    int progress_character_{};
    int attribute_ranks_[2][4]{{100, 100, 100, 100}, {100, 100, 100, 100}};
    int criminal_score_[2]{};
    bool criminal_score_edited_[2]{};
    int relationship_points_{50};
    bool relationship_edited_{};
    static constexpr int spawn_view_favorites = -3;
    static constexpr int spawn_view_recent = -2;
    static constexpr int spawn_view_all = -1; // 0 and up: vehicle_spawn categories.
    static constexpr std::size_t recent_vehicle_limit = 12;
    int spawn_view_{spawn_view_all};
    bool focus_spawn_category_{};  // Controller: Left in the vehicle list, applied on the next frame.
    std::uint64_t spawn_model_{}; // 0: nothing selected.
    std::vector<std::uint64_t> vehicle_favorites_;
    std::vector<std::uint64_t> recent_vehicles_;
    std::unordered_map<std::uint64_t, vehicle_paint::Scheme> favorite_paints_; // Favorites with their own colours.
    bool favorite_paints_dirty_{};
    float favorite_primary_[3]{}; // Being edited in the open colour popup.
    float favorite_secondary_[3]{};
    bool favorite_secondary_enabled_{};
    bool search_indexing_{};
    float paint_primary_[3]{0.78f, 0.08f, 0.08f};
    float paint_secondary_[3]{0.05f, 0.05f, 0.055f};
    bool paint_secondary_enabled_{};
    bool paint_spawned_{};
    char spawn_search_[128]{};
    char ped_model_name_[64]{};
    float spawn_distance_{6.0f};
    float vehicle_boost_speed_{40.0f};
    float vehicle_power_increase_{1.0f};
    float vehicle_max_speed_{80.0f};
    float vehicle_steer_bias_{};
    bool spawn_enter_vehicle_{true};  // Spawn options start on: the usual way to use a spawn.
    bool spawn_unlocked_{true};
    bool spawn_remove_tracker_{}; // RemoveTrackerSpawned, off by default.
    int speed_unit_{1};
    UINT menu_hotkey_primary_{VK_INSERT};
    bool close_requested_{}; // Set by the X button in draw(), handled by run().
    bool paused_by_menu_{};  // The menu sent Esc to pause the game when it opened.
    static constexpr ULONGLONG kPauseSettleMs = 1500;  // The game's pause follows Esc within this time.
    static constexpr ULONGLONG kResumeRetryMs = 2000;
    ULONGLONG pause_sent_{};
    ULONGLONG resume_sent_{};  // Waiting for the game to resume since then; 0 when not.
    int resume_retries_{};
    UINT menu_hotkey_secondary_{VK_HOME};
    UINT waypoint_hotkey_{VK_END};
    bool controller_shortcut_{true};
    int menu_opacity_{85};
    bool pad_hints_{};           // The controller was used last (not the mouse or keyboard).
    bool text_field_focused_{};  // This frame: the focused item is a text field.
    Controller controller_;
    const WeaponPreset* selected_weapon_{};
    int weapon_category_{-1};
    int weapon_ammo_amount_{30};
    std::size_t ammo_type_index_{};
    int ammo_type_amount_{250};
    std::size_t weapon_collection_index_{1};
    ImGuiTextFilter weapon_filter_;
    float stamina_recharge_{1.0f};
    float move_rate_{1.5f};
    float player_sweat_{};
    int player_max_health_{200};
    float health_recharge_multiplier_{1.0f};
    int player_opacity_{255};
    int player_vital_index_{};
    float player_vital_fraction_{1.0f};
    int vehicle_light_mode_{};
    int vehicle_door_lock_{};
    bool vehicle_fullbeam_{};
    static constexpr Text vehicle_light_mode_keys_[]{Text::VehicleLightsNormal, Text::VehicleLightsOff,
        Text::VehicleLightsOn, Text::VehicleLightsOnThree};
    static constexpr Text vehicle_door_lock_keys_[]{Text::VehicleDoorLockNone, Text::VehicleDoorLockUnlocked,
        Text::VehicleDoorLockLocked, Text::VehicleDoorLockPlayer, Text::VehicleDoorLockPlayerInside};
    std::uint32_t selected_weather_{};
    std::vector<std::uint32_t> weather_menu_, weather_menu_source_;
    bool class_registered_{};
    bool win32_ready_{};
    bool dx11_ready_{};
    bool chinese_font_available_{};
    bool japanese_font_available_{};
    bool arabic_font_available_{};
    i18n::Language language_{i18n::Language::English};
    int width_{};
    int height_{};
    int buffer_width_{};
    int buffer_height_{};
    float dpi_scale_{};
    ImGuiContext* context_{};
    ComPtr<IDXGISwapChain> swap_chain_;
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> device_context_;
    ComPtr<ID3D11RenderTargetView> target_;
};

DWORD run_session(HINSTANCE instance) {
    gta6master_log::initialize();
    gta6master_log::write("gta6master session started in runner PID " +
        std::to_string(GetCurrentProcessId()) + ".");
    const auto pid = GetCurrentProcessId();
    Handle map(OpenFileMappingW(FILE_MAP_WRITE, FALSE, ipc_name(pid, L".state").c_str()));
    Handle ready(OpenEventW(EVENT_MODIFY_STATE, FALSE, ipc_name(pid, L".ready").c_str()));
    Handle stop(OpenEventW(SYNCHRONIZE, FALSE, ipc_name(pid, L".stop").c_str()));
    if (!map || !ready || !stop) {
        gta6master_log::write("Startup failed: loader IPC objects could not be opened.");
        gta6master_log::shutdown();
        return 1;
    }
    SessionView session(map.value, FILE_MAP_WRITE);
    if (!session.data) {
        gta6master_log::write("Startup failed: loader IPC memory could not be mapped.");
        gta6master_log::shutdown();
        return 1;
    }

    const auto report = [&](Startup status) {
        InterlockedExchange(&session.data->startup, static_cast<LONG>(status));
        SetEvent(ready.value);
    };
    const auto game = reinterpret_cast<HWND>(session.data->game_window);
    DWORD owner{};
    GetWindowThreadProcessId(game, &owner);
    if (owner != pid) {
        gta6master_log::write("Startup failed: game window owner does not match the runner PID.");
        report(Startup::InvalidWindow);
        gta6master_log::shutdown();
        return 1;
    }
    Menu menu(instance);
    if (!menu.initialize(game)) {
        gta6master_log::write("Startup failed: menu renderer initialization failed.");
        report(Startup::GraphicsError);
        gta6master_log::shutdown();
        return 1;
    }
    gta6master_log::write("gta6master menu initialized.");
    gta6master_log::install_exception_reporter();
    lua_scripts::initialize();
    if (!host_input::install(menu.window()))
        gta6master_log::write("Host foreground filter unavailable; the runner may keep reading input while the menu is focused.");
    report(Startup::Ready);
    // The loader can auto-inject before the game image is ready, so keep retrying for a while.
    std::atomic<bool> runtime_stop{};
    std::thread runtime_thread([&runtime_stop] {
        for (int attempt = 1; !native_invoker::initialize(); ++attempt) {
            if (attempt >= 60) {
                gta6master_log::write("Native runtime initialization gave up after 60 attempts.");
                return;
            }
            for (int slice = 0; slice < 30; ++slice) {
                if (runtime_stop.load()) return;
                Sleep(100);
            }
        }
    });
    menu.run(game, stop.value);
    runtime_stop.store(true);
    const bool host_input_restored = host_input::uninstall();
    const bool pad_filter_restored = pad_filter::uninstall();
    lua_scripts::shutdown();
    player_progress::release_money_limit();
    if (runtime_thread.joinable()) runtime_thread.join();
    // Before the payments end: no purchase may start after that.
    const bool phone_removed = phone_shop::shutdown();
    if (!phone_removed) gta6master_log::write("The phone shop's hooks could not be removed.");
    if (!game_features::shutdown()) gta6master_log::write("Timed out restoring temporary trainer settings before unload.");
    property_shop::shutdown();
    gta6master_log::write("gta6master menu session is stopping.");
    const bool snow_removed = snow::shutdown();
    if (!snow_removed) gta6master_log::write("The snow hooks could not be removed.");
    const bool stopped = snow_removed && phone_removed && native_invoker::shutdown() && host_input_restored &&
        pad_filter_restored;
    if (!stopped) gta6master_log::write("Hook shutdown failed; the DLL remains pinned.");
    gta6master_log::set_game_image(0, 0);
    gta6master_log::remove_exception_reporter();
    gta6master_log::shutdown();
    return stopped ? 0 : 2;
}

DWORD WINAPI session_thread(void* instance) {
    const auto module = static_cast<HINSTANCE>(instance);
    const auto result = run_session(module);
    if (result == 2) {
        HMODULE pinned{};
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCWSTR>(&session_thread), &pinned);
    }
    FreeLibraryAndExitThread(module, result);
}

} // namespace

BOOL APIENTRY DllMain(HINSTANCE instance, DWORD reason, void*) {
    if (reason == DLL_PROCESS_ATTACH) {
        // Windows calls the worker after DLL_PROCESS_ATTACH returns. Keep all
        // window, graphics and session initialization outside the loader lock.
        const HANDLE thread = CreateThread(nullptr, 0, session_thread, instance, 0, nullptr);
        if (!thread) return FALSE;
        CloseHandle(thread);
    }
    return TRUE;
}
