#include "body_shape.hpp"

#include "fault_guard.hpp"
#include "game_features.hpp"
#include "logger.hpp"
#include "native_invoker.hpp"
#include "process_memory.hpp"

#include <Windows.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace body_shape {
namespace {

using body_controls::Holder;
using body_controls::Shape;
using native_invoker::Entity;
using native_invoker::invoke;
using native_invoker::Ped;

constexpr std::uint64_t kGetPlayerPed = 0x2DFE46C8D8A0DAA1;
constexpr std::uint64_t kDoesEntityExist = 0xD1F0E9882BD42914;
constexpr std::uint64_t kGetEntityModel = 0x6DEF2C9A2589560C;
constexpr std::uint64_t kGetPersistentCharacter = 0xCFF4391AEED220A9;     // (character hash): the game's record of them
constexpr std::uint64_t kGetPersistentCharacterPed = 0x9351E011CE38F58E;  // (record): their ped, none while away
constexpr std::uint64_t kGetSecondaryPlayerPed = 0xDA47D31E9BE29968;

// player_story000_00 and player_story000_01. Only these two bodies are ever shaped, never a model the player became
// with another mod.
constexpr std::uint64_t kModels[character_count]{0x6B13B6B43F959856, 0xFBF1DAE41545B75D};
constexpr const char* kNames[character_count]{"Lucia", "Jason"};
constexpr std::uint32_t kCharacterHashes[character_count]{0xD058819F, 0x072B3FF4};  // player_lucia, player_jason

// Scarlett 1.0.2.1. Nothing is called unless the first bytes of all three functions match.
constexpr std::uintptr_t kPedFromReference = 0x0526E340;  // ped* (const Ped*)
constexpr std::uintptr_t kEntityFromId = 0x04D9FA40;      // entity* (uint32 id)
constexpr std::uintptr_t kSetControl = 0x04F95310;        // body_controls::Setter
constexpr std::uintptr_t kEntityType = 0x0ABC3B18, kObjectType = 0x099A9FE8, kStoreType = 0x0A95DF30;
constexpr std::uintptr_t kPedEntityId = 0x9C;
struct CodeBytes {
    std::uintptr_t rva;
    std::size_t size;
    std::uint8_t bytes[16];
};
constexpr CodeBytes kCode[]{
    {kPedFromReference, 6, {0x56, 0x48, 0x83, 0xEC, 0x20, 0xE8}},
    {kEntityFromId, 16, {0x48, 0x83, 0xEC, 0x28, 0xE8, 0x17, 0x00, 0x00, 0x00, 0x48, 0x85, 0xC0, 0x74, 0x09, 0x48, 0x8B}},
    {kSetControl, 16, {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x58}},
};

std::atomic<bool> g_enabled{};
std::atomic<bool> g_faulted{};
std::atomic<int> g_code_state{};  // 0 not checked, 1 matches, -1 differs
std::atomic<int> g_fat[character_count]{}, g_muscle[character_count]{};

// Script thread only.
struct Character {
    Holder body;
    Ped ped{};
    Shape logged{};
    ULONGLONG log_at{};  // when to log how the current shape went; 0 once done
};
Character g_characters[character_count];
std::uint64_t g_unknown_model{};

bool code_matches() noexcept {
    if (const auto state = g_code_state.load(std::memory_order_acquire)) return state > 0;
    const auto base = native_invoker::game_image_base();
    if (!base) return false;
    for (const auto& code : kCode) {
        char now[16]{};
        if (process_memory::read(base + code.rva, {now, code.size}) || std::memcmp(now, code.bytes, code.size) != 0) {
            char message[96]{};
            std::snprintf(message, sizeof(message), "Body shape is off: the game code at RVA %08llX is not the expected one.",
                static_cast<unsigned long long>(code.rva));
            if (g_code_state.exchange(-1, std::memory_order_acq_rel) == 0) gta6trainer_log::write(message);
            return false;
        }
    }
    g_code_state.store(1, std::memory_order_release);
    return true;
}

bool exists(const Ped& ped) noexcept { return ped.IsValid() && invoke<bool>(kDoesEntityExist, ped); }
bool is_character(const Ped& ped, int index) noexcept {
    return exists(ped) && invoke<std::uint64_t>(kGetEntityModel, ped) == kModels[index];
}
// Which character the player's ped is, or -1.
int character_of(const Ped& ped) noexcept {
    const auto model = invoke<std::uint64_t>(kGetEntityModel, ped);
    for (int i = 0; i < character_count; ++i)
        if (model == kModels[i]) return i;
    if (model && model != g_unknown_model) {
        g_unknown_model = model;
        char message[96]{};
        std::snprintf(message, sizeof(message), "Body shape: model 0x%016llX is neither Lucia nor Jason; left as it is.",
            static_cast<unsigned long long>(model));
        gta6trainer_log::write(message);
    }
    return -1;
}
// The ped of the character who is not being played; none while they are not in the world.
Ped companion(int index) noexcept {
    if (native_invoker::find_handler(kGetPersistentCharacter) && native_invoker::find_handler(kGetPersistentCharacterPed)) {
        const auto record = invoke<Entity>(kGetPersistentCharacter, kCharacterHashes[index]);
        const auto ped = record.IsValid() ? invoke<Ped>(kGetPersistentCharacterPed, record) : Ped{};
        if (is_character(ped, index)) return ped;
    }
    if (native_invoker::find_handler(kGetSecondaryPlayerPed)) {
        const auto ped = invoke<Ped>(kGetSecondaryPlayerPed);
        if (is_character(ped, index)) return ped;
    }
    return {};
}

// Runs use(store, setter) on the ped's body controls. False when there are none yet or `use` says so.
template<typename Use>
bool with_store(const Ped& ped, Use use) noexcept {
    const auto base = native_invoker::game_image_base();
    bool done = false;
    if (!base) return false;
    std::uint32_t fault{};
    if (!fault_guard::guarded([&] {
            alignas(16) const Ped reference = ped;
            const auto object = reinterpret_cast<std::uintptr_t (*)(const Ped*)>(base + kPedFromReference)(&reference);
            const auto id = object ? *reinterpret_cast<const std::uint32_t*>(object + kPedEntityId) : 0;
            if (!id) return;
            const auto entity = reinterpret_cast<std::uintptr_t (*)(std::uint32_t)>(base + kEntityFromId)(id);
            const auto store = body_controls::store_of(entity, {*reinterpret_cast<const std::uint8_t*>(base + kEntityType),
                *reinterpret_cast<const std::uint8_t*>(base + kObjectType),
                *reinterpret_cast<const std::uint8_t*>(base + kStoreType)});
            done = store && use(store, reinterpret_cast<body_controls::Setter>(base + kSetControl));
        }, &fault)) {
        g_faulted.store(true, std::memory_order_release);
        g_enabled.store(false, std::memory_order_release);
        char message[128]{};
        std::snprintf(message, sizeof(message),
            "Body shape: a game call faulted (0x%08X); it is off until the trainer is reloaded.", fault);
        gta6trainer_log::write(message);
        game_features::report_status(i18n::Text::BodyShapeFailed);
        return false;
    }
    return done;
}

// The character's own body back. Tried again on the next frame when the ped is there but not ready.
void give_back(int index) noexcept {
    auto& character = g_characters[index];
    if (!is_character(character.ped, index)) {
        character.body.new_body();
        return;
    }
    if (with_store(character.ped, [&](auto store, auto set) { return character.body.restore(store, set); }))
        gta6trainer_log::write(std::string("Body shape: ") + kNames[index] + " has their own body back.");
}

void hold(int index, const Ped& ped, const Shape& shape, bool played) noexcept {
    auto& character = g_characters[index];
    const auto now = GetTickCount64();
    if (!(ped == character.ped)) {
        character.ped = ped;
        character.body.new_body();
        character.log_at = now + 2000;
    }
    if (!(shape == character.logged)) {
        character.logged = shape;
        character.log_at = now + 2000;
    }
    const bool ready = with_store(ped, [&](auto store, auto set) { return character.body.hold(store, shape, set, now); });
    if (!character.log_at || now < character.log_at || g_faulted.load(std::memory_order_acquire)) return;
    character.log_at = 0;
    char message[192]{};
    if (ready)
        std::snprintf(message, sizeof(message),
            "Body shape: %s (%s), fat %+d%%, muscle %+d%%: %d of %d body controls hold it, %d left to the game.",
            kNames[index], played ? "played" : "companion", shape.fat, shape.muscle, character.body.held(),
            character.body.known(), character.body.let_go());
    else
        std::snprintf(message, sizeof(message), "Body shape: %s has no body controls yet; still waiting.", kNames[index]);
    gta6trainer_log::write(message);
}

} // namespace

