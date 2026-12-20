#include "rb/OriginalWordFilter.hpp"
#include "rb/Assets.hpp"
#include "rb/AvsMountRegistry.hpp"
#include <algorithm>

namespace rb {
namespace {
// 10057E20: standard reflected CRC-32 of everything following byte seven.
uint32_t checksum(const Bytes &file) {
    uint32_t crc = UINT32_MAX;
    for (size_t i = 8; i < file.size(); ++i) {
        crc ^= file[i];
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0u);
    }
    return ~crc;
}
// strtok_s skips delimiters, rather than emitting empty elements. The original
// does not trim spaces, fold CRLF, or convert strings to a host encoding.
std::string_view token(std::string_view &input, char delim) {
    const auto first = input.find_first_not_of(delim);
    if (first == std::string_view::npos) {
        input = {};
        return {};
    }
    input.remove_prefix(first);
    const auto end = input.find(delim);
    const auto value = input.substr(0, end);
    input.remove_prefix(end == std::string_view::npos ? input.size() : end + 1);
    return value;
}
struct Range {
    uint16_t start, end, destination;
};
// 10058330 writes six 84-byte conversion records. Preserve the gap at 837F
// and the two distinct offsets for katakana instead of Unicode case folding.
constexpr Range folds[] = {{0x824f, 0x8258, '0'},    {0x8260, 0x8279, 'a'},
                           {0x8281, 0x829a, 'a'},    {'A', 'Z', 'a'},
                           {0x8340, 0x837e, 0x829f}, {0x8380, 0x8393, 0x82de}};
bool lead(uint8_t c) {
    return (c >= 0x81 && c <= 0x9f) || (c >= 0xe0 && c <= 0xfc);
}
void fold(std::string &s, const Range &range) {
    size_t out = 0;
    for (size_t i = 0; i < s.size();) {
        uint16_t value = uint8_t(s[i++]);
        if (lead(uint8_t(value)) && i < s.size())
            value = uint16_t((value << 8) | uint8_t(s[i++]));
        if (value >= range.start && value <= range.end)
            value = uint16_t(value - range.start + range.destination);
        if (value > 255)
            s[out++] = char(value >> 8);
        s[out++] = char(value & 255);
    }
    s.resize(out);
}
} // namespace
OriginalWordFilter::Removals OriginalWordFilter::readRemovals(const Bytes &pe) {
    Removals out;
    Reader pointers(pe, gameTableOffset(pe, 0x3737f8, 4 * out.size()));
    for (auto &entry : out) {
        const auto ptr = pointers.u32();
        if (ptr < 0x10000000)
            throw Error("Invalid word filter removal pointer");
        entry = cstring(pe, gameTableOffset(pe, ptr - 0x10000000, 3), 3);
        if (entry.size() != 2)
            throw Error("Invalid word filter removal length");
    }
    return out;
}
bool OriginalWordFilter::load(AvsMountRegistry &files, const Removals &removals,
                              const Before &before) {
    if (before)
        before(Part::open);
    bytes_ = 0;
    std::unique_ptr<AvsMountedFile> file;
    if (files.open("/data/others/taboo", file, 1, 0644) < 0) {
        result_ = Result::openFailed;
        return false;
    }
    const auto length = file->seek(0, 2);
    result_ = Result::readFailed;
    if (length < 0 || length > 16 * 1024 * 1024 || file->seek(0, 0) < 0)
        return false;
    Bytes data(static_cast<size_t>(length));
    const auto received = file->read(data.data(), uint32_t(length));
    file->close();
    if (received != length)
        return false;
    return loadBytes(data, removals, before);
}
OriginalWordFilter::Result OriginalWordFilter::parse(const Bytes &data) {
    if (data.size() < 8)
        return Result::signature;
    std::string_view lines(reinterpret_cast<const char *>(data.data()), data.size());
    lines = lines.substr(0, lines.find('\0'));
    const auto header = token(lines, '\n');
    if (header.size() < 7 || header.substr(0, 3) != "TAB")
        return Result::signature;
    if (Reader(data, 3).be32() != checksum(data))
        return Result::checksum;
    auto fields = token(lines, '\n');
    if (fields.size() >= 1024)
        return Result::columns;
    unsigned count = 0;
    while (!token(fields, ',').empty())
        ++count;
    // 10058C68..10058CDB discards all six atoi results. The supplied file
    // has two counts that differ from the corresponding list lengths.
    if (count != 6)
        return Result::columns;
    for (size_t i = 0; i < 6; ++i)
        lists_[i].clear();
    for (size_t i = 0; i < 6; ++i) {
        auto row = token(lines, '\n');
        while (!token(row, ',').empty()) {
            const auto value = token(row, ',');
            if (value.empty())
                return Result::pairs;
            lists_[i].emplace_back(value);
        }
        if (lists_[i].empty())
            return Result::pairs;
    }
    return Result::ready;
}
bool OriginalWordFilter::loadBytes(const Bytes &data, const Removals &removals,
                                   const Before &before) {
    if (data.size() > 16 * 1024 * 1024)
        throw Error("Word filter file exceeds native limit");
    bytes_ = uint32_t(data.size());
    if (before)
        before(Part::parse);
    result_ = Result::idle;
    const auto result = parse(data);
    if (result != Result::ready) {
        result_ = result;
        return false;
    }
    if (before)
        before(Part::append);
    // 10169A20..10169A45 appends, rather than replaces, the seventh vector.
    for (const auto &name : removals)
        if (name.empty() || name.find('\0') != std::string::npos)
            throw Error("Invalid word filter removal");
    lists_[6].insert(lists_[6].end(), removals.begin(), removals.end());
    result_ = Result::ready;
    return true;
}
OriginalWordFilter::State OriginalWordFilter::state() const {
    State out{result_, bytes_, {}};
    for (size_t i = 0; i < lists_.size(); ++i)
        out.counts[i] = uint32_t(lists_[i].size());
    return out;
}
std::string OriginalWordFilter::normalize(std::string_view cp932) const {
    std::string value(cp932.substr(0, cp932.find('\0')));
    for (const auto &item : lists_[6]) {
        size_t at;
        while ((at = value.find(item)) != std::string::npos)
            value.erase(at, item.size());
    }
    for (const auto &rule : folds)
        fold(value, rule);
    return value;
}
bool OriginalWordFilter::matches(std::string_view cp932) const {
    // 100587E0 -> 10057ED0. Normalization only applies to the candidate.
    const auto value = normalize(cp932);
    for (size_t group : {0, 2, 1, 3, 4, 5})
        for (const auto &entry : lists_[group]) {
            if (group == 0 || group == 2) {
                if (value == entry)
                    return true;
            } else if (group == 1 || group == 3) {
                if (value.find(entry) != std::string::npos)
                    return true;
            } else if (group == 4) {
                if (value.compare(0, entry.size(), entry) == 0)
                    return true;
            } else if (value.size() >= entry.size() &&
                       value.compare(value.size() - entry.size(), entry.size(), entry) == 0)
                return true;
        }
    return false;
}
} // namespace rb
