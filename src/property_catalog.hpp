#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

// What the shop sells (the Shop tab and the phone's Vice City Real Estate app). No game dependency.
namespace property_catalog {

enum class Category : std::uint8_t { Home, Business, Boat, Car, Bike, Aircraft, Count };
constexpr std::size_t category_count = static_cast<std::size_t>(Category::Count);

// What a place is; its name is "Penthouse, Vice City". A vehicle's name comes from the vehicle catalog.
enum class Kind : std::uint8_t {
    Vehicle, MotelRoom, HotelSuite, Apartment, House, Villa, Penthouse, Nightclub, Bar, BeachClub, Marina, Motel,
    Hotel, Warehouse, Workshop, Garage, Mansion, JasonHome, Count
};

struct Position { float x{}, y{}, z{}; };

struct Entry {
    const char* id{};  // Saved in properties.txt: never rename or reuse one. A vehicle's is its model name.
    Category category{};
    std::int32_t price{};  // dollars; no two entries share one, see find_price
    Kind kind{Kind::Vehicle};
    const char* area{};
    std::array<std::uint64_t, 3> images{};  // places; a vehicle's picture follows from its id
    std::optional<Position> position{};     // empty: the player chooses the address
    const char* game_group{};  // Original location only. Purchases still use the trainer id.
};

// joaat: labels, properties and inventory items.
constexpr std::uint32_t joaat(std::string_view text, std::uint32_t hash = 0) noexcept {
    for (const char character : text) {
        const char lower = character >= 'A' && character <= 'Z' ? static_cast<char>(character + 32) : character;
        hash += static_cast<std::uint8_t>(lower);
        hash += hash << 10;
        hash ^= hash >> 6;
    }
    hash += hash << 3;
    hash ^= hash >> 11;
    return hash + (hash << 15);
}
// The first half of MurmurHash3 x64 128 of the lowercase name: vehicle models and pictures.
std::uint64_t name_key(std::string_view text) noexcept;

// An entry with the hashes the game's script sees for it.
struct Good {
    const Entry* entry{};
    std::uint32_t property{}, item{}, label{};
    std::uint64_t model{};  // 0 for a place
    std::array<std::uint64_t, 3> images{};
    std::uint32_t image_count{};
};

// Confirmed locations first, then category and price within each group. The order can change between versions: only ids are stored.
[[nodiscard]] std::span<const Good> goods();
constexpr std::size_t max_goods = 160;
constexpr int phone_page_size = 8;
struct PhonePage {
    std::array<std::uint32_t, phone_page_size> properties{};
    std::uint32_t count{};
    int pages{};
};
// Filter 0 includes all categories. Pages start at 1.
[[nodiscard]] PhonePage phone_page(int filter, int page);
// The app marks a listing as purchased by matching its property hash, not its inventory item.
[[nodiscard]] std::uint32_t phone_owned(std::uint32_t (&properties)[max_goods], bool (*owned)(std::size_t));
// A district landmark is only a map preview, never a deed address or teleport destination.
[[nodiscard]] std::optional<Position> phone_position(const Entry& entry);
// Indices into goods(), or -1.
[[nodiscard]] int find_id(std::string_view id) noexcept;
[[nodiscard]] int find_property(std::uint32_t hash) noexcept;
[[nodiscard]] int find_item(std::uint32_t hash) noexcept;
[[nodiscard]] int find_price(std::int32_t price) noexcept;  // the app's detail page only knows the price

[[nodiscard]] std::uint32_t category_label(Category category) noexcept;
[[nodiscard]] std::uint32_t description_label(Category category) noexcept;
constexpr std::uint32_t neutral_label = joaat("gta6trainer_neutral");

// What it earns per hour of play, and what selling it brings.
[[nodiscard]] double hourly_income(const Entry& entry, std::int64_t price) noexcept;
[[nodiscard]] constexpr std::int64_t resale(std::int64_t price) noexcept { return price / 2; }

} // namespace property_catalog