bool available() noexcept {
    return native_invoker::ready() && !g_faulted.load(std::memory_order_acquire) &&
        native_invoker::find_handler(kGetPlayerPed) && native_invoker::find_handler(kDoesEntityExist) &&
        native_invoker::find_handler(kGetEntityModel) && code_matches();
}

bool enabled() noexcept { return g_enabled.load(std::memory_order_acquire); }

bool set_enabled(bool enabled) noexcept {
    if (enabled && !available()) return false;
    if (g_enabled.exchange(enabled, std::memory_order_acq_rel) != enabled)
        gta6trainer_log::write(enabled ? "Body shape enabled." : "Body shape disabled.");
    return true;
}

Shape shape(int character) noexcept {
    if (character < 0 || character >= character_count) return {};
    return {g_fat[character].load(std::memory_order_acquire), g_muscle[character].load(std::memory_order_acquire)};
}

void set_shape(int character, Shape shape) noexcept {
    if (character < 0 || character >= character_count) return;
    using body_controls::percent_max, body_controls::percent_min;
    g_fat[character].store(std::clamp(shape.fat, percent_min, percent_max), std::memory_order_release);
    g_muscle[character].store(std::clamp(shape.muscle, percent_min, percent_max), std::memory_order_release);
}

void tick() noexcept {
    const bool on = g_enabled.load(std::memory_order_acquire);
    Shape wanted[character_count]{};
    bool work = false;
    for (int i = 0; i < character_count; ++i) {
        if (on) wanted[i] = shape(i);
        work = work || !wanted[i].own() || g_characters[i].body.holding();
    }
    if (!work || !available()) return;
    for (int i = 0; i < character_count; ++i)
        if (wanted[i].own() && g_characters[i].body.holding()) give_back(i);
    const auto ped = invoke<Ped>(kGetPlayerPed, std::int32_t{0});
    if (!exists(ped)) return;
    const int played = character_of(ped);
    for (int i = 0; i < character_count; ++i) {
        if (wanted[i].own()) continue;
        const auto body = i == played ? ped : companion(i);
        if (body.IsValid()) hold(i, body, wanted[i], i == played);
    }
}

void shutdown() noexcept {
    g_enabled.store(false, std::memory_order_release);
    if (!available()) return;
    for (int i = 0; i < character_count; ++i)
        if (g_characters[i].body.holding()) give_back(i);
}

} // namespace body_shape
