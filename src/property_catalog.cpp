#include "property_catalog.hpp"

#include <algorithm>
#include <bit>
#include <cstring>
#include <string>

namespace property_catalog {
namespace {

// Pictures the game has (MurmurHash3 of the name in the comment).
constexpr std::uint64_t kHouse = 0x9E3449EFAC6DE0BF;       // grid_sml_l_ch1_bil_house
constexpr std::uint64_t kMotel = 0x0ED238E6C36C0D5B;       // grid_sml_l_ch2_bil_motel
constexpr std::uint64_t kMotelShop = 0xA6278891BBA5C5A7;   // grid_sml_l_ch2_ft_motel_shop
constexpr std::uint64_t kHotel = 0x0498CA574883376C;       // grid_sml_l_ch4_mny_hotel
constexpr std::uint64_t kClubParty = 0x12EBBF8028C3A263;   // grid_sml_l_ch4_clb_party
constexpr std::uint64_t kClubPromo = 0x1D6637BC06102236;   // grid_sml_l_ch4_clb_promo
constexpr std::uint64_t kPenthouse = 0x6C61D06B9CE41B0E;   // grid_sml_l_ch5_bil_pent
constexpr std::uint64_t kFountain = 0xA19944DEE25B94AA;    // grid_sml_l_photo_fountain
constexpr std::uint64_t kAmbrosia = 0xF93BDC368E73D00C;    // region_<name>, like all below
constexpr std::uint64_t kBayside = 0x598C01ABC1204E97;
constexpr std::uint64_t kCapri = 0x7DD2C970D6A88D86;
constexpr std::uint64_t kCrosstown = 0x13411CA2CA9F7FEC;
constexpr std::uint64_t kDaltonIsland = 0xC9F5F39FB08BC79F;
constexpr std::uint64_t kDecorDistrict = 0x721E80666DD5D217;
constexpr std::uint64_t kDowntown = 0xD01663DE7A76B993;
constexpr std::uint64_t kDraperIsland = 0xEDF0A60BEC9C0876;
constexpr std::uint64_t kGrassrivers = 0x30CB5FD3B1FA8D34;
constexpr std::uint64_t kHamlet = 0x4680EF79851DD782;
constexpr std::uint64_t kKeyLento = 0x607F300491EB0ADE;
constexpr std::uint64_t kOceanBeach = 0xC0E4B3D1A97ED721;
constexpr std::uint64_t kPortGellhorn = 0xC110EFD8ACEC2980;
constexpr std::uint64_t kRockridge = 0xE6B4A88A41F96999;
constexpr std::uint64_t kSalton = 0x03E439F880EB88D0;
constexpr std::uint64_t kStockyard = 0x68F3CA9ECA5734F4;
constexpr std::uint64_t kWashingtonBeach = 0x4372C4347ECCF7C1;
constexpr std::uint64_t kWatsonBay = 0xA7946F7D5A7E876B;
// Photos of the garages the app sells itself, for places of the same sort.
constexpr std::uint64_t kGarageA = 0x1729F5032C433B00;
constexpr std::uint64_t kGarageB = 0xDDF45B31C5617C7B;
constexpr std::uint64_t kGarageC = 0xC857FFE37619E36F;
constexpr std::uint64_t kGarageD = 0x5F3444145AFF521B;
constexpr std::uint64_t kGarageE = 0xCBF4CFF3126590CE;
constexpr std::uint64_t kGarageF = 0x1E3059C5C099B7FC;
constexpr std::uint64_t kGarageG = 0x22A75C24F90195C5;

// Where a place is. With a group, or with the coordinates of one: the game's own property list (its
// safehouses and the garages it does not sell). With a comment: a point on the street or pavement in
// front of a building that fits, found with the place names of gtadb.org (CC BY 4.0) and the map and
// game data of GTAVIMap; its height is that of the things around it, good enough for the ground search.
// The address the player saves wins over all of them.
constexpr Entry kEntries[]{
    {"room_port_gellhorn", Category::Home, 65000, Kind::MotelRoom, "Port Gellhorn", {kMotel, kPortGellhorn},
        Position{-5362.77f, 3483.06f, 67.3f}},
    {"house_grassrivers", Category::Home, 95000, Kind::House, "Grassrivers", {kGrassrivers},
        Position{-3509.0f, -4515.0f, 3.0f}},  // a trailer in Sunrise RV Park
    {"house_ambrosia", Category::Home, 140000, Kind::House, "Ambrosia", {kAmbrosia},
        Position{-2602.0f, 4096.0f, 22.5f}},  // one of the houses by the canal
    {"apartment_crosstown", Category::Home, 180000, Kind::Apartment, "Crosstown", {kCrosstown},
        Position{-466.6f, 1231.9f, 3.8f}},
    {"house_hamlet", Category::Home, 210000, Kind::House, "Hamlet", {kHamlet},
        Position{-2664.0f, -3239.0f, 5.7f}},  // one of the row of houses west of Cicada Ave
    {"apartment_washington_beach", Category::Home, 320000, Kind::Apartment, "Washington Beach", {kWashingtonBeach},
        Position{1824.3f, 2065.3f, 4.5f}},  // The Zaffre
    {"suite_ocean_beach", Category::Home, 450000, Kind::HotelSuite, "Ocean Beach", {kHotel, kOceanBeach},
        Position{1960.5f, 1571.36f, 5.48f}},
    {"apartment_downtown", Category::Home, 620000, Kind::Apartment, "Downtown", {kDowntown},
        Position{-627.0f, -587.0f, 2.5f}},  // bam1 Condominiums
    {"jason_safehouse", Category::Home, 875000, Kind::JasonHome, "", {kHouse},
        Position{-2350.01f, -5536.57f, 7.11f}, "property_jason_safehouse"},
    {"house_key_lento", Category::Home, 780000, Kind::House, "Key Lento", {kKeyLento},
        Position{-2248.0f, -5384.0f, 3.0f}},  // by the canal, north of Peach Palm Dr
    {"house_vice_city", Category::Home, 1200000, Kind::Mansion, "Vice City", {kHouse},
        Position{-610.5f, 739.55f, 3.07f}, "property_stash_bighouse_01"},
    {"penthouse_vice_city", Category::Home, 3500000, Kind::Penthouse, "Vice City", {kPenthouse},
        Position{-28.6f, -939.3f, 9.7f}, "property_bil_penthouse"},
    {"villa_capri", Category::Home, 5500000, Kind::Villa, "Capri", {kCapri},
        Position{-7326.0f, 731.0f, 3.0f}},  // on the bay, at the end of the road
    {"villa_draper_island", Category::Home, 7200000, Kind::Villa, "Draper Island", {kDraperIsland},
        Position{-7030.5f, 4787.0f, 3.0f}},  // the shore: the island is a port and has no villas
    {"villa_dalton_island", Category::Home, 9500000, Kind::Villa, "Dalton Island", {kDaltonIsland},
        Position{1704.0f, -1509.0f, 4.0f}},  // one of the villas in the west

    {"warehouse_port_gellhorn", Category::Business, 260000, Kind::Garage, "Port Gellhorn",
        {kGarageA, kPortGellhorn}, Position{-6626.43f, 3654.51f, 5.42f}, "property_port_gellhorn_garage_tw10_11c"},
    {"workshop_salton", Category::Business, 290000, Kind::Garage, "Salton SS33", {kGarageB, kSalton},
        Position{-1364.96f, -378.16f, 4.17f}, "property_salton_garage_ss33"},
    {"workshop_key_lento", Category::Business, 310000, Kind::Garage, "Key Lento", {kGarageC, kKeyLento},
        Position{-2326.72f, -5702.18f, 4.37f}, "property_key_lento_garage_ky_37"},
    {"workshop_crosstown", Category::Business, 340000, Kind::Garage, "Crosstown", {kGarageD, kCrosstown},
        Position{-670.73f, 1385.55f, 3.73f}, "property_crosstown_garage_nm_14"},
    {"warehouse_hamlet", Category::Business, 380000, Kind::Garage, "Hamlet", {kGarageE, kHamlet},
        Position{-2349.46f, -3426.35f, 9.65f}, "property_hamlet_garage_tw2_15"},
    {"garage_salton_ss50", Category::Business, 330000, Kind::Garage, "Salton SS50", {kGarageB, kSalton},
        Position{-1410.8f, -1281.43f, 3.39f}, "property_salton_garage_ss50"},
    {"garage_laperle", Category::Business, 360000, Kind::Garage, "La Perle", {kGarageD},
        Position{-978.27f, 1382.35f, 5.05f}, "property_laperle_garage_sn_16"},
    {"bar_port_gellhorn", Category::Business, 420000, Kind::Bar, "Port Gellhorn", {kPortGellhorn},
        Position{-6351.0f, 3583.5f, 7.6f}},  // Delights
    {"warehouse_stockyard", Category::Business, 650000, Kind::Garage, "Stockyard", {kGarageF, kStockyard},
        Position{-343.35f, 1709.15f, 3.92f}, "property_stockyard_garage"},
    {"workshop_ocean_beach", Category::Business, 720000, Kind::Garage, "Ocean Beach", {kGarageG, kOceanBeach},
        Position{1951.15f, 862.26f, 4.71f}, "property_ocean_beach_garage_sb_05"},
    {"bar_key_lento", Category::Business, 850000, Kind::Bar, "Key Lento", {kKeyLento},
        Position{-2238.0f, -5275.0f, 4.0f}},  // The Rusty Anchor
    {"motel_port_gellhorn", Category::Business, 1400000, Kind::Motel, "Port Gellhorn", {kMotelShop, kPortGellhorn},
        Position{-5362.77f, 3483.06f, 67.3f}, "property_motel_portgellhorn"},
    {"bar_rockridge", Category::Business, 1600000, Kind::Bar, "Rockridge", {kRockridge},
        Position{-1240.0f, 1003.0f, 5.5f}},  // Cornerback Sports Bar & Grill
    {"beach_club_washington_beach", Category::Business, 2100000, Kind::BeachClub, "Washington Beach",
        {kWashingtonBeach, kFountain},
        Position{1985.0f, 1336.0f, 4.5f}},  // Crystal Beach Club
    {"marina_watson_bay", Category::Business, 2400000, Kind::Marina, "Watson Bay", {kWatsonBay},
        Position{-4568.0f, -3311.0f, 4.0f}},  // Royal Bay Marina
    {"nightclub_crosstown", Category::Business, 2600000, Kind::Nightclub, "Crosstown", {kClubPromo, kCrosstown},
        Position{-666.5f, 1237.0f, 2.9f}},  // the club on Miramar Dr
    {"nightclub_decor_district", Category::Business, 3100000, Kind::Nightclub, "Decor District",
        {kClubParty, kDecorDistrict},
        Position{-195.0f, 2046.5f, 2.5f}},  // Vice Noveltease
    {"marina_bayside", Category::Business, 3200000, Kind::Marina, "Bayside", {kBayside},
        Position{-247.5f, 911.0f, 2.5f}},  // the docks east of Gemini Tower
    {"nightclub_downtown", Category::Business, 3900000, Kind::Nightclub, "Downtown", {kClubPromo, kDowntown},
        Position{-661.5f, 494.0f, 4.0f}},  // NINE1NINE
    {"nightclub_ocean_beach", Category::Business, 4800000, Kind::Nightclub, "Ocean Beach", {kClubParty, kOceanBeach},
        Position{1944.5f, 489.5f, 3.7f}},  // The Banana Hole
    {"hotel_ocean_beach", Category::Business, 8500000, Kind::Hotel, "Ocean Beach", {kHotel, kOceanBeach},
        Position{1960.5f, 1571.36f, 5.48f}, "property_hotel_y"},

    {"kayak", Category::Boat, 1500},
    {"flatdeck", Category::Boat, 14000},
    {"seashark", Category::Boat, 18000},
    {"airgator", Category::Boat, 31000},
    {"dinghy", Category::Boat, 38000},
    {"skivvy", Category::Boat, 45000},
    {"pontoon", Category::Boat, 52000},
    {"dibnah", Category::Boat, 68000},
    {"nepa", Category::Boat, 85000},
    {"lurepredator", Category::Boat, 120000},
    {"cretacean", Category::Boat, 145000},
    {"seacab", Category::Boat, 160000},
    {"bombora", Category::Boat, 185000},
    {"squalo", Category::Boat, 220000},
    {"calder", Category::Boat, 265000},
    {"blade500", Category::Boat, 315000},
    {"hemming", Category::Boat, 385000},
    {"speeder700gt", Category::Boat, 455000},
    {"clarion", Category::Boat, 520000},
    {"marquis", Category::Boat, 640000},
    {"rhode", Category::Boat, 790000},
    {"azure", Category::Boat, 950000},
    {"tao", Category::Boat, 1250000},
    {"sedna", Category::Boat, 1650000},
    {"fortune", Category::Boat, 2200000},
    {"torlan", Category::Boat, 2900000},
    {"shasa", Category::Boat, 3800000},
    {"seaenchantress", Category::Boat, 4900000},
    {"yakuruna", Category::Boat, 6000000},

    {"manana", Category::Car, 25000},
    {"futo", Category::Car, 32000},
    {"chino", Category::Car, 39000},
    {"yosemite1500", Category::Car, 46000},
    {"slamvan", Category::Car, 58000},
    {"sultan", Category::Car, 64000},
    {"dominator", Category::Car, 72000},
    {"phoenix", Category::Car, 78000},
    {"elegy", Category::Car, 92000},
    {"cavalcade3", Category::Car, 98000},
    {"buffalo", Category::Car, 105000},
    {"gauntlet4", Category::Car, 118000},
    {"baller2", Category::Car, 125000},
    {"kamacho", Category::Car, 135000},
    {"coquette", Category::Car, 148000},
    {"caracara4x4", Category::Car, 165000},
    {"coquette2", Category::Car, 187000},
    {"hermes", Category::Car, 195000},
    {"dubsta", Category::Car, 212000},
    {"banshee", Category::Car, 240000},
    {"schafter3", Category::Car, 255000},
    {"jubilee", Category::Car, 305000},
    {"toros", Category::Car, 345000},
    {"windsor2", Category::Car, 390000},
    {"paragon", Category::Car, 430000},
    {"neon", Category::Car, 480000},
    {"cheetah2", Category::Car, 540000},
    {"infernus2", Category::Car, 625000},
    {"carbonizzare", Category::Car, 690000},
    {"tempesta", Category::Car, 860000},
    {"vitello", Category::Car, 980000},
    {"zorrusso", Category::Car, 1150000},
    {"furia", Category::Car, 1300000},
    {"emerus", Category::Car, 1450000},
    {"thrax", Category::Car, 1900000},

    {"sanchez", Category::Bike, 9500},
    {"sovereign107", Category::Bike, 24000},
    {"zombieb", Category::Bike, 28000},
    {"double", Category::Bike, 34000},
    {"cliffhanger", Category::Bike, 42000},
    {"lectro", Category::Bike, 55000},
    {"fcr", Category::Bike, 67000},
    {"carbonrs", Category::Bike, 82000},
    {"alvinov1", Category::Bike, 122000},

    {"duster", Category::Aircraft, 150000},
    {"seasparrow", Category::Aircraft, 280000},
    {"mammatus", Category::Aircraft, 355000},
    {"dodo", Category::Aircraft, 490000},
    {"maverick", Category::Aircraft, 775000},
    {"buzzard", Category::Aircraft, 1750000},
    {"supervolito", Category::Aircraft, 2300000},
    {"swift", Category::Aircraft, 2950000},
    {"shamal", Category::Aircraft, 4200000},
    {"volatus", Category::Aircraft, 5300000},
    {"nimbus", Category::Aircraft, 6500000},
    {"lazer", Category::Aircraft, 8000000},
};
static_assert(std::size(kEntries) <= max_goods);

constexpr const char* kCategoryIds[]{"home", "business", "boat", "car", "bike", "aircraft"};
static_assert(std::size(kCategoryIds) == category_count);

std::uint32_t tagged(const char* tag, const char* id) {
    return joaat(std::string("gta6trainer_") + tag + "_" + id);
}

struct Table {
    std::vector<Good> goods;
    std::vector<std::pair<std::uint32_t, int>> properties, items;  // sorted
    std::uint32_t categories[category_count]{}, descriptions[category_count]{};

