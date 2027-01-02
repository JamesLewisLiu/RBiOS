#include "rb/Ea3MessageBuffer.hpp"
#include "rb/Ea3Response.hpp"
#include <chrono>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <utility>

namespace rb {
namespace {
constexpr uint32_t size = 4096;
uint32_t get(const uint8_t *ptr) {
    uint32_t word;
    std::memcpy(&word, ptr, 4);
    return word;
}
void set(uint8_t *ptr, uint32_t word) {
    std::memcpy(ptr, &word, 4);
}
uint8_t *bank(uint8_t *base, uint32_t index) {
    return base + get(base + 16 * index);
}
// 100351F0 allocates unaligned from the front. Strings (100351D0) use
// the back. The original retains successful earlier allocations on failure.
uint32_t allocate(uint8_t *page, uint32_t bytes, bool front) {
    const auto low = get(page + 8), high = get(page + 12);
    if (!bytes || bytes > high - low)
        return 0;
    if (front) {
        set(page + 8, low + bytes);
        return 16 + low;
    }
    set(page + 12, high - bytes);
    return 16 + high - bytes;
}
uint32_t copy(uint8_t *page, std::string_view text) {
    if (text.size() >= size || text.find('\0') != text.npos)
        return 0;
    const auto at = allocate(page, uint32_t(text.size() + 1), false);
    if (!at)
        return 0;
    if (!text.empty())
        std::memcpy(page + at, text.data(), text.size());
    page[at + text.size()] = 0;
    return at;
}
// AVS ordinal 233 at 10010770, base 10. Both accumulation and addition
// to the response timestamp wrap at 32 bits.
uint32_t offsetSeconds(std::string_view text) {
    while (!text.empty() && (text.front() == ' ' || (text.front() >= '\t' && text.front() <= '\r')))
        text.remove_prefix(1);
    const bool negative = !text.empty() && text.front() == '-';
    if (negative || (!text.empty() && text.front() == '+'))
        text.remove_prefix(1);
    uint32_t value = 0;
    for (char c : text) {
        if (c < '0' || c > '9')
            break;
        value = value * 10u + uint32_t(c - '0');
    }
    return negative ? 0u - value : value;
}
// 10029E90 reads name@, start@ and end@ through 32-byte AVS buffers.
// data@ is a direct string reference and defaults to the empty string.
bool field(const Property &item, const char *key, std::string_view &out) {
    const auto it = item.attributes.find(key);
    if (it == item.attributes.end())
        return false;
    out = ea3response::attribute(it->second);
    return out.size() < 32 && out.find('\0') == out.npos;
}
bool readItems(Ea3MessageBuffer &buffer, const Property &method, uint32_t seconds) {
    // AVS traversal mode 7 visits only siblings with the same name.
    for (const auto &item : method.children) {
        if (item.name != "item")
            continue;
        std::string_view name, start, end, data;
        if (!field(item, "name", name) || !field(item, "start", start) || !field(item, "end", end))
            return false;
        const auto it = item.attributes.find("data");
        if (it != item.attributes.end())
            data = ea3response::attribute(it->second);
        if (!buffer.append(name, seconds + offsetSeconds(start), seconds + offsetSeconds(end),
                           data))
            return false;
    }
    return true;
}
} // namespace
std::unique_ptr<Ea3MessageBuffer> Ea3MessageBuffer::create(AvsDescriptors &d, AvsMutexes &m,
                                                           AvsBlockHeap &heap) {
    AvsBlockHeap::Lease bytes(
        static_cast<uint8_t *>(heap.allocatePrivate(2 * size + 40, AvsBlockHeap::End::high)),
        AvsBlockHeap::Free{&heap});
    if (!bytes)
        return {};
    try {
        return std::unique_ptr<Ea3MessageBuffer>(new Ea3MessageBuffer(d, m, std::move(bytes)));
    } catch (const std::runtime_error &) {
        return {};
    }
}
Ea3MessageBuffer::Ea3MessageBuffer(AvsDescriptors &d, AvsMutexes &m, AvsBlockHeap::Lease bytes)
    : storage_(std::move(bytes)), mutex_(d, m, "EA3 message buffer") {
    auto *base = storage_.get();
    set(base + 36, mutex_.token());
    for (uint32_t i = 0; i < 2; ++i) {
        set(base + 16 * i, 40 + i * size);
        auto *page = bank(base, i);
        set(page, 7);
        set(page + 4, size - 16);
        set(page + 12, size - 16);
    }
}
bool Ea3MessageBuffer::begin() {
    std::lock_guard<AvsServiceMutex> lock(mutex_);
    auto *base = storage_.get();
    const auto index = 1 - get(base + 32);
    auto *info = base + 16 * index;
    if (get(info + 8) || get(info + 12))
        return false;
    auto *page = bank(base, index);
    set(info + 4, 0);
    set(page + 8, 0);
    set(page + 12, get(page + 4));
    set(info + 12, 1);
    writing_ = int(index);
    return true;
}
bool Ea3MessageBuffer::append(std::string_view name, uint32_t start, uint32_t end,
                              std::string_view data) {
    std::lock_guard<AvsServiceMutex> lock(mutex_);
    if (writing_ < 0)
        return false;
    auto *base = storage_.get();
    auto *page = bank(base, writing_);
    const auto item = allocate(page, 20, true);
    const auto key = copy(page, name);
    const auto text = copy(page, data);
    if (!item || !key || !text)
        return false;
    auto *head = base + 16 * writing_ + 4;
    set(page + item, get(head));
    set(page + item + 4, key);
    set(page + item + 8, text);
    set(page + item + 12, start);
    set(page + item + 16, end);
    set(head, item);
    return true;
}
void Ea3MessageBuffer::finish(bool publish) {
    std::lock_guard<AvsServiceMutex> lock(mutex_);
    if (writing_ < 0)
        throw std::logic_error("EA3 message update has not begun");
    auto *base = storage_.get(), *info = base + 16 * writing_;
    if (publish) {
        auto *page = bank(base, writing_);
        uint32_t prev = 0;
        for (auto current = get(info + 4); current;) {
            const auto next = get(page + current);
            set(page + current, prev);
            prev = current;
            current = next;
        }
        set(info + 4, prev);
        set(base + 32, uint32_t(writing_));
    }
    set(info + 12, 0);
    writing_ = -1;
}
bool Ea3MessageBuffer::publishResponse(const Property &method) {
    using namespace std::chrono;
    const auto now = duration_cast<milliseconds>(system_clock::now().time_since_epoch());
    return publishResponse(method, uint64_t(now.count()));
}
bool Ea3MessageBuffer::publishResponse(const Property &method, uint64_t milliseconds) {
    if (method.name != "message" || !begin())
        return false;
    bool success;
    try {
        success = readItems(*this, method, uint32_t(milliseconds / 1000));
    } catch (...) {
        finish(false);
        throw;
    }
    // 1002B291 commits on success even if no item was found.
    finish(success);
    return success;
}
std::vector<Ea3MessageBuffer::Item> Ea3MessageBuffer::snapshot() const {
    // Hold a reader count while copying the published page. An update can
    // still publish the other page but cannot recycle this one underneath us.
    std::unique_lock<AvsServiceMutex> lock(mutex_);
    auto *base = storage_.get();
    const auto index = get(base + 32);
    auto *info = base + 16 * index, *page = bank(base, index);
    set(info + 8, get(info + 8) + 1);
    lock.unlock();
    std::vector<Item> result;
    try {
        for (auto item = get(info + 4); item; item = get(page + item)) {
            const auto *p = page + item;
            result.push_back({reinterpret_cast<const char *>(page + get(p + 4)),
                              reinterpret_cast<const char *>(page + get(p + 8)), get(p + 12),
                              get(p + 16)});
        }
    } catch (...) {
        lock.lock();
        set(info + 8, get(info + 8) - 1);
        throw;
    }
    lock.lock();
    set(info + 8, get(info + 8) - 1);
    return result;
}
Ea3MessageBuffer::State Ea3MessageBuffer::state() const {
    std::lock_guard<AvsServiceMutex> lock(mutex_);
    auto *base = storage_.get();
    State result{};
    result.active = get(base + 32);
    for (uint32_t i = 0; i < 2; ++i) {
        auto *page = bank(base, i);
        result.front[i] = get(page + 8);
        result.back[i] = get(page + 12);
        result.readers[i] = get(base + 16 * i + 8);
        result.writers[i] = get(base + 16 * i + 12);
    }
    return result;
}
} // namespace rb
