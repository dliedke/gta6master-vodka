#include "body_controls.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <vector>

using namespace body_controls;

namespace {

int failures{};
#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); ++failures; } } while (false)

constexpr std::uint32_t body_type = 0x2DEEFADD, chest_fat = 0xFBC18785, chest_thin = 0x47164EB7,
    chest_muscle = 0xF8CA1901, belly_fat = 0xEFC858C0, neck_fat = 0x334633C1, neck_muscle = 0x97D111CF;
constexpr std::uint32_t other = 0x12345678;

// A store laid out like the game's: the list of controls, their number, and the values by slot.
struct Store {
    struct Entry { std::uint32_t id, type; std::uint16_t unknown, slot; };
    std::vector<Entry> list;
    std::vector<float> values;
    alignas(8) unsigned char raw[0x80]{};

    void add(std::uint32_t id, float value, std::uint32_t type = body_type) {
        // The slots run the other way round, so mixing up the place in the list and the slot shows.
        list.push_back({id, type, 0xFFFF, static_cast<std::uint16_t>(63 - list.size())});
        values.resize(64);
        values[list.back().slot] = value;
    }
    std::uintptr_t address() {
        put(0x20, list.data());
        put(0x50, static_cast<std::uint32_t>(list.size()));
        put(0x68, values.data());
        return reinterpret_cast<std::uintptr_t>(raw);
    }
    float& value(std::uint32_t id, std::uint32_t type = body_type) {
        for (const auto& entry : list) if (entry.id == id && entry.type == type) return values[entry.slot];
        static float none;
        return none = NAN;
    }
    template<typename T> void put(std::size_t offset, T data) { std::memcpy(raw + offset, &data, sizeof(data)); }
};

Store* current{};
std::map<std::uint32_t, int> sets;
void set(std::uintptr_t store, std::uint32_t id, float value) {
    CHECK(store == reinterpret_cast<std::uintptr_t>(current->raw));
    current->value(id) = value;
    ++sets[id];
}
bool near(float a, float b) { return std::fabs(a - b) < 1e-3f; }

Store body() {
    Store store;
    store.add(other, 0.7f);
    store.add(chest_fat, 9.0f, 0x1111);  // the same id with another type is not a body control
    store.add(chest_fat, 0.2f);
    store.add(chest_thin, 0.0f);
    store.add(chest_muscle, 0.4f);
    return store;
}

void shapes_and_restores() {
    auto store = body();
    current = &store;
    sets.clear();
    Holder holder;
    CHECK(holder.hold(store.address(), {50, 0}, set, 0));
    CHECK(near(store.value(chest_fat), 0.95f) && near(store.value(chest_thin), 0.0f));
    CHECK(near(store.value(chest_muscle), 0.4f) && sets.count(chest_muscle) == 0);  // muscle at 0% isn't touched
    CHECK(near(store.value(other), 0.7f) && near(store.value(chest_fat, 0x1111), 9.0f));
    CHECK(holder.holding() && holder.known() == 3);
    const auto before = sets;
    CHECK(holder.hold(store.address(), {50, 0}, set, 10) && sets == before);  // nothing to do: nothing is written
    CHECK(holder.held() == 2 && holder.let_go() == 0);

    // Thinner goes through the other control. Muscle has one for both.
    CHECK(holder.hold(store.address(), {-40, -30}, set, 20));
    CHECK(near(store.value(chest_fat), 0.2f) && near(store.value(chest_thin), 0.4f));
    CHECK(near(store.value(chest_muscle), 0.25f));
    // The ends are kept, and both at the top share the room the arms leave.
    CHECK(holder.hold(store.address(), {900, 150}, set, 30));
    CHECK(near(store.value(chest_fat), 0.7f) && near(store.value(chest_thin), 0.0f) && near(store.value(chest_muscle), 0.9f));
    // Muscle back at 0% while fat stays.
    CHECK(holder.hold(store.address(), {10, 0}, set, 40));
    CHECK(near(store.value(chest_fat), 0.35f) && near(store.value(chest_muscle), 0.4f));

    CHECK(holder.restore(store.address(), set));
    CHECK(near(store.value(chest_fat), 0.2f) && near(store.value(chest_thin), 0.0f) && near(store.value(chest_muscle), 0.4f));
    CHECK(!holder.holding() && holder.known() == 0);
}

// The arms don't move out of the way of a wide body, so fat and muscle don't add up where they hang.
void leaves_room_for_the_arms() {
    Store store;
    for (const auto id : {chest_fat, chest_thin, chest_muscle, neck_fat, neck_muscle}) store.add(id, 0.0f);
    current = &store;
    Holder holder;
    const auto chest = [&] { return store.value(chest_fat) + store.value(chest_muscle); };
    CHECK(holder.hold(store.address(), {100, 100}, set, 0));
    CHECK(near(store.value(chest_fat), 0.5f) && near(store.value(chest_muscle), 0.5f));
    CHECK(near(store.value(neck_fat), 1.5f) && near(store.value(neck_muscle), 1.5f));  // no arm there
    CHECK(holder.hold(store.address(), {100, 50}, set, 10));
    CHECK(near(chest(), 1.0f) && near(store.value(chest_fat), 2.0f * store.value(chest_muscle)));
    CHECK(holder.hold(store.address(), {30, 30}, set, 20));  // enough room: nothing is taken away
    CHECK(near(store.value(chest_fat), 0.45f) && near(store.value(chest_muscle), 0.45f));
    // Less of one makes room for the other, up to its end.
    CHECK(holder.hold(store.address(), {100, -100}, set, 30));
    CHECK(near(store.value(chest_fat), 1.5f) && near(store.value(chest_muscle), -0.5f));
    CHECK(holder.hold(store.address(), {-100, 100}, set, 40));
    CHECK(near(store.value(chest_fat), 0.0f) && near(store.value(chest_thin), 1.0f) && near(store.value(chest_muscle), 1.5f));
    // Moving a slider up never makes the body narrower.
    float before = 0.0f;
    for (int percent = 0; percent <= 100; percent += 5) {
        CHECK(holder.hold(store.address(), {percent, 60}, set, 100 + static_cast<std::uint64_t>(percent)));
        CHECK(chest() >= before - 1e-3f && chest() <= 1.0f + 1e-3f);
        before = chest();
    }
}

void holds_against_the_game() {
    auto store = body();
    current = &store;
    Holder holder;
    const Shape shape{50, 0};
    // Now and then the game puts its own value back: always corrected.
    for (int i = 0; i < 200; ++i) {
        store.value(chest_fat) = 0.2f;
        CHECK(holder.hold(store.address(), shape, set, static_cast<std::uint64_t>(i) * 1000));
        CHECK(near(store.value(chest_fat), 0.95f));
    }
    CHECK(holder.let_go() == 0);
    // Every frame: an animation has it, and it's left alone after a while.
    int corrected = 0;
    for (int i = 0; i < 120; ++i) {
        store.value(chest_fat) = 0.2f;
        holder.hold(store.address(), shape, set, 1000000 + static_cast<std::uint64_t>(i) * 16);
        corrected += near(store.value(chest_fat), 0.95f);
    }
    CHECK(corrected > 0 && corrected < 60 && holder.let_go() == 1);
    // A new shape tries again.
    CHECK(holder.hold(store.address(), {60, 0}, set, 1010000) && near(store.value(chest_fat), 1.1f) && holder.let_go() == 0);
}

void keeps_the_own_body_across_a_new_one() {
    auto store = body();
    current = &store;
    Holder holder;
    CHECK(holder.hold(store.address(), {50, 0}, set, 0));
    // The new body starts from what was written to the old one: it must not get fatter each time.
    auto rebuilt = store;
    rebuilt.values = store.values;
    current = &rebuilt;
    holder.new_body();
    CHECK(!holder.holding());
    CHECK(holder.hold(rebuilt.address(), {50, 0}, set, 100) && near(rebuilt.value(chest_fat), 0.95f));
    CHECK(holder.restore(rebuilt.address(), set) && near(rebuilt.value(chest_fat), 0.2f));
}

void waits_for_the_values() {
    Store empty;
    empty.values.resize(64);
    current = &empty;
    Holder holder;
    CHECK(!holder.hold(0, {50, 0}, set, 0));
    CHECK(!holder.hold(empty.address(), {50, 0}, set, 0));
    auto store = body();
    store.address();
    store.put(0x68, std::uintptr_t{});  // no values yet
    current = &store;
    CHECK(!holder.hold(reinterpret_cast<std::uintptr_t>(store.raw), {50, 0}, set, 0));
    CHECK(near(store.value(chest_fat), 0.2f) && holder.known() == 0);
    CHECK(holder.hold(store.address(), {50, 0}, set, 0) && holder.holding());
    store.put(0x68, std::uintptr_t{});
    CHECK(!holder.restore(reinterpret_cast<std::uintptr_t>(store.raw), set) && holder.holding());  // and tried again later
    CHECK(holder.restore(store.address(), set) && near(store.value(chest_fat), 0.2f));
    // A value that is no number is not taken as the character's own.
    auto broken = body();
    broken.value(chest_fat) = NAN;
    current = &broken;
    CHECK(holder.hold(broken.address(), {50, 0}, set, 0) && std::isnan(broken.value(chest_fat)));
}

void finds_the_store() {
    // entity -> component (type 3) -> +8 object -> component (type 5) -> +0x18 stores -> index by type 7 -> store
    alignas(8) unsigned char entity[0x200], object[0x200], holder[0x20]{}, animated[0x20]{}, stores[0xE0];
    std::memset(entity, 0x1E, sizeof(entity));
    std::memset(object, 0x1E, sizeof(object));
    std::memset(stores, 0xFF, sizeof(stores));
    const auto put = [](unsigned char* at, std::size_t offset, std::uintptr_t value) { std::memcpy(at + offset, &value, 8); };
    const auto address = [](const unsigned char* at) { return reinterpret_cast<std::uintptr_t>(at); };
    const ComponentTypes types{3, 5, 7};
    CHECK(store_of(0, types) == 0 && store_of(address(entity), types) == 0);
    entity[0x18 + 3 * 6 + 2] = 4;  // the third candidate
    put(entity, 0xA0 + 4 * 8, address(holder));
    put(holder, 8, address(object));
    CHECK(store_of(address(entity), types) == 0);
    object[0x18 + 5 * 6] = 1;
    put(object, 0xA0 + 1 * 8, address(animated));
    CHECK(store_of(address(entity), types) == 0);
    put(animated, 0x18, address(stores));
    CHECK(store_of(address(entity), types) == 0);  // 0xFF: it has none
    stores[0xC0 + 7] = 2;
    put(stores, 0x10 + 2 * 8, 0xABCD0);
    CHECK(store_of(address(entity), types) == 0xABCD0);
}

void lists_every_control_once() {
    std::map<std::uint32_t, int> ids;
    for (const auto& control : controls) {
        ++ids[control.more];
        if (control.less) ++ids[control.less];
        CHECK((control.kind == Kind::Fat) == (control.less != 0));
    }
    CHECK(ids.size() == 12 * 2 + 14 && ids.count(0) == 0 && ids.count(belly_fat) == 1);
}

} // namespace

int main() {
    shapes_and_restores();
    leaves_room_for_the_arms();
    holds_against_the_game();
    keeps_the_own_body_across_a_new_one();
    waits_for_the_values();
    finds_the_store();
    lists_every_control_once();
    if (failures) return 1;
    std::puts("Body controls passed");
}
