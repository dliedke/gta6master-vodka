#include "zip.hpp"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <optional>

namespace zip {
namespace {

namespace fs = std::filesystem;

constexpr std::uint32_t max_file_bytes = 256u << 20;

// Little-endian field; the caller has checked that it is inside `data`.
std::uint32_t read_le(std::string_view data, std::size_t at, int bytes) {
    std::uint32_t value = 0;
    for (int i = 0; i < bytes; ++i) value |= static_cast<std::uint32_t>(static_cast<unsigned char>(data[at + i])) << (8 * i);
    return value;
}

std::uint32_t crc32(std::string_view data) {
    static const auto table = [] {
        std::array<std::uint32_t, 256> entries{};
        for (std::uint32_t i = 0; i < 256; ++i) {
            std::uint32_t value = i;
            for (int bit = 0; bit < 8; ++bit) value = value & 1 ? 0xEDB88320u ^ (value >> 1) : value >> 1;
            entries[i] = value;
        }
        return entries;
    }();
    std::uint32_t crc = 0xFFFFFFFFu;
    for (const char c : data) crc = table[(crc ^ static_cast<unsigned char>(c)) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

// Deflate (RFC 1951). Every step reports bad data by returning false or -1.
class Inflater {
public:
    Inflater(std::string_view input, std::size_t expected) : input_(input), expected_(expected) { output_.reserve(expected); }

    std::optional<std::string> run() {
        for (;;) {
            const int last = bits(1);
            const int type = bits(2);
            bool ok = false;
            if (type == 0) ok = stored();
            else if (type == 1) ok = fixed();
            else if (type == 2) ok = dynamic();
            if (last < 0 || !ok) return std::nullopt;
            if (last) break;
        }
        if (output_.size() != expected_) return std::nullopt;
        return std::move(output_);
    }

private:
    // Canonical Huffman code: how many codes there are of each length, and the symbols in code order.
    struct Code {
        std::array<std::uint16_t, 16> count{};
        std::array<std::uint16_t, 288> symbol{};
    };

    int bits(int need) {
        while (held_ < need) {
            if (at_ == input_.size()) return -1;
            buffer_ |= static_cast<std::uint32_t>(static_cast<unsigned char>(input_[at_++])) << held_;
            held_ += 8;
        }
        const int value = static_cast<int>(buffer_ & ((1u << need) - 1));
        buffer_ >>= need;
        held_ -= need;
        return value;
    }

    // False when the lengths ask for more codes than there are.
    static bool build(Code& code, const std::uint8_t* lengths, int n) {
        code = {};
        for (int i = 0; i < n; ++i) ++code.count[lengths[i]];
        int left = 1;
        for (int length = 1; length < 16; ++length) {
            left = left * 2 - code.count[length];
            if (left < 0) return false;
        }
        std::array<std::uint16_t, 16> offset{};
        for (int length = 1; length < 15; ++length)
            offset[length + 1] = static_cast<std::uint16_t>(offset[length] + code.count[length]);
        for (int i = 0; i < n; ++i)
            if (lengths[i]) code.symbol[offset[lengths[i]]++] = static_cast<std::uint16_t>(i);
        return true;
    }

    int decode(const Code& code) {
        int value = 0;
        int first = 0;
        int index = 0;
        for (int length = 1; length < 16; ++length) {
            const int bit = bits(1);
            if (bit < 0) return -1;
            value |= bit;
            const int count = code.count[length];
            if (value - count < first) return code.symbol[index + (value - first)];
            index += count;
            first = (first + count) << 1;
            value <<= 1;
        }
        return -1;
    }

    bool stored() {
        buffer_ = 0;
        held_ = 0;
        if (input_.size() - at_ < 4) return false;
        const auto length = read_le(input_, at_, 2);
        if (length != (~read_le(input_, at_ + 2, 2) & 0xFFFF)) return false;
        at_ += 4;
        if (input_.size() - at_ < length || expected_ - output_.size() < length) return false;
        output_.append(input_.substr(at_, length));
        at_ += length;
        return true;
    }

    bool fixed() {
        std::array<std::uint8_t, 288 + 30> lengths{};
        std::fill(lengths.begin(), lengths.begin() + 144, std::uint8_t{8});
        std::fill(lengths.begin() + 144, lengths.begin() + 256, std::uint8_t{9});
        std::fill(lengths.begin() + 256, lengths.begin() + 280, std::uint8_t{7});
        std::fill(lengths.begin() + 280, lengths.begin() + 288, std::uint8_t{8});
        std::fill(lengths.begin() + 288, lengths.end(), std::uint8_t{5});
        Code literals, distances;
        return build(literals, lengths.data(), 288) && build(distances, lengths.data() + 288, 30) &&
            codes(literals, distances);
    }

    bool dynamic() {
        constexpr std::uint8_t order[]{16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
        const int literal_count = bits(5) + 257;
        const int distance_count = bits(5) + 1;
        const int length_count = bits(4) + 4;
        // A failed read gives a count one too low, and the reads below fail as well.
        if (literal_count > 286 || distance_count > 30) return false;
        std::array<std::uint8_t, 286 + 30> lengths{};
        for (int i = 0; i < length_count; ++i) {
            const int length = bits(3);
            if (length < 0) return false;
            lengths[order[i]] = static_cast<std::uint8_t>(length);
        }
        Code code_lengths;
        if (!build(code_lengths, lengths.data(), 19)) return false;
        lengths = {};
        const int total = literal_count + distance_count;
        for (int i = 0; i < total;) {
            const int symbol = decode(code_lengths);
            if (symbol < 0) return false;
            if (symbol < 16) {
                lengths[i++] = static_cast<std::uint8_t>(symbol);
                continue;
            }
            if (symbol == 16 && i == 0) return false;
            const std::uint8_t value = symbol == 16 ? lengths[i - 1] : std::uint8_t{0};
            const int extra = bits(symbol == 16 ? 2 : symbol == 17 ? 3 : 7);
            const int repeat = extra + (symbol == 18 ? 11 : 3);
            if (extra < 0 || i + repeat > total) return false;
            for (int k = 0; k < repeat; ++k) lengths[i++] = value;
        }
        Code literals, distances;
        return build(literals, lengths.data(), literal_count) &&
            build(distances, lengths.data() + literal_count, distance_count) && codes(literals, distances);
    }

    bool codes(const Code& literals, const Code& distances) {
        constexpr std::uint16_t length_base[]{3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
            35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
        constexpr std::uint8_t length_extra[]{0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
            3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
        constexpr std::uint16_t distance_base[]{1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
            257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
        constexpr std::uint8_t distance_extra[]{0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
            7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
        for (;;) {
            const int symbol = decode(literals);
            if (symbol < 0) return false;
            if (symbol == 256) return true;
            if (symbol < 256) {
                if (output_.size() == expected_) return false;
                output_ += static_cast<char>(symbol);
                continue;
            }
            const int row = symbol - 257;
            if (row >= 29) return false;
            const int more_length = bits(length_extra[row]);
            const int column = decode(distances);
            if (more_length < 0 || column < 0 || column >= 30) return false;
            const int more_distance = bits(distance_extra[column]);
            if (more_distance < 0) return false;
            const std::size_t length = static_cast<std::size_t>(length_base[row]) + more_length;
            const std::size_t distance = static_cast<std::size_t>(distance_base[column]) + more_distance;
            if (distance > output_.size() || length > expected_ - output_.size()) return false;
            for (std::size_t i = 0; i < length; ++i) output_ += output_[output_.size() - distance];
        }
    }

    std::string_view input_;
    std::size_t expected_;
    std::string output_;
    std::size_t at_{};
    std::uint32_t buffer_{};
    int held_{};
};

// The path of an entry below the destination; empty when the name is not a plain relative path.
fs::path entry_path(std::string_view name) {
    const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name.data(), static_cast<int>(name.size()), nullptr, 0);
    if (size <= 0) return {};
    std::wstring wide(size, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name.data(), static_cast<int>(name.size()), wide.data(), size);
    if (wide.find_first_of(std::wstring_view(L":\0", 2)) != std::wstring::npos) return {};
    const fs::path path(wide);
    if (path.has_root_path()) return {};
    for (const auto& part : path)
        if (part == L"..") return {};
    return path;
}

bool write_file(const fs::path& path, std::string_view content) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    FILE* file{};
    if (ec || _wfopen_s(&file, path.c_str(), L"wb") != 0 || !file) return false;
    const bool written = std::fwrite(content.data(), 1, content.size(), file) == content.size();
    return std::fclose(file) == 0 && written;
}

} // namespace

bool extract(std::string_view archive, const fs::path& destination, std::wstring& error) {
    constexpr std::size_t end_size = 22;
    constexpr std::size_t central_size = 46;
    constexpr std::size_t local_size = 30;
    constexpr std::size_t max_comment = 0xFFFF;
    error = L"The package is not a valid ZIP file.";
    if (archive.size() < end_size) return false;

    // The end record is last, before an optional comment.
    std::size_t end = archive.size() - end_size;
    const std::size_t lowest = end > max_comment ? end - max_comment : 0;
    while (read_le(archive, end, 4) != 0x06054B50) {
        if (end == lowest) return false;
        --end;
    }
    const auto count = read_le(archive, end + 10, 2);
    std::size_t at = read_le(archive, end + 16, 4);

    for (std::uint32_t i = 0; i < count; ++i) {
        if (at > end || end - at < central_size || read_le(archive, at, 4) != 0x02014B50) return false;
        const auto flags = read_le(archive, at + 8, 2);
        const auto method = read_le(archive, at + 10, 2);
        const auto crc = read_le(archive, at + 16, 4);
        const std::size_t packed = read_le(archive, at + 20, 4);
        const std::size_t unpacked = read_le(archive, at + 24, 4);
        const std::size_t name_length = read_le(archive, at + 28, 2);
        const std::size_t tail = read_le(archive, at + 30, 2) + std::size_t{read_le(archive, at + 32, 2)};
        const std::size_t local = read_le(archive, at + 42, 4);
        if (end - at - central_size < name_length + tail) return false;
        const auto name = archive.substr(at + central_size, name_length);
        at += central_size + name_length + tail;

        const auto path = entry_path(name);
        if (path.empty()) {
            error = L"The package has a file name that is not allowed.";
            return false;
        }
        if (name.back() == '/' || name.back() == '\\') continue; // A folder; its files create it.
        if (local > end || end - local < local_size || read_le(archive, local, 4) != 0x04034B50) return false;
        const std::size_t data = local + local_size + read_le(archive, local + 26, 2) + read_le(archive, local + 28, 2);
        if (data > end || end - data < packed || unpacked > max_file_bytes) return false;

        const auto content = archive.substr(data, packed);
        std::optional<std::string> file;
        if (!(flags & 1) && method == 0 && packed == unpacked) file = std::string(content);
        else if (!(flags & 1) && method == 8) file = Inflater(content, unpacked).run();
        if (!file || crc32(*file) != crc) {
            error = L"The package is damaged: " + path.wstring();
            return false;
        }
        if (!write_file(destination / path, *file)) {
            error = L"Could not write " + (destination / path).wstring();
            return false;
        }
    }
    error.clear();
    return true;
}

} // namespace zip
