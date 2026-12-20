#include "player_progress.hpp"
#include "fault_guard.hpp"
#include "game_features.hpp"
#include "native_invoker.hpp"
#include "process_memory.hpp"
#include "logger.hpp"
#include <Windows.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <string>

namespace player_progress {
namespace {
using namespace native_invoker;
using i18n::Text;
constexpr std::uint32_t characters[]{0x2FE5AF54, 0x257E5BAC};
constexpr std::uint32_t scopes[]{0xB3634B85, 0x25350E5C};
constexpr std::uint32_t attribute_items[]{0x9DCAFF51, 0xBCE54899, 0x5370CE85, 0x3FCF821A};
constexpr std::uint64_t rank_set = 0xC9441974E6FA0BD7, stat_set = 0x6A19A1115B220A20;
constexpr std::uint64_t relation_set = 0xE511D254B392363D, relation_grade = 0x3F29BC097139E9E0;
constexpr std::uint64_t relation_get = 0x90E741FD01D39097;
constexpr std::uint64_t criminal_score = 0x4FA3A918D3A62600, criminal_level = 0x6FD083FFCF8D1155;
constexpr std::uint64_t criminal_state = 0x8E7E5529D775CC9F, criminal_reset = 0xB99BA0E3611EFFBB;
constexpr std::uint64_t criminal_transition = 0x708516B9C4A33070;
constexpr std::uint64_t get_player = 0x2DFE46C8D8A0DAA1;
std::atomic<bool> cash_active{};
struct Cash {
    Ped ped{};
    void* inventory{};
    std::int64_t remaining{}, expected{};
    ULONGLONG submitted{};
    std::uint32_t transaction{};
} cash;
int pending_relation{-1};
ULONGLONG relation_due{};
std::uintptr_t relation_owner{};
struct Record {
    bool active{};
    int target{}, steps{};
    bool fallback{};
    ULONGLONG started{}, due{};
} records[2];
struct alignas(16) NativeVector { float x{}, y{}, z{}, padding{}; };

template<class T> bool read(std::uintptr_t at, T& value) noexcept {
    return at && !process_memory::read(at, {reinterpret_cast<char*>(&value), sizeof(value)});
}
bool executable(std::uintptr_t rva) noexcept {
    const auto base = game_image_base();
    MEMORY_BASIC_INFORMATION info{};
    return base && VirtualQuery(reinterpret_cast<void*>(base + rva), &info, sizeof(info)) &&
        info.State == MEM_COMMIT && info.AllocationBase == reinterpret_cast<void*>(base) &&
        !(info.Protect & (PAGE_GUARD | PAGE_NOACCESS)) &&
        (info.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY));
}
bool handlers(std::initializer_list<std::uint64_t> values) noexcept {
    return ready() && std::all_of(values.begin(), values.end(), [](auto value) { return find_handler(value) != nullptr; });
}
std::uintptr_t relationship() {
    std::uintptr_t result{};
    read(game_image_base() + 0x0A94B7A8, result); // Used by the three relationship workers.
    return result;
}
// Restore temporary bounds even if a worker fails. The requested relationship value persists.
bool submit_relationship(int points, std::uintptr_t object) noexcept {
    int high{}, low{};
    std::uint8_t blocked{};
    if (!read(object + 0x188, high) || !read(object + 0x18C, low) || !read(object + 0x191, blocked)) return false;
    return fault_guard::guarded_with_cleanup([&] {
        *reinterpret_cast<int*>(object + 0x188) = std::max(high, points);
        *reinterpret_cast<int*>(object + 0x18C) = std::min(low, points);
        *reinterpret_cast<std::uint8_t*>(object + 0x191) = 0;
        invoke<void>(relation_set, points, std::uint32_t{0});
    }, [&] {
        *reinterpret_cast<int*>(object + 0x188) = high;
        *reinterpret_cast<int*>(object + 0x18C) = low;
        *reinterpret_cast<std::uint8_t*>(object + 0x191) = blocked;
    });
}
bool submit_grade(int grade, std::uintptr_t object) noexcept {
    std::uint8_t blocked{};
    if (!read(object + 0x191, blocked)) return false;
    return fault_guard::guarded_with_cleanup([&] {
        *reinterpret_cast<std::uint8_t*>(object + 0x191) = 0;
        invoke<void>(relation_grade, grade);
    }, [&] {
        *reinterpret_cast<std::uint8_t*>(object + 0x191) = blocked;
    });
}
void* inventory() noexcept {
    void* result{};
    fault_guard::guarded([&] { result = reinterpret_cast<void* (*)()>(game_image_base() + 0x02EDE700)(); });
    return result;
}
bool cash_balance(void* owner, std::int64_t& result) noexcept {
    bool valid = false;
    fault_guard::guarded([&] {
        result = reinterpret_cast<std::int64_t (*)(void*, std::uint32_t, std::uint32_t)>(
            game_image_base() + 0x00B1EF00)(owner, 0x7C407083, 0x96F2DE61);
        valid = result >= 0;
    });
    return valid;
}
struct CashReward { std::uint32_t hash; float amount; std::uint32_t flags; };
struct RewardRequest {
    std::uintptr_t vtable; // Inventory grant request; constructor at the caller 0x0333C930.
    std::uint64_t context;
    std::uint32_t type;
    std::uint32_t flags;
    std::uint32_t reason;
    std::uint32_t reserved;
    std::uint32_t capacity, count;
    CashReward* rewards;
    std::uint32_t extra_capacity, extra_count;
    void* extra;
};
static_assert(sizeof(CashReward) == 12);
static_assert(sizeof(RewardRequest) == 0x40 && offsetof(RewardRequest, rewards) == 0x28);
bool grant_cash(void* owner, std::int64_t amount, std::uint32_t& transaction) noexcept {
    CashReward reward{0x64C35A35, static_cast<float>(amount), 0};
    RewardRequest request{game_image_base() + 0x0670ED20, 0, 0xBC9403C8, 0, 0xE9458527,
        0, 1, 1, &reward, 0, 0, nullptr};
    bool granted = false;
    fault_guard::guarded([&] {
        // The worker deep-copies both arrays before enqueueing its owned transaction object.
        reinterpret_cast<void (*)(void*, std::uint32_t*, const RewardRequest*, std::uint8_t)>(
            game_image_base() + 0x01BDFAB0)(owner, &transaction, &request, 2);
        std::uint32_t invalid{};
        granted = read(game_image_base() + 0x0AB3CD80, invalid) && transaction != invalid;
    });
    return granted;
}
void finish_cash(Text result) {
    cash_active.store(false);
    cash = {};
    game_features::report_status(result);
}
bool submit_cash_batch() {
    std::int64_t before{};
    if (!cash_balance(cash.inventory, before)) return false;
    const auto amount = std::min<std::int64_t>(cash.remaining, 100000);
    if (before > INT64_MAX - amount) return false;
    cash.expected = before + amount;
    if (!grant_cash(cash.inventory, amount, cash.transaction)) return false;
    cash.remaining -= amount;
    cash.submitted = GetTickCount64();
    gta6master_log::write("Cash reward transaction " + std::to_string(cash.transaction) +
        " submitted; awaiting balance " + std::to_string(cash.expected));
    return true;
}

// ---- BuckMe, the bank account -------------------------------------------------------------------------------------------
// Ported from Kerosene (https://github.com/ACDevkit/Kerosene, src/wallet.cpp, MIT, see LICENSE-Kerosene.txt), which credits
// realKarasu's pull request #98 and Storm's #125 for the deposit. The money is booked as a real deposit through the game's own
// transaction code with the bank's currency definition, so it can be spent, withdrawn and moved to savings. Writing the
// account's number instead only changes what the game shows, and the game then refuses every bank transaction until a reload.
// Nothing is called unless the first bytes of every function match this build; a fault switches BuckMe off for the session.
constexpr std::uint32_t money_item = 0x7C407083;   // joaat("currency_cash")
constexpr std::uint32_t bank_bucket = 0x545AA73A;  // PATHSET_PLAYER_CURRENCY_BANK
constexpr std::uint32_t deposit_reason = 0xBC9403C8;
constexpr std::int64_t bank_cap = 999999999;
constexpr std::uintptr_t local_player_info = 0x0AB56E38;  // +0x9C: the local player's ped handle
constexpr std::uintptr_t entity_from_handle = 0x050AB0D0; // entity* (uint32 handle)
constexpr std::uintptr_t bank_balance_getter = 0x00B7C910; // int64 (): the bank balance the game's screens show
constexpr std::uintptr_t inventory_ready = 0x00129270;    // uint32 (uint32 id, uint64 storage)
constexpr std::uintptr_t currency_definition = 0x03338D40; // void* (uint32 bucket hash)
constexpr std::uintptr_t new_transaction = 0x02EC2410;    // tx* (query*, uint32 reason, uint8 flags, uint32 zero)
constexpr std::uintptr_t find_slots = 0x008F8C70;         // uint8 (query*, item, amount, SlotList*, definition*, null)
constexpr std::uintptr_t make_change = 0x02EBA520;
constexpr std::uintptr_t add_change = 0x015A4F20;         // void (tx*, change*, uint8)
constexpr std::uintptr_t free_change = 0x00BFE920;        // void (change*)
constexpr std::uintptr_t commit_transaction = 0x00DAABA0; // void (query*, uint32* transaction, tx**): the game owns tx after this
constexpr std::uintptr_t game_free = 0x04D9C130;          // void (void*)
constexpr std::uintptr_t new_item_id = 0x0ABB6900;        // 16 bytes: the instance id for "a new one"
constexpr std::uintptr_t no_transaction = 0x0AB3CD80;     // uint32: the transaction id for "none"
constexpr std::uintptr_t inventory_query = 0x198, transaction_changes = 0x16C;
struct CodeBytes { std::uint32_t rva; std::uint8_t bytes[12]; };
constexpr CodeBytes bank_code[]{
    {bank_balance_getter, {0x48, 0x83, 0xEC, 0x28, 0x48, 0x8B, 0x05, 0x1D, 0xA5, 0xFD, 0x09, 0x48}},
    {inventory_ready, {0x48, 0x89, 0xD0, 0x48, 0x85, 0xD2, 0x74, 0x0A, 0x89, 0xCA, 0x48, 0x89}},
    {currency_definition, {0x56, 0x48, 0x8B, 0x05, 0x58, 0xE8, 0x87, 0x07, 0x48, 0x85, 0xC0, 0x74}},
    {entity_from_handle, {0x48, 0x83, 0xEC, 0x28, 0xE8, 0x17, 0x00, 0x00, 0x00, 0x48, 0x85, 0xC0}},
    {new_transaction, {0x48, 0x83, 0xEC, 0x28, 0x89, 0xD0, 0x48, 0x8D, 0x54, 0x24, 0x27, 0x44}},
    {find_slots, {0x41, 0x57, 0x41, 0x56, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81}},
    {make_change, {0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81, 0xEC, 0x48}},
    {add_change, {0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x81, 0xEC, 0x18, 0x02, 0x00, 0x00}},
    {free_change, {0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48}},
    {commit_transaction, {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x89, 0xD6, 0x49, 0x8B}},
    {game_free, {0xE9, 0x1B, 0x00, 0x00, 0x00, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC}},
};
constexpr std::uint32_t slot_size = 0x38;
// What the slot search fills: it starts on its own four slots and moves to the game's heap when there are more.
struct alignas(16) SlotList {
    std::uint32_t capacity, count;
    std::uint8_t* data;
    std::uint8_t own[4 * slot_size];
};
static_assert(offsetof(SlotList, data) == 0x08 && offsetof(SlotList, own) == 0x10);
std::atomic<int> bank_code_state{}; // 0 not checked, 1 matches, -1 differs
std::atomic<bool> bank_faulted{}, bank_active{};
std::atomic<std::int64_t> bank_cached{-1};
ULONGLONG bank_refresh_due{};
struct BankDeposit {
    std::int64_t before{}, requested{};
    ULONGLONG submitted{};
} bank;
enum class Deposit { Taken, NotReady, Refused, Full, Fault };

bool bank_code_matches() noexcept {
    if (const auto state = bank_code_state.load()) return state > 0;
    if (!ready()) return false; // Before game_image_base(): without a game image that scans memory on every call.
    const auto base = game_image_base();
    if (!base) return false;
    for (const auto& code : bank_code) {
        std::uint8_t now[12]{};
        if (!read(base + code.rva, now) || std::memcmp(now, code.bytes, sizeof(now)) != 0) {
            char rva[16]{};
            std::snprintf(rva, sizeof(rva), "%08X", code.rva);
            gta6master_log::write(std::string("BuckMe is off: the game code at RVA ") + rva + " is not the expected one");
            bank_code_state.store(-1);
            return false;
        }
    }
    bank_code_state.store(1);
    gta6master_log::write("BuckMe: game code matches");
    return true;
}
void bank_fault(const char* where) {
    if (!bank_faulted.exchange(true))
        gta6master_log::write(std::string("BuckMe: ") + where + " faulted; BuckMe is off until the trainer is reloaded");
    bank_cached.store(-1);
}
bool read_bank_balance(std::int64_t& result) noexcept {
    const auto base = game_image_base();
    if (!fault_guard::guarded([&] { result = reinterpret_cast<std::int64_t (*)()>(base + bank_balance_getter)(); })) {
        bank_fault("the balance getter");
        return false;
    }
    return result >= 0;
}
struct Purse { std::uint64_t query{}, storage{}; std::uint32_t id{}; };
// The local player's story inventory: the one the game's bank getter reads.
bool story_purse(Purse& purse) noexcept {
    const auto base = game_image_base();
    std::uint64_t info{}, inventory{};
    std::uint32_t handle{};
    if (!read(base + local_player_info, info) || !info || !read(info + 0x9C, handle) || !handle) return false;
    if (!fault_guard::guarded([&] {
            inventory = reinterpret_cast<std::uint64_t (*)(std::uint32_t)>(base + entity_from_handle)(handle);
        })) {
        bank_fault("the player inventory lookup");
        return false;
    }
    std::uint64_t probe{};
    return inventory && read(inventory + 0x0C, purse.id) && read(inventory + 0x10, purse.storage) &&
        read(inventory + inventory_query, purse.query) && read(purse.query, probe);
}
// Pays `amount` into the bank. `fits` is how much of it the account has room for; that is what is paid in.
Deposit pay_into_bank(const Purse& purse, std::int64_t amount, std::int64_t& fits) noexcept {
    const auto base = game_image_base();
    using NewTransaction = std::uint64_t (*)(std::uint64_t, std::uint32_t, std::uint8_t, std::uint32_t);
    using FindSlots = std::uint8_t (*)(std::uint64_t, std::uint32_t, std::int64_t, SlotList*, void*, void*);
    using MakeChange = void (*)(void*, std::uint32_t, std::int64_t, const std::uint8_t*, std::uint32_t, std::uint8_t,
        std::uint32_t, const std::uint8_t*, std::uint64_t, std::uint8_t);
    using AddChange = void (*)(std::uint64_t, void*, std::uint8_t);
    using FreeChange = void (*)(void*);
    using Commit = void (*)(std::uint64_t, std::uint32_t*, std::uint64_t*);
    using Free = void (*)(void*);
    using DeleteTransaction = void (*)(std::uint64_t, std::uint32_t);
    fits = 0;
    Deposit result = Deposit::Refused;
    const bool completed = fault_guard::guarded([&] {
        if (!reinterpret_cast<std::uint32_t (*)(std::uint32_t, std::uint64_t)>(base + inventory_ready)(purse.id, purse.storage)) {
            result = Deposit::NotReady;
            return;
        }
        void* definition = reinterpret_cast<void* (*)(std::uint32_t)>(base + currency_definition)(bank_bucket);
        if (!definition) return;
        const auto none = *reinterpret_cast<const std::uint32_t*>(base + no_transaction);
        std::uint32_t transaction = none;
        std::uint64_t tx = reinterpret_cast<NewTransaction>(base + new_transaction)(purse.query, deposit_reason, 0, 0);
        if (!tx) return;
        SlotList slots;
        slots.capacity = 4;
        slots.count = 0;
        slots.data = slots.own;
        const bool found = reinterpret_cast<FindSlots>(base + find_slots)(
            purse.query, money_item, amount, &slots, definition, nullptr) != 0;
        for (std::uint32_t i = 0; found && slots.data && i < slots.count && i < 64; ++i) {
            const std::uint8_t* slot = slots.data + i * slot_size;
            const auto slot_id = *reinterpret_cast<const std::uint32_t*>(slot + 0x30);
            const auto part = *reinterpret_cast<const std::int64_t*>(slot + 0x20);
            if (!slot_id || !*reinterpret_cast<const std::uint64_t*>(slot) ||
                !*reinterpret_cast<const std::uint64_t*>(slot + 8) || part <= 0) continue;
            alignas(16) std::uint8_t change[0x200]{};
            alignas(16) std::uint8_t id[16];
            std::memcpy(id, reinterpret_cast<const void*>(base + new_item_id), sizeof(id));
            reinterpret_cast<MakeChange>(base + make_change)(change, money_item, part, slot, slot_id, 0, deposit_reason, id, 0, 1);
            reinterpret_cast<AddChange>(base + add_change)(tx, change, 0);
            reinterpret_cast<FreeChange>(base + free_change)(change);
            fits += part;
        }
        if (*reinterpret_cast<const std::uint32_t*>(tx + transaction_changes))
            reinterpret_cast<Commit>(base + commit_transaction)(purse.query, &transaction, &tx);
        else
            (*reinterpret_cast<DeleteTransaction**>(tx))[3](tx, 1);
        if (slots.data && slots.data != slots.own) reinterpret_cast<Free>(base + game_free)(slots.data);
        if (transaction != none) result = Deposit::Taken;
        else if (found && slots.count && !fits) result = Deposit::Full;
    });
    if (!completed) {
        bank_fault("the BuckMe deposit");
        return Deposit::Fault;
    }
    return result;
}
void finish_bank(Text result, std::int64_t balance) {
    gta6master_log::write("BuckMe " + std::to_string(bank.before) + " -> " + std::to_string(balance) +
        " (requested " + std::to_string(bank.requested) + ")");
    bank_active.store(false);
    bank = {};
    game_features::report_status(result);
}
// Runs on the script thread. `amount` is what to add to `before`, the balance just read.
Text deposit(std::int64_t before, std::int64_t amount) {
    if (before >= bank_cap) return Text::BankAtLimit;
    Purse purse;
    if (!story_purse(purse)) return bank_faulted.load() ? Text::BankFaulted : Text::LocalPlayerNotReady;
    const auto pay = std::min(amount, bank_cap - before);
    std::int64_t fits{};
    const auto result = pay_into_bank(purse, pay, fits);
    constexpr const char* names[]{"taken", "inventory not ready", "refused", "account full", "fault"};
    gta6master_log::write("BuckMe " + std::to_string(before) + ": paying in " + std::to_string(pay) +
        ", the account takes " + std::to_string(fits) + ": " + names[static_cast<int>(result)]);
    switch (result) {
    case Deposit::Taken: break;
    case Deposit::NotReady: return Text::LocalPlayerNotReady;
    case Deposit::Refused: return Text::BankRefused;
    case Deposit::Full: return Text::BankAccountFull;
    case Deposit::Fault: return Text::BankFaulted;
    }
    bank = {before, before + pay, GetTickCount64()};
    bank_active.store(true);
    return Text::BankTransactionPending;
}
bool queue_bank(std::int64_t amount, bool absolute) {
    if (!bank_available() || amount <= 0 || amount > bank_cap || cash_busy()) return false;
    return game_features::queue_action(Text::ActionQueued, [amount, absolute] {
        if (cash_busy()) return Text::PlayerActionAlreadyQueued;
        std::int64_t before{};
        if (!read_bank_balance(before)) return bank_faulted.load() ? Text::BankFaulted : Text::LocalPlayerNotReady;
        bank_cached.store(before);
        if (!absolute) return deposit(before, amount);
        if (amount == before) return Text::BankAlreadyAtAmount;
        if (amount < before) return Text::BankCannotLower;
        return deposit(before, amount - before);
    });
}
} // namespace

