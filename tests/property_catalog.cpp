#include "property_book.hpp"
#include "property_catalog.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <set>
#include <string>
#include <string_view>
#include <utility>

namespace {

int failures{};
#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); ++failures; } } while (false)

struct Vehicle { std::uint64_t key; const char* id; const char* name; int category; };
constexpr Vehicle kVehicles[]{
#include "vehicle_catalog.inc"
};

// Every property the game itself has; ours must never answer for one of them.
constexpr std::uint32_t kGameProperties[]{0x05ED16A9, 0x0C91DAF5, 0x0F5C8469, 0x1A31C7F5, 0x23901020, 0x25DAB739,
    0x299521C5, 0x33D5374F, 0x42185437, 0x48312F2F, 0x4FDF20E8, 0x5EEBE2FE, 0x614FD9E8, 0x667C948F, 0x6EDEA84D,
    0x70DDCD20, 0x85091AD9, 0x95D1720A, 0x9BA1AEFE, 0x9EB155FE, 0xB1D2DF11, 0xC00677C7, 0xD831FCBC, 0xDB6118B4,
    0xE8E19F36, 0xF4B14CD5, 0xF9A969E8, 0x7770CB25};

bool near(double a, double b) { return std::abs(a - b) < 0.01; }

void hashes() {
    using namespace property_catalog;
    CHECK(joaat("") == 0);
    CHECK(joaat("a") == 0xCA2E9442);
    CHECK(joaat("ADDER") == joaat("adder"));
    CHECK(joaat("adder") == 0xB779A091);
    // From the game: a vehicle model, pictures (15, 23, 24 letters and more) and regions.
    CHECK(name_key("buffalo") == 0x4A107770FE63D53A);
    CHECK(name_key("BUFFALO") == 0x4A107770FE63D53A);
    CHECK(name_key("region_capri") == 0x7DD2C970D6A88D86);
    CHECK(name_key("region_port_gellhorn") == 0xC110EFD8ACEC2980);
    CHECK(name_key("grid_sml_l_ch1_bil_house") == 0x9E3449EFAC6DE0BF);
    CHECK(name_key("grid_sml_l_ch2_bil_motel") == 0x0ED238E6C36C0D5B);
    CHECK(name_key("grid_sml_l_ch4_mny_hotel") == 0x0498CA574883376C);
}

void catalog() {
    using namespace property_catalog;
    const auto all = goods();
    CHECK(!all.empty() && all.size() <= max_goods);
    std::set<std::string> ids;
    std::set<std::string> locations;
    std::set<std::uint32_t> used(std::begin(kGameProperties), std::end(kGameProperties));
    std::set<std::int32_t> prices;
    const auto fresh = [&](std::uint32_t hash) { return hash != 0 && used.insert(hash).second; };
    std::size_t counts[category_count]{};
    for (std::size_t i = 0; i < all.size(); ++i) {
        const auto& good = all[i];
        const auto& entry = *good.entry;
        const int index = static_cast<int>(i);
        const std::string_view id = entry.id;
        CHECK(!id.empty() && id.find_first_of(" \t\r\n") == id.npos);
        CHECK(ids.insert(entry.id).second);
        CHECK(fresh(good.property));
        CHECK(fresh(good.item));
        CHECK(fresh(good.label));
        CHECK(entry.price > 0 && prices.insert(entry.price).second);  // the phone finds a good by its price
        CHECK(find_id(id) == index && find_property(good.property) == index && find_item(good.item) == index &&
            find_price(entry.price) == index);
        CHECK(good.image_count > 0 && good.images[0] != 0);
        ++counts[static_cast<std::size_t>(entry.category)];
        if (entry.game_group) {
            CHECK(entry.position && locations.insert(entry.game_group).second);
            CHECK(i == 0 || all[i - 1].entry->game_group);
        }
        if (i && !!all[i - 1].entry->game_group == !!entry.game_group) {
            const auto& before = *all[i - 1].entry;
            CHECK(before.category < entry.category ||
                (before.category == entry.category && before.price < entry.price));
        }
        const bool place = entry.category == Category::Home || entry.category == Category::Business;
        CHECK(place == (entry.kind != Kind::Vehicle));
        CHECK(place == (good.model == 0));
        CHECK(place == entry.position.has_value());
        CHECK(place == (hourly_income(entry, entry.price) > 0.0));
        CHECK(resale(entry.price) < entry.price);
        if (!place) {
            bool known = false;
            for (const auto& vehicle : kVehicles) known |= vehicle.key == good.model && id == vehicle.id;
            if (!known) std::fprintf(stderr, "unknown vehicle: %s\n", entry.id);
            CHECK(known);
        }
    }
    CHECK(locations.size() == 14);
    CHECK(locations.count("property_jason_safehouse") && locations.count("property_hamlet_garage_tw2_15"));
    for (std::size_t i = 0; i < category_count; ++i) {
        CHECK(counts[i] > 0);
        CHECK(fresh(category_label(static_cast<Category>(i))));
        CHECK(fresh(description_label(static_cast<Category>(i))));
    }
    CHECK(fresh(neutral_label));
    CHECK(find_id("nothing") == -1 && find_property(0x0F5C8469) == -1 && find_item(0) == -1 && find_price(0) == -1);
}

void book() {
    using namespace property_book;
    AutoCollect timer;
    CHECK(!timer.due(600000));
    timer.enable(true, 12000);
    CHECK(!timer.due(311999));
    CHECK(timer.due(312000));
    timer.retry(312000);
    CHECK(!timer.due(312999) && timer.due(313000));
    timer.enable(true, 313000);
    CHECK(!timer.due(612999) && timer.due(613000));
    timer.enable(false, 613000);
    CHECK(!timer.due(999999));
    const auto all = property_catalog::goods();
    const auto& home = *all[0].entry;
    const property_catalog::Entry* boat{};
    for (const auto& good : all) if (good.entry->category == property_catalog::Category::Boat) boat = good.entry;
    CHECK(boat != nullptr);
    if (!boat) return;

    Book book;
    book.safe = 1234.56;
    book.deeds.push_back({home.id, home.price, Address{-1234.567f, 0.1f, 33.25f, -3.1415927f}});
    book.deeds.push_back({boat->id, 7'000'000'000LL});
    book.unknown.push_back("garden 5 roses");
    const auto text = serialize(book);
    Book copy;
    CHECK(parse(text, copy));
    CHECK(copy.deeds.size() == 2 && near(copy.safe, 1234.56));
    const auto* const deed = std::as_const(copy).find(home.id);
    CHECK(deed && deed->price == home.price && deed->address);
    if (deed && deed->address)
        CHECK(deed->address->x == -1234.567f && deed->address->y == 0.1f && deed->address->z == 33.25f &&
            deed->address->heading == -3.1415927f);
    const auto* const other = std::as_const(copy).find(boat->id);
    CHECK(other && other->price == 7'000'000'000LL && !other->address);
    CHECK(copy.unknown == book.unknown);
    CHECK(serialize(copy) == text);

    // As an editor may leave it.
    CHECK(parse("\xEF\xBB\xBFGTAVI_MASTER_PROPERTIES 1\r\nsafe 10\r\n\r\nown " + std::string(home.id) + " 5\r\n", copy));
    CHECK(copy.deeds.size() == 1 && copy.safe == 10.0 && copy.unknown.empty());
    // Not such a file: the book stays as it was.
    CHECK(!parse("", copy) && !parse("GTAVI_MASTER_PROPERTIES 2\nsafe 1\n", copy) && !parse("safe 1\n", copy));
    CHECK(copy.deeds.size() == 1 && copy.safe == 10.0);
    // Damaged and repeated lines are kept, not used.
    const std::string own = "own " + std::string(home.id);
    CHECK(parse("GTAVI_MASTER_PROPERTIES 1\nsafe -5\nsafe nan\n" + own + " 5 1 2\n" + own + " x\n" + own + " 6\n" + own +
        " 7\n", copy));
    CHECK(copy.deeds.size() == 1 && copy.deeds[0].price == 6 && copy.safe == 0.0 && copy.unknown.size() == 5);

    // A home earns, a boat does not, and the safe holds five hours.
    Book rich;
    rich.deeds.push_back({boat->id, boat->price});
    CHECK(hourly_income(rich) == 0.0);
    earn(rich, 3600.0);
    CHECK(rich.safe == 0.0);
    rich.deeds.push_back({home.id, home.price});
    const double hourly = hourly_income(rich);
    CHECK(hourly > 0.0 && near(hourly, property_catalog::hourly_income(home, home.price)));
    earn(rich, 1800.0);
    CHECK(near(rich.safe, hourly / 2.0));
    earn(rich, 360000.0);
    CHECK(near(rich.safe, hourly * safe_hours));
    rich.safe = hourly * 100.0;  // the money of a sale
    earn(rich, 3600.0);
    CHECK(near(rich.safe, hourly * 100.0));
}

void phone_pages() {
    using namespace property_catalog;
    for (int filter = 0; filter <= static_cast<int>(category_count); ++filter) {
        std::vector<std::uint32_t> expected, actual;
        for (const auto& good : goods())
            if (!filter || static_cast<int>(good.entry->category) + 1 == filter)
                expected.push_back(good.property);
        const int pages = phone_page(filter, 1).pages;
        CHECK(phone_page(filter, 0).count == 0);
        CHECK(phone_page(filter, pages + 1).count == 0);
        for (int number = 1; number <= pages; ++number) {
            const auto page = phone_page(filter, number);
            CHECK(page.pages == pages);
            CHECK(page.count > 0 && page.count <= 8);
            if (number < pages) CHECK(page.count == phone_page_size);
            actual.insert(actual.end(), page.properties.begin(), page.properties.begin() + page.count);
        }
        CHECK(actual == expected);
    }
    const auto bought = [](std::size_t index) { return std::string_view(goods()[index].entry->id) == "house_hamlet"; };
    std::uint32_t owned[max_goods]{};
    CHECK(phone_owned(owned, bought) == 1);
    const auto homes = phone_page(1, 1);
    int matches = 0;
    for (std::size_t i = 0; i < homes.count; ++i)
        if (homes.properties[i] == owned[0]) ++matches;
    CHECK(matches == 1);
    CHECK(phone_owned(owned, [](std::size_t) { return false; }) == 0);
    CHECK(phone_owned(owned, [](std::size_t) { return true; }) == goods().size());
    for (std::size_t i = 0; i < goods().size(); ++i) CHECK(owned[i] == goods()[i].property);
    for (const auto& good : goods()) {
        const auto& entry = *good.entry;
        const auto point = phone_position(entry);
        if (entry.position) CHECK(point && point->x == entry.position->x && point->y == entry.position->y &&
            point->z == entry.position->z);
        if (good.model) CHECK(!point);
        // A place chosen for the shop has an address of its own, but is none of the game's properties.
        if (std::string_view(entry.id) == "house_hamlet")
            CHECK(!entry.game_group && point && point->x == -2664.0f && point->y == -3239.0f);
    }
}

} // namespace

int main() {
    hashes();
    catalog();
    phone_pages();
    book();
    if (failures) return std::fprintf(stderr, "%d failed\n", failures), 1;
    std::puts("property catalog and book: OK");
}
