#include "rb/AvsStringBuffer.hpp"
#include <cstring>
#include <stdexcept>

namespace rb {
AvsStringBuffer::AvsStringBuffer(AvsArenaSpan storage) : storage_(storage) {
    if (!storage_.data || storage_.size < 20 || storage_.size > INT32_MAX)
        throw std::invalid_argument("Invalid AVS string buffer");
    write(0, uint32_t(storage_.size - 16));
    clear();
}
uint32_t AvsStringBuffer::read(uint32_t offset) const {
    uint32_t value;
    std::memcpy(&value, storage_.data + offset, 4);
    return value;
}
void AvsStringBuffer::write(uint32_t offset, uint32_t value) {
    std::memcpy(storage_.data + offset, &value, 4);
}
void AvsStringBuffer::clear() {
    write(4, read(0));
    write(8, 0);
    write(16, 0);
}
int32_t AvsStringBuffer::append(std::string_view text) {
    const auto size = text.find('\0');
    if (size != text.npos)
        text = text.substr(0, size);
    const auto n = count(), space = remaining();
    if (space < 4 * n + 8 || text.size() >= space - 4 * n - 8)
        return -1;
    const uint32_t next = space - uint32_t(text.size()) - 1;
    auto *dst = storage_.data + 16 + next;
    if (!text.empty())
        std::memcpy(dst, text.data(), text.size());
    dst[text.size()] = 0;
    write(4, next);
    write(8, n + 1);
    write(16 + 4 * n, 16 + next);
    write(20 + 4 * n, 0);
    return int32_t(n);
}
std::string_view AvsStringBuffer::at(uint32_t index) const {
    if (index >= count())
        throw std::out_of_range("AVS string buffer index");
    const auto start = read(16 + 4 * index);
    const auto limit = index ? read(12 + 4 * index) : uint32_t(storage_.size);
    if (start >= limit || limit > storage_.size || storage_.data[limit - 1])
        throw std::runtime_error("Invalid AVS string reference");
    return {reinterpret_cast<const char *>(storage_.data + start), limit - start - 1};
}
void AvsStringBuffer::rewind(uint32_t n) {
    if (n > count())
        throw std::out_of_range("AVS string buffer rewind");
    write(4, n ? read(12 + 4 * n) - 16 : read(0));
    write(8, n);
    write(16 + 4 * n, 0);
}
} // namespace rb
