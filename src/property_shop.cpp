#include "property_shop.hpp"

#include "game_features.hpp"
#include "logger.hpp"
#include "native_invoker.hpp"
#include "property_catalog.hpp"
#include "vehicle_spawn.hpp"

#include <Windows.h>

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <utility>

namespace property_shop {
namespace {

using i18n::Text;
using player_progress::Spend;
using property_catalog::goods;

constexpr std::int64_t kMostPerCollection = 10000000;  // player_progress::add_cash takes no more
constexpr ULONGLONG kIncomeSaveInterval = 180000, kRetry = 30000, kReadRetry = 5000;

SRWLOCK g_lock = SRWLOCK_INIT;
class Exclusive {
public:
    Exclusive() { AcquireSRWLockExclusive(&g_lock); }
    ~Exclusive() { ReleaseSRWLockExclusive(&g_lock); }
    Exclusive(const Exclusive&) = delete;
    Exclusive& operator=(const Exclusive&) = delete;
};
// Under g_lock. Nothing in the game is called while it is held.
property_book::Book g_book;
bool g_buying{}, g_collecting{};

std::atomic<bool> g_owned[property_catalog::max_goods]{};
enum class File { Unread, Ready, Unreadable };
std::atomic<File> g_file{File::Unread};
std::atomic<bool> g_changed{}, g_earned{};  // to save now; only income, which can wait
std::atomic<int> g_phone_purchase{};        // good + 1, negative when it was not paid
std::atomic<ULONGLONG> g_play_time_ms{};
// Menu thread.
property_book::AutoCollect g_auto_collect;
ULONGLONG g_read_due{}, g_write_due{}, g_income_due{};
bool g_write_failed{};
// Script thread.
ULONGLONG g_last_tick{}, g_played{};

std::filesystem::path file_path() {
    wchar_t directory[MAX_PATH * 4]{};
    const auto length = GetEnvironmentVariableW(L"LOCALAPPDATA", directory, static_cast<DWORD>(std::size(directory)));
    if (!length || length >= std::size(directory)) return {};
    return std::filesystem::path(directory) / L"gta6master" / L"properties.txt";
}

bool read_file(const std::filesystem::path& path, property_book::Book& book) {
    std::error_code error;
    const bool exists = std::filesystem::exists(path, error);
    if (error) return false;
    if (!exists) return true;
    std::ifstream stream(path, std::ios::binary);
    const std::string text{std::istreambuf_iterator<char>(stream), {}};
    return stream && property_book::parse(text, book);
}

bool write_file(const std::filesystem::path& path, const std::string& text) {
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    if (error) return false;
    auto temporary = path;
    temporary += L".tmp." + std::to_wstring(GetCurrentProcessId());
    {
        std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
        stream << text;
        stream.close();
        if (!stream) return false;
    }
    if (MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
    std::filesystem::remove(temporary, error);
    return false;
}

void load() {
    property_book::Book book;
    const auto path = file_path();
    if (path.empty() || !read_file(path, book)) {
        if (g_file.exchange(File::Unreadable) != File::Unreadable)
            gta6master_log::write("Shop: properties.txt could not be read, so it is left as it is and the shop is closed.");
        return;
    }
    const auto count = book.deeds.size();
    {
        const Exclusive lock;
        for (const auto& deed : book.deeds)
            if (const int good = property_catalog::find_id(deed.id); good >= 0) g_owned[good].store(true);
        g_book = std::move(book);
    }
    g_file.store(File::Ready);
    if (count) gta6master_log::write("Shop: " + std::to_string(count) + " bought before.");
}

void save() {
    std::string text;
    {
        const Exclusive lock;
        text = property_book::serialize(g_book);
        g_changed.store(false);
        g_earned.store(false);
    }
    const auto now = GetTickCount64();
    if (write_file(file_path(), text)) {
        g_income_due = now + kIncomeSaveInterval;
        g_write_failed = false;
        return;
    }
    g_changed.store(true);
    g_write_due = now + kRetry;
    if (std::exchange(g_write_failed, true)) return;
    gta6master_log::write("Shop: properties.txt could not be written; trying again every 30 s.");
    game_features::report_status(Text::ShopFileFailed);
}

// Script thread, once per purchase that spend_cash accepted.
void settled(std::size_t good, bool from_phone, bool paid) {
    if (!paid) {
        const Exclusive lock;
        std::erase_if(g_book.deeds, [id = goods()[good].entry->id](const auto& deed) { return deed.id == id; });
        g_owned[good].store(false);
        g_changed.store(true);
    }
    gta6master_log::write(std::string("Shop: ") + goods()[good].entry->id +
        (paid ? " is paid" : " was not paid, so it is not the player's"));
    game_features::report_status(paid ? Text::PropertyBought : Text::PropertyNotPaid);
    if (from_phone) g_phone_purchase.store(paid ? static_cast<int>(good) + 1 : -static_cast<int>(good) - 1);
}

Text kind_text(property_catalog::Kind kind) {
    constexpr Text texts[]{Text::Count, Text::KindMotelRoom, Text::KindHotelSuite, Text::KindApartment, Text::KindHouse,
        Text::KindVilla, Text::KindPenthouse, Text::KindNightclub, Text::KindBar, Text::KindBeachClub, Text::KindMarina,
        Text::KindMotel, Text::KindHotel, Text::KindWarehouse, Text::KindWorkshop, Text::KindGarage,
        Text::KindMansion, Text::KindJasonHome};
    static_assert(std::size(texts) == static_cast<std::size_t>(property_catalog::Kind::Count));
    return texts[static_cast<std::size_t>(kind)];
}

} // namespace

bool available() noexcept { return g_file.load() == File::Ready && player_progress::spend_available(); }
bool unreadable() noexcept { return g_file.load() == File::Unreadable; }
bool owned(std::size_t good) noexcept { return good < std::size(g_owned) && g_owned[good].load(); }

Spend purchase(std::size_t good, bool from_phone, std::uint32_t& transaction) {
    if (good >= goods().size() || g_file.load() != File::Ready) return Spend::NotReady;
    const auto& entry = *goods()[good].entry;
    {
        const Exclusive lock;
        if (g_buying) return Spend::Busy;
        if (g_owned[good].load()) return Spend::Refused;
        g_buying = true;
    }
    const auto result = player_progress::spend_cash(entry.price, transaction,
        [good, from_phone](bool paid) { settled(good, from_phone, paid); });
    const Exclusive lock;
    g_buying = false;
    if (result == Spend::Paid) {
        g_book.deeds.push_back({entry.id, entry.price});
        g_owned[good].store(true);
        g_changed.store(true);
    }
    return result;
}

bool buy(std::size_t good) {
    if (!available() || good >= goods().size() || owned(good)) return false;
    return game_features::queue_action(Text::ActionQueued, [good] {
        std::uint32_t transaction{};
        switch (purchase(good, false, transaction)) {
        case Spend::Paid:
        case Spend::Busy: return Text::CashTransactionPending;
        case Spend::TooExpensive: return Text::NotEnoughCash;
        case Spend::NotReady: return Text::LocalPlayerNotReady;
        default: return Text::CashTransactionFailed;
        }
    });
}

bool sell(std::size_t good) {
    if (good >= goods().size() || player_progress::cash_busy()) return false;  // Its own payment may still be open.
    const std::string id = goods()[good].entry->id;
    std::int64_t returned{};
    {
        const Exclusive lock;
        const auto* deed = g_book.find(id);
        if (!deed) return false;
        returned = property_catalog::resale(deed->price);
        g_book.safe += static_cast<double>(returned);
        std::erase_if(g_book.deeds, [&id](const auto& other) { return other.id == id; });
        g_owned[good].store(false);
        g_changed.store(true);
    }
    gta6master_log::write("Shop: sold " + id + " for " + std::to_string(returned));
    if (!collect()) game_features::report_status(Text::PropertySold);
    return true;
}

void set_auto_collect(bool enabled) noexcept {
    g_auto_collect.enable(enabled, g_play_time_ms.load());
}

bool collect() {
    std::int64_t amount{};
    {
        const Exclusive lock;
        amount = static_cast<std::int64_t>(std::min(g_book.safe, static_cast<double>(kMostPerCollection)));
        if (g_collecting || amount <= 0) return false;
        g_collecting = true;
    }
    const bool queued = player_progress::add_cash(amount, [amount](std::int64_t arrived) {
        gta6master_log::write("Shop: " + std::to_string(arrived) + " of " + std::to_string(amount) +
            " went from the safe into the cash");
        const Exclusive lock;
        g_collecting = false;
        g_book.safe = std::max(0.0, g_book.safe - static_cast<double>(arrived));
        g_changed.store(true);
    });
    if (queued) return true;
    const Exclusive lock;
    g_collecting = false;
    return false;
}

bool set_address_here(std::size_t good) {
    if (!owned(good)) return false;
    return game_features::with_player_position("Property address", [good](const saved_locations::Location& here) {
        const Exclusive lock;
        auto* const deed = g_book.find(goods()[good].entry->id);
        if (!deed) return Text::ActionFailed;
        deed->address = {here.x, here.y, here.z, here.heading};
        g_changed.store(true);
        return Text::PropertyAddressSet;
    });
}

std::optional<property_book::Address> saved_address(std::size_t good) {
    if (!owned(good) || good >= goods().size()) return std::nullopt;
    const Exclusive lock;
    const auto* const deed = g_book.find(goods()[good].entry->id);
    return deed ? deed->address : std::nullopt;
}

bool has_address(std::size_t good) {
    return good < goods().size() && (goods()[good].entry->position || saved_address(good));
}

bool can_visit(std::size_t good) {
    return owned(good) && game_features::location_controls_available() && has_address(good);
}

bool visit(std::size_t good) {
    if (!owned(good)) return false;
    const auto& entry = *goods()[good].entry;
    const auto address = saved_address(good);
    if (address) return game_features::teleport_to_location({entry.id, address->x, address->y, address->z, address->heading});
    return entry.position &&
        game_features::teleport_near(entry.id, entry.position->x, entry.position->y, entry.position->z);
}

std::int64_t sale_value(std::size_t good) {
    if (good >= goods().size()) return 0;
    const Exclusive lock;
    const auto* const deed = g_book.find(goods()[good].entry->id);
    return deed ? property_catalog::resale(deed->price) : 0;
}

Income income() {
    const Exclusive lock;
    return {g_book.safe, property_book::hourly_income(g_book)};
}

std::string name(std::size_t good, i18n::Language language) {
    if (good >= goods().size()) return {};
    const auto& entry = *goods()[good].entry;
    if (goods()[good].model) {
        const auto preset = vehicle_spawn::find_preset(goods()[good].model);
        return preset ? vehicle_spawn::preset_name(preset, language) : entry.id;
    }
    const std::string kind = i18n::utf8(language, kind_text(entry.kind));
    if (!entry.area || !*entry.area) return kind;
    // Arabic texts are already in visual order, so their parts go right to left.
    return language == i18n::Language::Arabic ? std::string(entry.area) + " \xD8\x8C" + kind : kind + ", " + entry.area;
}

std::optional<PhonePurchase> take_phone_purchase() noexcept {
    const int value = g_phone_purchase.exchange(0);
    if (!value) return std::nullopt;
    return PhonePurchase{static_cast<std::size_t>(value > 0 ? value : -value) - 1, value > 0};
}

void tick() {
    const auto now = GetTickCount64();
    const auto previous = std::exchange(g_last_tick, now);
    const auto elapsed = previous ? std::min<ULONGLONG>(now - previous, 1000) : 0;
    if (g_file.load() != File::Ready || native_invoker::game_paused().value_or(false)) return;
    g_played += elapsed;
    if (g_played < 1000) return;
    const auto played = std::exchange(g_played, 0);
    const Exclusive lock;
    const double before = g_book.safe;
    property_book::earn(g_book, static_cast<double>(played) / 1000.0);
    if (g_book.safe != before) g_earned.store(true);
    g_play_time_ms.fetch_add(played);
}

void sync() {
    const auto now = GetTickCount64();
    if (g_file.load() != File::Ready) {
        if (now < g_read_due) return;
        g_read_due = now + kReadRetry;
        load();
    } else if (now >= g_write_due && (g_changed.load() || (g_earned.load() && now >= g_income_due))) {
        save();
    }
    const auto played = g_play_time_ms.load();
    if (!g_auto_collect.due(played) || g_file.load() != File::Ready) return;
    {
        const Exclusive lock;
        if (g_book.safe < 1.0 || g_collecting) {
            g_auto_collect.enable(true, played);
            return;
        }
    }
    if (player_progress::cash_busy() || !player_progress::cash_transactions_available() ||
        game_features::queue_busy() || !collect()) {
        g_auto_collect.retry(played);
        return;
    }
    g_auto_collect.enable(true, played);
    gta6master_log::write("Shop: automatic collection queued.");
}

void shutdown() {
    if (g_file.load() == File::Ready && (g_changed.load() || g_earned.load())) save();
}

} // namespace property_shop
