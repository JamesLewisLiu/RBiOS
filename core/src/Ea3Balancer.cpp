#include "rb/Assets.hpp"
#include "rb/Ea3Packages.hpp"
#include <algorithm>
#include <cstring>

namespace rb {
namespace {
uint32_t read(const uint8_t *ptr) {
    uint32_t value;
    std::memcpy(&value, ptr, 4);
    return value;
}
void write(uint8_t *ptr, uint32_t value) {
    std::memcpy(ptr, &value, 4);
}
uint32_t seconds(uint64_t ms) {
    return uint32_t(ms / 1000);
}
} // namespace
Ea3Balancer::Ea3Balancer(AvsBlockHeap &heap, uint16_t tag, std::string_view name, int32_t cycle,
                         bool strict, bool immediate, uint64_t ms)
    : record_(static_cast<uint8_t *>(heap.allocatePrivate(20, AvsBlockHeap::End::high)),
              AvsBlockHeap::Free{&heap}) {
    if (!record_)
        return;
    if (name.find('\0') != name.npos)
        throw Error("Invalid EA3 balancer label");
    const auto hash = legacyMd5Bytes(Bytes(name.begin(), name.end()));
    for (unsigned i = 0; i < 16; i += 2)
        tag ^= uint16_t(hash[i] | uint16_t(hash[i + 1]) << 8);
    std::memcpy(record_.get(), &tag, 2);
    record_.get()[2] = strict;
    record_.get()[3] = immediate;
    setCycle(cycle, ms);
}
Ea3Balancer::~Ea3Balancer() {
    if (record_)
        std::memset(record_.get(), 0, 20);
}
void Ea3Balancer::setCycle(int32_t cycle, uint64_t ms) {
    if (!record_ || cycle <= 0)
        return;
    auto *r = record_.get();
    uint16_t seed;
    std::memcpy(&seed, r, 2);
    write(r + 4, uint32_t(cycle));
    write(r + 8, uint32_t((uint64_t(cycle) * seed) >> 16));
    refresh(seconds(ms));
}
void Ea3Balancer::refresh(uint32_t now) {
    auto *r = record_.get();
    const auto cycle = read(r + 4), offset = read(r + 8), prior = read(r + 12);
    if (!cycle)
        return;
    if (!prior && r[3]) {
        write(r + 16, now);
        return;
    }
    // 10015FF0 uses 32-bit wrap before the unsigned division. A fresh,
    // non-immediate timer uses the strict rule for its first deadline.
    const auto advance = (!prior || r[2]) ? cycle : 2u * cycle - (cycle >> 4);
    const auto ticks = ((prior ? prior : now) - offset + advance) / cycle;
    write(r + 16, offset + ticks * cycle);
}
void Ea3Balancer::mark(uint64_t ms) {
    if (!record_ || !read(record_.get() + 4))
        return;
    write(record_.get() + 12, seconds(ms));
    refresh(seconds(ms));
}
bool Ea3Balancer::due(uint64_t ms) const {
    return record_ && seconds(ms) >= read(record_.get() + 16);
}
uint64_t Ea3Balancer::remaining(uint64_t ms) const {
    if (!record_)
        return 0;
    const auto now = seconds(ms), deadline = read(record_.get() + 16);
    return now >= deadline ? 0 : 1000ull * (deadline - now);
}
std::array<uint8_t, 20> Ea3Balancer::image() const {
    std::array<uint8_t, 20> out{};
    if (record_)
        std::copy_n(record_.get(), out.size(), out.begin());
    return out;
}
} // namespace rb
