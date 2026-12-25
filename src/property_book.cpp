#include "property_book.hpp"

#include "property_catalog.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <utility>

namespace property_book {
namespace {

constexpr std::string_view kHeader = "GTAVI_MASTER_PROPERTIES 1";

bool parse_deed(std::istringstream& line, Book& book) {
    Deed deed;
    if (!(line >> deed.id >> deed.price) || deed.price < 0 || book.find(deed.id)) return false;
    if (line >> std::ws; !line.eof()) {
        Address at;
        if (!(line >> at.x >> at.y >> at.z >> at.heading) || !std::isfinite(at.x) || !std::isfinite(at.y) ||
            !std::isfinite(at.z) || !std::isfinite(at.heading)) return false;
        if (line >> std::ws; !line.eof()) return false;
        deed.address = at;
    }
    book.deeds.push_back(std::move(deed));
    return true;
}

} // namespace

const Deed* Book::find(std::string_view id) const noexcept {
    const auto found = std::find_if(deeds.begin(), deeds.end(), [id](const Deed& deed) { return deed.id == id; });
    return found == deeds.end() ? nullptr : &*found;
}
Deed* Book::find(std::string_view id) noexcept { return const_cast<Deed*>(std::as_const(*this).find(id)); }

bool parse(std::string_view text, Book& book) {
    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
    Book loaded;
    bool first = true;
    while (!text.empty()) {
        const auto end = text.find('\n');
        std::string line(text.substr(0, end));
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (first) {
            if (line != kHeader) return false;
            first = false;
            continue;
        }
        if (line.empty()) continue;
        std::istringstream words(line);
        words.imbue(std::locale::classic());
        std::string word;
        words >> word;
        bool known = false;
        if (word == "own") {
            known = parse_deed(words, loaded);
        } else if (word == "safe") {
            double amount{};
            known = static_cast<bool>(words >> amount) && std::isfinite(amount) && amount >= 0.0;
            if (known) loaded.safe = amount;
        }
        if (!known) loaded.unknown.push_back(std::move(line));
    }
    if (first) return false;
    book = std::move(loaded);
    return true;
}

std::string serialize(const Book& book) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << kHeader << '\n' << "safe " << std::fixed << std::setprecision(2) << book.safe << '\n';
    out << std::defaultfloat << std::setprecision(std::numeric_limits<float>::max_digits10);
    for (const auto& deed : book.deeds) {
        out << "own " << deed.id << ' ' << deed.price;
        if (deed.address)
            out << ' ' << deed.address->x << ' ' << deed.address->y << ' ' << deed.address->z << ' '
                << deed.address->heading;
        out << '\n';
    }
    for (const auto& line : book.unknown) out << line << '\n';
    return out.str();
}

double hourly_income(const Book& book) noexcept {
    double sum{};
    for (const auto& deed : book.deeds)
        if (const int index = property_catalog::find_id(deed.id); index >= 0)
            sum += property_catalog::hourly_income(*property_catalog::goods()[static_cast<std::size_t>(index)].entry,
                deed.price);
    return sum;
}

void earn(Book& book, double seconds) noexcept {
    const double hourly = hourly_income(book), limit = hourly * safe_hours;
    if (book.safe < limit) book.safe = std::min(limit, book.safe + hourly * seconds / 3600.0);
}

} // namespace property_book