    Table() {
        for (const auto& entry : kEntries) {
            Good good{&entry, tagged("property", entry.id), tagged("item", entry.id), tagged("name", entry.id)};
            if (entry.kind == Kind::Vehicle) {
                good.model = name_key(entry.id);
                good.images[0] = name_key(std::string("grid_sml_l_veh_") + entry.id);
            } else {
                good.images = entry.images;
            }
            while (good.image_count < good.images.size() && good.images[good.image_count]) ++good.image_count;
            goods.push_back(good);
        }
        std::stable_sort(goods.begin(), goods.end(), [](const Good& a, const Good& b) {
            if (!!a.entry->game_group != !!b.entry->game_group) return a.entry->game_group != nullptr;
            return a.entry->category != b.entry->category ? a.entry->category < b.entry->category
                                                          : a.entry->price < b.entry->price;
        });
        for (int i = 0; i < static_cast<int>(goods.size()); ++i) {
            properties.emplace_back(goods[i].property, i);
            items.emplace_back(goods[i].item, i);
        }
        std::sort(properties.begin(), properties.end());
        std::sort(items.begin(), items.end());
        for (std::size_t i = 0; i < category_count; ++i) {
            categories[i] = tagged("category", kCategoryIds[i]);
            descriptions[i] = tagged("description", kCategoryIds[i]);
        }
    }
};
const Table& table() {
    static const Table instance;
    return instance;
}
int find(const std::vector<std::pair<std::uint32_t, int>>& sorted, std::uint32_t hash) noexcept {
    const auto found = std::lower_bound(sorted.begin(), sorted.end(), hash,
        [](const auto& pair, std::uint32_t value) { return pair.first < value; });
    return found != sorted.end() && found->first == hash ? found->second : -1;
}

constexpr std::uint64_t mix(std::uint64_t k) noexcept {
    k ^= k >> 33;
    k *= 0xFF51AFD7ED558CCD;
    k ^= k >> 33;
    k *= 0xC4CEB9FE1A85EC53;
    return k ^ (k >> 33);
}

} // namespace

std::uint64_t name_key(std::string_view text) noexcept {
    constexpr std::uint64_t c1 = 0x87C37B91114253D5, c2 = 0x4CF5AD432745937F;
    std::uint64_t h1{}, h2{};
    const auto part = [text](std::size_t at) {
        std::uint64_t value{};
        for (std::size_t i = 0; i < 8 && at + i < text.size(); ++i) {
            const char c = text[at + i];
            const auto lower = static_cast<std::uint8_t>(c >= 'A' && c <= 'Z' ? c + 32 : c);
            value |= static_cast<std::uint64_t>(lower) << (8 * i);
        }
        return value;
    };
    std::size_t at = 0;
    for (; at + 16 <= text.size(); at += 16) {
        h1 ^= std::rotl(part(at) * c1, 31) * c2;
        h1 = (std::rotl(h1, 27) + h2) * 5 + 0x52DCE729;
        h2 ^= std::rotl(part(at + 8) * c2, 33) * c1;
        h2 = (std::rotl(h2, 31) + h1) * 5 + 0x38495AB5;
    }
    h2 ^= std::rotl(part(at + 8) * c2, 33) * c1;  // zero for a tail that has no such bytes
    h1 ^= std::rotl(part(at) * c1, 31) * c2;
    h1 ^= text.size();
    h2 ^= text.size();
    h1 += h2;
    h2 += h1;
    return mix(h1) + mix(h2);
}

std::span<const Good> goods() { return table().goods; }

std::uint32_t phone_owned(std::uint32_t (&properties)[max_goods], bool (*owned)(std::size_t)) {
    const auto all = goods();
    std::uint32_t count{};
    for (std::size_t i = 0; i < all.size(); ++i)
        if (owned(i)) properties[count++] = all[i].property;
    return count;
}

PhonePage phone_page(int filter, int page) {
    PhonePage result;
    int matched = 0;
    const auto all = goods();
    for (std::size_t i = 0; i < all.size(); ++i) {
        if (filter && static_cast<int>(all[i].entry->category) + 1 != filter) continue;
        if (matched / phone_page_size + 1 == page) result.properties[result.count++] = all[i].property;
        ++matched;
    }
    result.pages = (matched + phone_page_size - 1) / phone_page_size;
    return result;
}

std::optional<Position> phone_position(const Entry& entry) {
    if (entry.position || !entry.area) return entry.position;
    for (const auto& good : goods()) {
        const auto& other = *good.entry;
        if (other.position && other.area && std::string_view(entry.area) == other.area) return other.position;
    }
    return std::nullopt;
}

int find_id(std::string_view id) noexcept {
    const auto all = goods();
    for (std::size_t i = 0; i < all.size(); ++i)
        if (id == all[i].entry->id) return static_cast<int>(i);
    return -1;
}
int find_property(std::uint32_t hash) noexcept { return find(table().properties, hash); }
int find_item(std::uint32_t hash) noexcept { return find(table().items, hash); }
int find_price(std::int32_t price) noexcept {
    const auto all = goods();
    for (std::size_t i = 0; i < all.size(); ++i)
        if (price == all[i].entry->price) return static_cast<int>(i);
    return -1;
}
std::uint32_t category_label(Category category) noexcept {
    return table().categories[static_cast<std::size_t>(category)];
}
std::uint32_t description_label(Category category) noexcept {
    return table().descriptions[static_cast<std::size_t>(category)];
}

double hourly_income(const Entry& entry, std::int64_t price) noexcept {
    switch (entry.category) {
    case Category::Home: return static_cast<double>(price) * 0.01;
    case Category::Business: return static_cast<double>(price) * 0.06;
    default: return 0.0;
    }
}

} // namespace property_catalog
