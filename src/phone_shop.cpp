#include "phone_shop.hpp"

#include "fault_guard.hpp"
#include "foreign_hook.hpp"
#include "game_image.hpp"
#include "logger.hpp"
#include "native_invoker.hpp"
#include "property_catalog.hpp"
#include "property_shop.hpp"
#include "script_lock.hpp"

#include <Windows.h>
#include <MinHook.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <new>
#include <string>
#include <utility>
#include <vector>

// Scarlett 1.0.2.1. The app is a game script. It asks the game which properties there are, which of them the player
// owns, and for each one its item, pictures, texts and price; then it buys the item through the inventory. The hooks
// here answer those questions for our goods and let the game answer for everything else. The game's scripts call a
// Native by the address of its handler, so the handlers are hooked, not the Natives' table.
//
// Prices are the hard part, because they come as nested script arrays. For one of our items the game is asked about a
// real garage instead, and the amount is overwritten in what it returns: every call makes new arrays.
namespace phone_shop {
namespace {

using property_catalog::goods;

// What a Native handler gets. A negative count asks it for its own hash.
struct Call {
    std::uint64_t* arguments;
    std::uint64_t* result;  // may be the same memory as the arguments
    std::int32_t count;
};
using Handler = std::uint64_t (*)(Call*);
using FindText = void* (*)(void*, std::uint32_t, std::uint64_t, void*);

enum Hook : std::size_t {
    List, Owned, Key, Listing, Valid, CostCount, Cost, CostShown, Allowed, Buyable, CostTable, Check, Submit, Format,
    MapPosition, Texts, hook_count
};
struct Code { std::uint32_t rva; std::uint8_t bytes[20]; };
constexpr Code kHandlers[hook_count]{
    // Every property on sale: (0, 0) -> array of hashes.
    {0x0445DA50, {0x56,0x57,0x48,0x83,0xEC,0x28,0x83,0x79,0x10,0x00,0x48,0x89,0xCE,0x78,0x35,0x48,0x8D,0x3D,0x7A,0x6A}},
    // The items an inventory has: (owner) -> array of hashes.
    {0x0445E730, {0x56,0x57,0x48,0x83,0xEC,0x28,0x83,0x79,0x10,0x00,0x48,0x89,0xCE,0x78,0x2E,0x48,0x8D,0x3D,0x9A,0x5D}},
    // The item of a property: (property, key*) -> bool.
    {0x04465740, {0x56,0x57,0x48,0x83,0xEC,0x28,0x83,0x79,0x10,0x00,0x48,0x89,0xCE,0x78,0x35,0x48,0x8D,0x3D,0x8A,0xED}},
    // Its pictures and texts: (property, listing*).
    {0x0445E990, {0x56,0x57,0x48,0x83,0xEC,0x28,0x83,0x79,0x10,0x00,0x48,0x89,0xCE,0x78,0x2B,0x48,0x8D,0x3D,0x3A,0x5B}},
    // Is there such an item: (item, 0) -> bool.
    {0x044CB870, {0x56,0x57,0x48,0x83,0xEC,0x28,0x83,0x79,0x10,0x00,0x48,0x89,0xCE,0x78,0x34,0x48,0x8D,0x3D,0x5A,0x8C}},
    // In how many ways it can be paid: (item, 0) -> count.
    {0x03E8D040, {0x56,0x57,0x48,0x83,0xEC,0x28,0x83,0x79,0x10,0x00,0x48,0x89,0xCE,0x78,0x33,0x48,0x8D,0x3D,0x8A,0x74}},
    // One of them: (item, index, cost*, 0, 0) -> bool.
    {0x03E8CFD0, {0x56,0x57,0x48,0x83,0xEC,0x28,0x83,0x79,0x10,0x00,0x48,0x89,0xCE,0x78,0x45,0x48,0x8D,0x3D,0xFA,0x74}},
    // The same for the price tag: (item, index, cost*, 0, 1, 0) -> bool.
    {0x03E8DA70, {0x56,0x57,0x48,0x83,0xEC,0x38,0x83,0x79,0x10,0x00,0x48,0x89,0xCE,0x78,0x4E,0x48,0x8D,0x3D,0x5A,0x6A}},
    // How many of it the player may have: (item, bucket, 0) -> number.
    {0x03E8D6A0, {0x56,0x57,0x48,0x83,0xEC,0x28,0x83,0x79,0x10,0x00,0x48,0x89,0xCE,0x78,0x37,0x48,0x8D,0x3D,0x2A,0x6E}},
    // Can it be bought: (item, 0) -> bool.
    {0x03E8E030, {0x56,0x57,0x48,0x83,0xEC,0x28,0x83,0x79,0x10,0x00,0x48,0x89,0xCE,0x78,0x34,0x48,0x8D,0x3D,0x9A,0x64}},
    // All its costs: (item, array of cost*, 0) -> bool.
    {0x03E8CB50, {0x56,0x57,0x48,0x83,0xEC,0x28,0x83,0x79,0x10,0x00,0x48,0x89,0xCE,0x78,0x39,0x48,0x8D,0x3D,0x7A,0x79}},
    // Would these purchases be accepted: (inventory, array of records) -> 0 when they would.
    {0x03E8B970, {0x56,0x57,0x48,0x83,0xEC,0x28,0x83,0x79,0x10,0x00,0x48,0x89,0xCE,0x78,0x34,0x48,0x8D,0x3D,0x5A,0x8B}},
    // Buy: (inventory, record) -> transaction.
    {0x03E899A0, {0x56,0x48,0x83,0xEC,0x30,0x83,0x79,0x10,0x00,0x48,0x89,0xCE,0x0F,0x88,0x92,0x00,0x00,0x00,0x48,0x8D}},
    // A text with values in it: (0, label, array of boxed values) -> text.
    {0x037589B0, {0x56,0x57,0x53,0x48,0x83,0xEC,0x30,0x83,0x79,0x10,0x00,0x48,0x89,0xCE,0x78,0x44,0x48,0x8D,0x3D,0x19}},
    // Property position fallback used by the route and map scripts: (property) -> float[4].
    {0x03CD1840, {0x56,0x57,0x53,0x48,0x83,0xEC,0x30,0x83,0x79,0x10,0x00,0x48,0x89,0xCE,0x78,0x3C,0x48,0x8D,0x3D,0x89}},
    // Not a Native: the lookup of a text by label. (text file*, label, exact, reference*) -> entry or null.
    {0x037580D0, {0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x56,0x57,0x55,0x53,0x48,0x83,0xEC,0x78,0xC5,0xF9,0x7F,0x74}},
};
// Called, not hooked. A new script array: (count, capacity or 0, type) -> array.
constexpr Code kNewArray{
    0x00AEB590, {0x56,0x48,0x83,0xEC,0x20,0x85,0xD2,0x89,0xCE,0x0F,0x44,0xD1,0x4C,0x89,0xC1,0xE8,0x4C,0x8D,0x6B,0x04}};
// The definition of a property, starting with its item, or null: (property).
constexpr Code kDefinition{
    0x014D9D20, {0x44,0x0F,0xB7,0x05,0xC8,0xBE,0x6F,0x06,0x4D,0x85,0xC0,0x74,0x50,0x48,0x8B,0x15,0xB4,0xBE,0x6F,0x06}};
constexpr std::uint32_t kTextTable = 0x06501A20, kTextDestructor = 0x03756740;  // of a plain text entry
constexpr std::uint32_t kNoTransaction = 0x0AB3CD80;

// Where the app's code asks for the list and for what is owned: other scripts, which plan missions around the
// player's garages, keep getting the game's own answer. The interpreter has this offset in r12 during the call.
constexpr std::uint64_t kListQuestion = 0x55D1F7, kOwnedQuestion = 0x55D238;

// The garages the app sells itself; one of them stands in for our goods.
constexpr std::uint32_t kGarages[]{0x0F5C8469, 0x1A31C7F5, 0x614FD9E8, 0x95D1720A, 0x9BA1AEFE, 0x9EB155FE, 0xB1D2DF11,
    0xC00677C7};
constexpr std::uint32_t kCash = 0x7C407083;
constexpr std::uint32_t kPriceText = 0xB3B8E6FD, kNoPriceText = 0x71A6013E;
constexpr std::uint32_t kSpacesText = 0x90E8B98A;  // "~1~ spaces": where the category of our goods goes

// Script arrays: the class all arrays have, count, capacity, element size, flags, element type, elements. A new one
// needs the element type: with the class it would hold references of 8 bytes.
constexpr std::size_t kArrayCount = 0x08, kArrayElementSize = 0x10, kArrayElementType = 0x20, kArrayElements = 0x28;
constexpr std::int32_t kMostExisting = 512;

std::uintptr_t g_base{};
std::atomic<void*> g_originals[hook_count]{};
std::atomic<unsigned> g_active{};
std::atomic<bool> g_wanted{}, g_answering{}, g_faulted{}, g_refused{};
struct Selection { int filter, page; };
std::atomic<Selection> g_selection{Selection{0, 1}};
std::atomic<i18n::Language> g_language{i18n::Language::English};
std::atomic<std::uint32_t> g_stand_in{};  // the item of one of kGarages
// What a price or a count of spaces is about, for the category in its place. The list asks about a property just
// before; the detail page shows a price it kept, and the count right after it.
std::atomic<int> g_asked{-1};
std::atomic<std::int32_t> g_shown_price{};  // 0 none since the last question
// Menu thread.
bool g_installed{};
void* g_code{};

struct Active {
    Active() { g_active.fetch_add(1, std::memory_order_acq_rel); }
    ~Active() { g_active.fetch_sub(1, std::memory_order_acq_rel); }
};

template <typename T>
T& at(void* address, std::size_t offset = 0) { return *reinterpret_cast<T*>(static_cast<std::uint8_t*>(address) + offset); }

std::uint64_t original(Hook hook, Call* call) {
    return reinterpret_cast<Handler>(g_originals[hook].load(std::memory_order_acquire))(call);
}

// Our own work on the game's memory. A fault switches the app part off; what the game answered stays.
template <typename F>
bool careful(const char* what, F work) {
    if (fault_guard::guarded(work)) return true;
    g_answering.store(false);
    if (!g_faulted.exchange(true))
        gta6master_log::write(std::string("Phone shop: ") + what + " faulted, so the app only sells garages again.");
    return false;
}

void* new_array(std::uint32_t count, void* type) {
    return reinterpret_cast<void* (*)(std::uint32_t, std::uint32_t, void*)>(g_base + kNewArray.rva)(count, 0, type);
}

std::uint32_t garage_item(std::uint32_t garage) {
    void* definition{};
    careful("a garage", [&] {
        definition = reinterpret_cast<void* (*)(std::uint32_t)>(g_base + kDefinition.rva)(garage);
    });
    return definition ? at<std::uint32_t>(definition) : 0;
}
std::uint32_t stand_in() {
    if (const auto known = g_stand_in.load()) return known;
    const auto item = garage_item(kGarages[0]);
    g_stand_in.store(item);
    return item;
}

// The good a Native is asked about in its first argument, or -1.
int asked_property(const Call* call) {
    if (call->count < 0 || !g_answering.load(std::memory_order_acquire)) return -1;
    return property_catalog::find_property(static_cast<std::uint32_t>(call->arguments[0]));
}
int asked_item(const Call* call) {
    if (call->count < 0 || !g_answering.load(std::memory_order_acquire)) return -1;
    return property_catalog::find_item(static_cast<std::uint32_t>(call->arguments[0]));
}
void remember(int good) {
    g_asked.store(good, std::memory_order_relaxed);
    g_shown_price.store(0, std::memory_order_relaxed);
}

// ---- The list -----------------------------------------------------------------------------------------------------

// Replaces the array in the result by one with `more` behind it. An allocation can move or free the old array, so
// its contents are copied first.
void append(Call* call, const std::uint32_t* more, std::uint32_t more_count) {
    careful("the list", [&] {
        auto* const array = reinterpret_cast<void*>(*call->result);
        if (!array || !more_count) return;
        const auto count = at<std::int32_t>(array, kArrayCount);
        if (count < 0 || count > kMostExisting || at<std::uint32_t>(array, kArrayElementSize) != sizeof(std::uint32_t))
            return;
        std::uint32_t existing[kMostExisting];
        std::memcpy(existing, &at<std::uint32_t>(array, kArrayElements), count * sizeof(std::uint32_t));
        void* const longer = new_array(count + more_count, at<void*>(array, kArrayElementType));
        if (!longer || at<std::uint32_t>(longer, kArrayElementSize) != sizeof(std::uint32_t)) return;
        auto* const elements = &at<std::uint32_t>(longer, kArrayElements);
        std::memcpy(elements, existing, count * sizeof(std::uint32_t));
        std::memcpy(elements + count, more, more_count * sizeof(std::uint32_t));
        *call->result = reinterpret_cast<std::uint64_t>(longer);
    });
}

std::uint64_t on_list(Call* call, std::uint64_t question) {
    const Active active;
    if (question != kListQuestion || call->count < 0 || !g_answering.load(std::memory_order_acquire))
        return original(List, call);
    const auto selection = g_selection.load();
    const auto page = property_catalog::phone_page(selection.filter, selection.page);
    gta6master_log::write("Phone shop: list request, filter " + std::to_string(selection.filter) +
        ", page " + std::to_string(selection.page) + "/" + std::to_string(page.pages) +
        ", extra offers " + std::to_string(page.count) + ".");
    const script_lock::Hold lock(g_base);
    const auto value = original(List, call);
    append(call, page.properties.data(), page.count);
    return value;
}

std::uint64_t on_owned(Call* call, std::uint64_t question) {
    const Active active;
    if (question != kOwnedQuestion || call->count < 0 || !g_answering.load(std::memory_order_acquire))
        return original(Owned, call);
    std::uint32_t more[property_catalog::max_goods];
    const auto count = property_catalog::phone_owned(more, property_shop::owned);
    gta6master_log::write("Phone shop: reporting " + std::to_string(count) + " purchased listings.");
    const script_lock::Hold lock(g_base);
    const auto value = original(Owned, call);
    append(call, more, count);
    return value;
}

// ---- One good -----------------------------------------------------------------------------------------------------

std::uint64_t on_map_position(Call* call) {
    const Active active;
    const int index = asked_property(call);
    if (index < 0) return original(MapPosition, call);
    const auto& entry = *goods()[index].entry;
    const auto saved = property_shop::saved_address(index);
    auto position = property_catalog::phone_position(entry);
    if (saved) position = property_catalog::Position{saved->x, saved->y, saved->z};
    const auto point = position.value_or(property_catalog::Position{});
    const float result[4]{point.x, point.y, point.z, 0.0f};
    std::memcpy(call->result, result, sizeof(result));
    gta6master_log::write(std::string("Phone shop: map lookup for ") + entry.id +
        (saved || entry.position ? " (address)." : position ? " (district landmark)." : " (no location)."));
    return 0;
}

std::uint64_t on_key(Call* call) {
    const Active active;
    const int good = asked_property(call);
    remember(good);
    if (good < 0) return original(Key, call);
    auto* const key = reinterpret_cast<std::uint32_t*>(call->arguments[1]);
    std::uint64_t found{};
    careful("an item", [&] {
        if (!key) return;
        key[0] = goods()[good].item;
        key[1] = key[2] = 0;
        found = 1;
    });
    *call->result = found;
    return 0;
}

std::uint64_t on_listing(Call* call) {
    const Active active;
    const int index = asked_property(call);
    remember(index);
    if (index < 0) return original(Listing, call);
    const auto& good = goods()[index];
    auto* const listing = reinterpret_cast<void*>(call->arguments[1]);
    std::uint64_t arguments[]{kGarages[0], call->arguments[1]};
    Call garage{arguments, call->result, call->count};
    const script_lock::Hold lock(g_base);
    const auto value = original(Listing, &garage);
    careful("a listing", [&] {
        if (!listing) return;
        void* const pictures = at<void*>(listing, 0x00);
        void* const features = at<void*>(listing, 0x08);
        if (!pictures || !features) return;
        // The garage's own array stays as it is: a shorter count would upset the script heap.
        void* const picture_type = at<void*>(pictures, kArrayElementType);
        void* const feature_type = at<void*>(features, kArrayElementType);
        if (at<std::uint32_t>(pictures, kArrayElementSize) != sizeof(std::uint64_t)) return;
        if (void* const own = new_array(good.image_count, picture_type);
            own && at<std::uint32_t>(own, kArrayElementSize) == sizeof(std::uint64_t)) {
            std::memcpy(&at<std::uint64_t>(own, kArrayElements), good.images.data(),
                good.image_count * sizeof(std::uint64_t));
            at<void*>(listing, 0x00) = own;
        }
        if (void* const none = new_array(0, feature_type)) at<void*>(listing, 0x08) = none;
        at<std::uint32_t>(listing, 0x10) = at<std::uint32_t>(listing, 0x14) = good.label;
        at<std::uint32_t>(listing, 0x18) = property_catalog::description_label(good.entry->category);
    });
    return value;
}

template <Hook hook>
std::uint64_t on_yes(Call* call) {
    const Active active;
    const int index = asked_item(call);
    if (index < 0) return original(hook, call);
    *call->result = hook == Valid || !property_shop::owned(index);
    return 0;
}

// ---- Prices -------------------------------------------------------------------------------------------------------

std::uint64_t on_cost_count(Call* call) {
    const Active active;
    if (asked_item(call) < 0) return original(CostCount, call);
    const auto second = call->arguments[1];
    // A garage without a price now (perhaps because the player has it) cannot stand in.
    std::uint64_t value{};
    for (std::size_t i = 0; i <= std::size(kGarages); ++i) {
        const auto item = i ? garage_item(kGarages[i - 1]) : stand_in();
        if (!item) continue;
        std::uint64_t arguments[]{item, second};
        Call garage{arguments, call->result, call->count};
        value = original(CostCount, &garage);
        if (!static_cast<std::uint32_t>(*call->result)) continue;
        g_stand_in.store(item);
        return value;
    }
    *call->result = 0;
    return value;
}

// A cost: type, a number, array of {item, amount}, array of hashes.
void set_price(void* cost, std::int32_t price) {
    void* const parts = at<void*>(cost, 0x10);
    if (!parts || at<std::uint32_t>(parts, kArrayElementSize) != 8) return;
    const auto count = std::clamp(at<std::int32_t>(parts, kArrayCount), 0, 16);
    for (std::int32_t i = 0; i < count; ++i)
        if (at<std::uint32_t>(parts, kArrayElements + i * 8) == kCash)
            at<std::int32_t>(parts, kArrayElements + i * 8 + 4) = price;
}

template <Hook hook, std::size_t argument_count, std::size_t output>
std::uint64_t on_cost(Call* call) {
    const Active active;
    const int good = asked_item(call);
    if constexpr (hook != CostTable) remember(good);
    if (good < 0) return original(hook, call);
    std::uint64_t arguments[argument_count];
    std::copy_n(call->arguments, argument_count, arguments);
    arguments[0] = stand_in();
    auto* const target = reinterpret_cast<void*>(arguments[output]);
    Call garage{arguments, call->result, call->count};
    const script_lock::Hold lock(g_base);
    const auto value = original(hook, &garage);
    const bool priced = careful("a price", [&] {
        if (!static_cast<std::uint8_t>(*call->result) || !target) return;
        const auto price = goods()[good].entry->price;
        if constexpr (hook != CostTable) {
            set_price(target, price);
        } else if (void* const costs = at<void*>(target); costs && at<std::uint32_t>(costs, kArrayElementSize) == 0x20) {
            const auto count = std::clamp(at<std::int32_t>(costs, kArrayCount), 0, 16);
            for (std::int32_t i = 0; i < count; ++i) set_price(&at<std::uint8_t>(costs, kArrayElements + i * 0x20), price);
        }
    });
    if (!priced) *call->result = 0;
    return value;
}

// ---- Buying -------------------------------------------------------------------------------------------------------

int good_in_record(const std::uint64_t record) {
    int good{-1};
    careful("a purchase", [&] {
        if (record) good = property_catalog::find_item(at<std::uint32_t>(reinterpret_cast<void*>(record), 0x14));
    });
    return good;
}

std::uint64_t on_check(Call* call) {
    const Active active;
    if (call->count >= 0 && g_answering.load(std::memory_order_acquire)) {
        std::uint64_t record{};
        auto* const records = reinterpret_cast<void*>(call->arguments[1]);
        careful("a purchase", [&] {
            if (records && at<std::int32_t>(records, kArrayCount) == 1) record = at<std::uint64_t>(records, kArrayElements);
        });
        if (good_in_record(record) >= 0) {
            *call->result = 0;
            return 0;
        }
    }
    return original(Check, call);
}

std::uint64_t on_submit(Call* call) {
    const Active active;
    const int good = call->count >= 0 && g_answering.load(std::memory_order_acquire) ?
        good_in_record(call->arguments[1]) : -1;
    if (good < 0) return original(Submit, call);
    auto transaction = *reinterpret_cast<const std::int32_t*>(g_base + kNoTransaction);
    std::uint32_t paid{};
    if (property_shop::purchase(good, true, paid) == player_progress::Spend::Paid)
        transaction = static_cast<std::int32_t>(paid);
    *call->result = static_cast<std::uint64_t>(static_cast<std::int64_t>(transaction));
    return 0;
}

// ---- Texts --------------------------------------------------------------------------------------------------------

// The only value of a text, when it is a whole number.
bool whole_number(void* values, std::int32_t& number) {
    bool whole{};
    careful("a text", [&] {
        if (!values || at<std::int32_t>(values, kArrayCount) != 1) return;
        void* const boxed = at<void*>(values, kArrayElements);
        void* const type = boxed ? at<void*>(boxed) : nullptr;
        if (!type || at<std::uint32_t>(type, 0x1C) != 0x8000000B) return;
        number = at<std::int32_t>(boxed, 0x08);
        whole = true;
    });
    return whole;
}

std::uint64_t on_format(Call* call) {
    const Active active;
    if (call->count < 0 || !g_answering.load(std::memory_order_acquire)) return original(Format, call);
    const auto label = static_cast<std::uint32_t>(call->arguments[1]);
    std::int32_t number{};
    if (label == kNoPriceText) {
        g_shown_price.store(-1, std::memory_order_relaxed);
    } else if (label == kPriceText) {
        if (whole_number(reinterpret_cast<void*>(call->arguments[2]), number))
            g_shown_price.store(number, std::memory_order_relaxed);
    } else if (label == kSpacesText && whole_number(reinterpret_cast<void*>(call->arguments[2]), number) && !number) {
        // No garage of the game has 0 spaces.
        const auto price = g_shown_price.load(std::memory_order_relaxed);
        const int good = price ? property_catalog::find_price(price) : g_asked.load(std::memory_order_relaxed);
        std::uint64_t arguments[]{call->arguments[0],
            good >= 0 ? property_catalog::category_label(goods()[good].entry->category) : property_catalog::neutral_label, 0};
        Call category{arguments, call->result, call->count};
        return original(Format, &category);
    }
    return original(Format, call);
}

// The entries and texts the game gets are never freed: it can still hold one after the trainer has left.
struct TextEntry {
    std::uintptr_t table;
    std::atomic<const char*> text;
};
static_assert(sizeof(TextEntry) == 16);
struct Label {
    std::uint32_t hash;
    TextEntry* entry;
    const char* texts[static_cast<std::size_t>(i18n::Language::Count)];
};
std::vector<Label> g_labels;  // by hash; does not change while the hooks are in
i18n::Language g_shown_language{i18n::Language::Count};  // menu thread

// The game only has a font for Chinese and Japanese when it runs in such a language itself.
constexpr int kSamples = 400;
std::atomic<int> g_sampled{}, g_sampled_cjk{};
void sample(void* entry) {
    if (g_sampled.load(std::memory_order_relaxed) >= kSamples) return;
    bool plain{}, cjk{};
    fault_guard::guarded([&] {
        if (at<std::uintptr_t>(entry) != g_base + kTextTable) return;
        const auto* text = at<const std::uint8_t*>(entry, 8);
        plain = text && *text;
        for (int i = 0; plain && !cjk && i < 64 && text[i]; ++i) cjk = text[i] >= 0xE3 && text[i] <= 0xE9;
    });
    if (cjk) g_sampled_cjk.fetch_add(1, std::memory_order_relaxed);
    if (plain) g_sampled.fetch_add(1, std::memory_order_relaxed);
}

void* on_text(void* file, std::uint32_t label, std::uint64_t exact, void* reference) {
    const Active active;
    void* const entry = reinterpret_cast<FindText>(g_originals[Texts].load(std::memory_order_acquire))(
        file, label, exact, reference);
    if (entry) {
        sample(entry);
        return entry;
    }
    const auto own = std::lower_bound(g_labels.begin(), g_labels.end(), label,
        [](const Label& known, std::uint32_t hash) { return known.hash < hash; });
    return own != g_labels.end() && own->hash == label ? own->entry : nullptr;
}

i18n::Language phone_language() {
    const auto language = g_language.load();
    if (language == i18n::Language::Arabic) return i18n::Language::English;  // The game does not join its letters.
    if (language != i18n::Language::Japanese && language != i18n::Language::SimplifiedChinese) return language;
    return g_sampled_cjk.load() > kSamples / 4 ? language : i18n::Language::English;
}

const char* keep(const std::string& text) {
    auto* const copy = static_cast<char*>(HeapAlloc(GetProcessHeap(), 0, text.size() + 1));
    if (copy) std::memcpy(copy, text.c_str(), text.size() + 1);
    return copy ? copy : "";
}

void show_texts(i18n::Language language) {
    if (std::exchange(g_shown_language, language) == language) return;
    using i18n::Text;
    constexpr Text categories[]{Text::ShopHomes, Text::ShopBusinesses, Text::ShopBoats, Text::ShopCars, Text::ShopBikes,
        Text::ShopAircraft};
    constexpr Text descriptions[]{Text::ShopHomeAbout, Text::ShopBusinessAbout, Text::ShopBoatAbout, Text::ShopCarAbout,
        Text::ShopBikeAbout, Text::ShopAircraftAbout};
    static_assert(std::size(categories) == property_catalog::category_count &&
        std::size(descriptions) == property_catalog::category_count);
    const auto show = [language](std::uint32_t hash, const std::string& text) {
        const auto label = std::lower_bound(g_labels.begin(), g_labels.end(), hash,
            [](const Label& known, std::uint32_t value) { return known.hash < value; });
        auto& kept = label->texts[static_cast<std::size_t>(language)];
        if (!kept) kept = keep(text);
        label->entry->text.store(kept, std::memory_order_release);
    };
    const auto all = goods();
    for (std::size_t i = 0; i < all.size(); ++i) {
        const auto& entry = *all[i].entry;
        auto name = property_shop::name(i, language);
        if (!entry.position && entry.area)
            name += i18n::utf8(language, property_catalog::phone_position(entry) ? Text::ShopAreaMap : Text::ShopNoMap);
        show(all[i].label, name);
    }
    for (std::size_t i = 0; i < property_catalog::category_count; ++i) {
        const auto category = static_cast<property_catalog::Category>(i);
        show(property_catalog::category_label(category), i18n::utf8(language, categories[i]));
        show(property_catalog::description_label(category), i18n::utf8(language, descriptions[i]));
    }
    show(property_catalog::neutral_label, "gta6trainer");
}

bool make_labels() {
    if (!g_labels.empty()) return true;
    std::vector<Label> labels;
    for (const auto& good : goods()) labels.push_back({good.label});
    for (std::size_t i = 0; i < property_catalog::category_count; ++i) {
        labels.push_back({property_catalog::category_label(static_cast<property_catalog::Category>(i))});
        labels.push_back({property_catalog::description_label(static_cast<property_catalog::Category>(i))});
    }
    labels.push_back({property_catalog::neutral_label});
    std::sort(labels.begin(), labels.end(), [](const Label& a, const Label& b) { return a.hash < b.hash; });
    void* const memory = HeapAlloc(GetProcessHeap(), 0, labels.size() * sizeof(TextEntry));
    if (!memory) return false;
    auto* entry = static_cast<TextEntry*>(memory);
    for (auto& label : labels) label.entry = new (entry++) TextEntry{g_base + kTextTable, ""};
    g_labels = std::move(labels);
    return true;
}

// ---- Hooks --------------------------------------------------------------------------------------------------------

bool matches(const Code& code) {
    std::uint8_t now[sizeof(code.bytes)]{};
    SIZE_T length{};
    if (ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(g_base + code.rva), now, sizeof(now),
            &length) && length == sizeof(now)) {
        // Two others hook the text lookup with a jump over its first 5 bytes: Tequila in its native build, and
        // ViceHook, Kerosene's loader (0.33), for the texts of its plugins. MinHook moves the jump into the
        // trampoline, so our detour comes first and then theirs. Nobody else's jump is accepted.
        const bool jump = &code == &kHandlers[Texts] && now[0] == 0xE9;
        const bool vicehook = jump && foreign_hook::leads_to(reinterpret_cast<const void*>(g_base + code.rva), L"ViceHook.dll");
        const std::size_t skip = vicehook || (jump && game_image::is_native_build(
            game_image::size_at(GetCurrentProcess(), reinterpret_cast<const void*>(g_base)))) ? 5 : 0;
        if (std::memcmp(now + skip, code.bytes + skip, sizeof(now) - skip) == 0) {
            if (vicehook) gta6master_log::write("Phone shop: ViceHook is on the text lookup too; its hook runs after ours.");
            return true;
        }
    }
    char line[96]{};
    sprintf_s(line, "Phone shop is off: the game code at RVA %08X is not the expected one.", code.rva);
    gta6master_log::write(line);
    return false;
}

// `mov rdx, r12; jmp target`: gives a detour the place in the script the question comes from.
void* with_question(std::uint8_t* code, void* target) {
    constexpr std::uint8_t start[]{0x4C, 0x89, 0xE2, 0xFF, 0x25, 0x00, 0x00, 0x00, 0x00};
    std::memcpy(code, start, sizeof(start));
    std::memcpy(code + sizeof(start), &target, sizeof(target));
    return code;
}

void* target(std::size_t hook) { return reinterpret_cast<void*>(g_base + kHandlers[hook].rva); }

bool remove() {
    if (!g_installed) return true;
    g_answering.store(false);
    for (std::size_t i = 0; i < hook_count; ++i) MH_QueueDisableHook(target(i));
    if (MH_ApplyQueued() != MH_OK) return false;
    // A thread may be about to enter or leave one.
    for (int idle = 0, tries = 0; idle < 5; ++tries) {
        if (tries > 100) return false;
        idle = g_active.load(std::memory_order_acquire) == 0 ? idle + 1 : 0;
        Sleep(10);
    }
    for (std::size_t i = 0; i < hook_count; ++i) {
        const auto status = MH_RemoveHook(target(i));
        if (status != MH_OK && status != MH_ERROR_NOT_CREATED) return false;
    }
    VirtualFree(g_code, 0, MEM_RELEASE);
    g_code = nullptr;
    g_installed = false;
    gta6master_log::write("Phone shop: the app is the game's own again.");
    return true;
}

bool install() {
    g_base = native_invoker::game_image_base();
    if (!g_base) return false;
    for (const auto& code : kHandlers)
        if (!matches(code)) return false;
    if (!matches(kNewArray) || !matches(kDefinition)) return false;
    std::uintptr_t destructor{};
    if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(g_base + kTextTable), &destructor,
            sizeof(destructor), nullptr) || destructor != g_base + kTextDestructor) {
        gta6master_log::write("Phone shop is off: the game's texts are not the expected ones.");
        return false;
    }
    if (!make_labels()) return false;
    show_texts(phone_language());

    auto* const code = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!code) return false;
    void* const on_list_code = with_question(code, reinterpret_cast<void*>(&on_list));
    void* const on_owned_code = with_question(code + 32, reinterpret_cast<void*>(&on_owned));
    DWORD before{};
    if (!VirtualProtect(code, 64, PAGE_EXECUTE_READ, &before)) {
        VirtualFree(code, 0, MEM_RELEASE);
        return false;
    }
    FlushInstructionCache(GetCurrentProcess(), code, 64);
    g_code = code;
    void* const detours[hook_count]{
        on_list_code, on_owned_code,
        reinterpret_cast<void*>(&on_key), reinterpret_cast<void*>(&on_listing), reinterpret_cast<void*>(&on_yes<Valid>),
        reinterpret_cast<void*>(&on_cost_count), reinterpret_cast<void*>(&on_cost<Cost, 5, 2>),
        reinterpret_cast<void*>(&on_cost<CostShown, 6, 2>), reinterpret_cast<void*>(&on_yes<Allowed>),
        reinterpret_cast<void*>(&on_yes<Buyable>), reinterpret_cast<void*>(&on_cost<CostTable, 3, 1>),
        reinterpret_cast<void*>(&on_check), reinterpret_cast<void*>(&on_submit), reinterpret_cast<void*>(&on_format),
        reinterpret_cast<void*>(&on_map_position), reinterpret_cast<void*>(&on_text),
    };
    g_stand_in.store(0);
    remember(-1);
    g_installed = true;
    MH_STATUS status = MH_OK;
    for (std::size_t i = 0; i < hook_count && status == MH_OK; ++i) {
        void* original_code{};
        status = MH_CreateHook(target(i), detours[i], &original_code);
        g_originals[i].store(original_code, std::memory_order_release);
        if (status == MH_OK) status = MH_QueueEnableHook(target(i));
    }
    if (status == MH_OK) status = MH_ApplyQueued();
    if (status != MH_OK) {
        gta6master_log::write(std::string("Phone shop hooks failed: ") + MH_StatusToString(status));
        remove();
        return false;
    }
    g_answering.store(true, std::memory_order_release);
    gta6master_log::write("Phone shop: enabled with up to " + std::to_string(property_catalog::phone_page_size) +
        " extra offers per page.");
    return true;
}

} // namespace

bool available() noexcept { return native_invoker::ready() && !g_refused.load() && property_shop::available(); }
bool enabled() noexcept { return g_wanted.load(); }
bool set_enabled(bool enabled) noexcept {
    if (enabled && !available()) return false;
    g_wanted.store(enabled);
    return true;
}
void set_page(int filter, int page) noexcept { g_selection.store(Selection{filter, page}); }
void set_language(i18n::Language language) noexcept { g_language.store(language); }

bool sync() {
    // Not answering while installed: an earlier removal did not finish, and must before they can go in again.
    if (g_installed && (!g_wanted.load() || !g_answering.load())) {
        if (!remove()) return true;  // Tried again on the next loop; the hooks answer nothing meanwhile.
    }
    if (g_faulted.load() && g_wanted.exchange(false)) {
        g_refused.store(true);
        return false;
    }
    if (g_wanted.load() && !g_installed && !install()) {
        g_wanted.store(false);
        g_refused.store(true);
        return false;
    }
    if (g_installed) show_texts(phone_language());
    return true;
}

bool shutdown() {
    g_wanted.store(false);
    return remove();
}

} // namespace phone_shop