bool attributes_available() noexcept { return handlers({rank_set, stat_set}); }
bool set_attributes(int character, const int* ranks) {
    if (!attributes_available() || character < 0 || character > 1 || !ranks) return false;
    std::array<int, 4> values{};
    for (int i = 0; i < 4; ++i) values[i] = std::clamp(ranks[i], 0, 100);
    return game_features::queue_action(Text::ActionQueued, [character, values] {
        for (int attribute = 0; attribute < 4; ++attribute) {
            invoke<void>(rank_set, characters[character], attribute, values[attribute]);
            invoke<void>(rank_set, characters[character], attribute + 30, values[attribute]);
            struct StatId { std::uint32_t kind, item, scope; std::int32_t index; };
            for (auto kind : {0xE118B47Eu, 0x87F41B44u}) {
                StatId id{kind, attribute_items[attribute], scopes[character], -1};
                if (!invoke<bool>(stat_set, &id, values[attribute])) return Text::ProgressFailed;
            }
        }
        return Text::AttributesSent;
    });
}
bool relationship_available() noexcept { return handlers({relation_set, relation_grade, relation_get}); }
bool set_relationship(int points) {
    if (!relationship_available()) return false;
    points = std::clamp(points, 0, 100);
    return game_features::queue_action(Text::ActionQueued, [points] {
        const auto object = relationship();
        if (!object || !submit_relationship(points, object)) return Text::ProgressFailed;
        pending_relation = points;
        relation_due = GetTickCount64() + 250;
        relation_owner = object;
        return Text::ProgressPending;
    });
}
bool criminal_record_available() noexcept {
    return handlers({criminal_score, criminal_level, criminal_state, criminal_reset, criminal_transition});
}
bool set_criminal_record(int character, int level) {
    if (!criminal_record_available() || character < 0 || character > 1 || level < 0 || level > 3) return false;
    return game_features::queue_action(Text::ActionQueued, [character, level] {
        if (records[character].active) return Text::ProgressPending;
        const auto now = GetTickCount64();
        records[character] = {true, level, 0, false, now, now};
        return Text::ProgressPending;
    });
}
bool cash_transactions_available() noexcept {
    return handlers({get_player}) && executable(0x02EDE700) && executable(0x00B1EF00) && executable(0x01BDFAB0);
}
bool add_cash(std::int64_t amount) {
    if (!cash_transactions_available() || amount <= 0 || amount > 10000000 || cash_active.load()) return false;
    return game_features::queue_action(Text::ActionQueued, [amount] {
        if (cash_active.load()) return Text::PlayerActionAlreadyQueued;
        const auto ped = invoke<Ped>(get_player, 0);
        auto* owner = inventory();
        if (!ped.IsValid() || !owner) return Text::LocalPlayerNotReady;
        cash = {ped, owner, amount};
        if (!submit_cash_batch()) { cash = {}; return Text::CashTransactionFailed; }
        cash_active.store(true);
        return Text::CashTransactionPending;
    });
}
bool cash_busy() noexcept { return cash_active.load() || bank_active.load(); }
bool bank_available() noexcept { return !bank_faulted.load() && bank_code_matches(); }
std::int64_t bank_balance() noexcept { return bank_available() ? bank_cached.load() : -1; }
std::int64_t bank_limit() noexcept { return bank_cap; }
bool add_bank(std::int64_t amount) { return queue_bank(amount, false); }
bool set_bank(std::int64_t target) { return queue_bank(target, true); }
void tick() {
    if (pending_relation >= 0 && GetTickCount64() >= relation_due) {
        const auto points = pending_relation;
        pending_relation = -1;
        const int grade = points < 21 ? 0 : points < 61 ? 1 : points < 86 ? 2 : 3;
        if (relationship() != relation_owner || !submit_grade(grade, relation_owner)) {
            game_features::report_status(Text::ProgressFailed);
        } else {
            const auto actual = invoke<float>(relation_get);
            game_features::report_status(std::isfinite(actual) && std::abs(actual - points) < 0.5f ?
                Text::RelationshipApplied : Text::ProgressFailed);
        }
    }
    for (int character = 0; character < 2; ++character) {
        auto& record = records[character];
        if (!record.active) continue;
        const auto now = GetTickCount64();
        if (now < record.due) continue;
        const int actual = invoke<int>(criminal_level, characters[character]);
        // The menu maps game values 2,4,5,7 to its four record levels.
        const int mapped = actual == 2 ? 0 : actual == 4 ? 1 : actual == 5 ? 2 : actual == 7 ? 3 : -1;
        if (mapped == record.target) {
            record.active = false;
            game_features::report_status(Text::CriminalRecordApplied);
        } else if (mapped < 0 || record.fallback || now - record.started > 20000) {
            record.active = false;
            gta6master_log::write("Criminal record change unconfirmed: character=" + std::to_string(character) +
                ", requested=" + std::to_string(record.target) + ", game enum=" + std::to_string(actual));
            game_features::report_status(Text::ProgressFailed);
        } else if (record.steps >= 6) {
            constexpr float scores[]{-85.0f, -56.0f, -26.0f, 0.0f};
            invoke<void>(criminal_score, characters[character], scores[record.target]);
            record.fallback = true;
            record.due = now + 1500;
        } else {
            // Same incremental event path as PS5, with time-based waits instead of frame counts.
            if (invoke<int>(criminal_state, characters[character]) == 3)
                invoke<void>(criminal_reset, characters[character], 0);
            const std::uint32_t action = mapped < record.target ? 0xA03E7082u :
                (actual == 4 ? 0x6D9937B9u : 0x5BF31C91u);
            invoke<void>(criminal_transition, characters[character], action, NativeVector{});
            ++record.steps;
            record.due = now + 1500;
        }
    }
    const auto now = GetTickCount64();
    if (now >= bank_refresh_due && bank_available()) {
        bank_refresh_due = now + 1000;
        std::int64_t balance{};
        bank_cached.store(read_bank_balance(balance) ? balance : -1);
    }
    if (bank_active.load()) {
        std::int64_t balance{};
        if (!read_bank_balance(balance)) finish_bank(Text::BankTransactionUnconfirmed, -1);
        else if (balance > bank.before)
            finish_bank(balance >= bank.requested ? Text::BankTransactionComplete : Text::BankTransactionPartial, balance);
        else if (now - bank.submitted > 10000) finish_bank(Text::BankTransactionUnconfirmed, balance);
    }
    if (!cash_active.load()) return;
    if (!(invoke<Ped>(get_player, 0) == cash.ped) || inventory() != cash.inventory) {
        finish_cash(Text::CashTransactionInterrupted); return;
    }
    std::int64_t balance{};
    if (!cash_balance(cash.inventory, balance)) { finish_cash(Text::CashTransactionInterrupted); return; }
    if (balance == cash.expected) {
        if (cash.remaining == 0) finish_cash(Text::CashTransactionComplete);
        else if (!submit_cash_batch()) finish_cash(Text::CashTransactionFailed);
    } else if (GetTickCount64() - cash.submitted > 10000) finish_cash(Text::CashTransactionUnconfirmed);
}
void shutdown() {
    pending_relation = -1;
    for (auto& record : records) record.active = false;
    if (cash_active.load()) finish_cash(Text::CashTransactionInterrupted);
    if (bank_active.exchange(false)) gta6master_log::write("BuckMe: unloaded before the deposit was confirmed");
}
} // namespace player_progress
