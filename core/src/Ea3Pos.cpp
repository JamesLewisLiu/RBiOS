#include "rb/Ea3Pos.hpp"
#include "rb/AvsConfigImport.hpp"
#include "rb/AvsPropertyPath.hpp"
#include <algorithm>
#include <cstring>
#include <iterator>
#include <mutex>
#include <utility>

namespace rb {
namespace {
// EA3 10053820. Index zero is rejected before conversion.
constexpr std::pair<uint8_t, uint8_t> ratios[] = {
    {0, 0}, {1, 1}, {1, 2}, {1, 3}, {1, 4},  {1, 5},  {1, 6},  {1, 7},  {2, 1},  {2, 3},  {2, 5},
    {3, 1}, {3, 2}, {3, 4}, {4, 1}, {4, 3},  {4, 5},  {5, 1},  {5, 2},  {6, 1},  {6, 5},  {7, 1},
    {7, 2}, {8, 1}, {8, 3}, {9, 1}, {10, 1}, {11, 1}, {12, 1}, {13, 1}, {14, 1}, {15, 1}, {16, 1}};
const Property &required(const Property &root, const std::string &path) {
    const auto found = referAvsProperty(root, path);
    if (found.error != AvsPathError::none || found.attribute || !found.node)
        throw Error("Missing EA3 POS reference");
    return *found.node;
}
std::string text(const Property &node, size_t capacity) {
    if (node.type != 11 || node.value.empty() || node.value.size() > capacity || node.value.back())
        throw Error("Invalid EA3 POS string field");
    return node.string();
}
std::string field(const uint8_t *start, size_t capacity) {
    const auto *end = std::find(start, start + capacity, 0);
    if (end == start + capacity)
        throw Error("Unterminated EA3 POS reference");
    return {start, end};
}
uint8_t option(const Property &root, const std::string &path) {
    const auto &value = required(root, path);
    if (value.type != 3 || value.value.size() != 1)
        throw Error("Invalid EA3 POS option type");
    return value.value.front();
}
constexpr AvsConfigField consumeFields[] = {{10, 0, 50, "event", 0, ""},
                                            {10, 50, 64, "player_ref", 0, nullptr, true},
                                            {10, 114, 64, "credit_ref", 0, nullptr, true}};
constexpr AvsConfigField slotFields[] = {{3, 130, 1, "slot", 0, nullptr, true},
                                         {10, 0, 64, "player_ref", 0, nullptr, true},
                                         {10, 64, 64, "coin_credit_ref", 0, nullptr, true}};
} // namespace
Ea3Pos::Ea3Pos(AvsDescriptors &d, AvsMutexes &m, AvsBlockHeap &heap, Ea3PrimaryClient &client,
               const Property &root, uint32_t slotCount, uint32_t optionCapacity,
               const Loader &load, const BeforePart &before)
    : mutex_(d, m, "EA3 POS"), client_(client), capacity_(uint8_t(slotCount + 1)) {
    if (!capacity_)
        throw Error("Invalid EA3 POS slot count");
    slots_ = heap.reservePrivate(24 * capacity_, AvsBlockHeap::End::high);
    if (before)
        before(Part::configuration);
    const auto &coin = required(root, "pos/coin");
    stat_ = packedPropertyStat(coin);
    configuration_ = heap.reservePrivate(int32_t(stat_.arenaBytes), AvsBlockHeap::End::high);
    // 1000D580 clones the complete subtree. Properties and native-width links
    // are held separately; the original stat size is charged to the AVS heap.
    configRoot_.children.push_back(coin);
    if (before)
        before(Part::options);
    if (!load || !optionCapacity || optionCapacity > INT32_MAX)
        throw Error("Invalid EA3 POS option workspace");
    optionWork_ = heap.reservePrivate(int32_t(optionCapacity), AvsBlockHeap::End::high);
    auto options = load({optionWork_.get(), optionCapacity});
    if (!options)
        throw Error("EA3 POS coin options could not be loaded");
    if (packedPropertyStat(options->root).minimumBytes > optionCapacity)
        throw Error("EA3 POS option property exceeds workspace");
    optionsRoot_.children.push_back(std::move(options->root));
    if (before)
        before(Part::rules);
    std::memset(slots_.get(), 0, 24 * capacity_);
    visit(configRoot_.children.front(), "/coin");
    freeplay_ = option(optionsRoot_, text(required(configRoot_, "/coin/freeplay_ref"), 64));
}
Ea3Pos::Slot Ea3Pos::slot(size_t id) const {
    if (id >= capacity_)
        throw std::out_of_range("EA3 POS slot");
    const auto *p = slots_.get() + 24 * id;
    return {p[22], p[20], p[21]};
}
namespace {
uint32_t slotWord(const uint8_t *p) {
    uint32_t value;
    std::memcpy(&value,p,4);
    return value;
}
void setSlotWord(uint8_t *p,uint32_t value) {
    std::memcpy(p,&value,4);
}
}
uint32_t Ea3Pos::creditsLocked(unsigned player) const {
    uint32_t total = 0;
    for (unsigned i = 1; i < capacity_; ++i) {
        const auto *p = slots_.get()+24*i;
        if (p[22] == player && p[20]) total += slotWord(p+8);
    }
    return total;
}
uint32_t Ea3Pos::credits(unsigned player) {
    std::lock_guard<AvsServiceMutex> guard(mutex_);
    return creditsLocked(player);
}
std::optional<Ea3Pos::Balance> Ea3Pos::balance(std::string_view path) {
    // 100233B7 and 1002346A query the same slot via 10023510.
    // Credits span the player, fractional pulses belong to the slot.
    std::lock_guard<AvsServiceMutex> guard(mutex_);
    if (freeplay_) return Balance{};
    for (const auto &rule : rules_) {
        if (rule.path != path || rule.kind != Rule::Kind::coin || !rule.slotCount) continue;
        auto *p = slots_.get()+24*rule.slots[0];
        if (!p[22]) return Balance{};
        return Balance{creditsLocked(p[22]),slotWord(p)+slotWord(p+4)};
    }
    return std::nullopt;
}
std::optional<bool> Ea3Pos::canConsume(std::string_view path) {
    // Ordinal 32 selector 3 -> 100230E7 -> 100235A0.
    std::lock_guard<AvsServiceMutex> guard(mutex_);
    for (const auto &rule : rules_)
        if (rule.path == path && rule.kind == Rule::Kind::consume)
            return freeplay_ || creditsLocked(rule.player) >= rule.credits;
    return std::nullopt;
}
bool Ea3Pos::postLocal(std::string_view path) {
    std::lock_guard<AvsServiceMutex> guard(mutex_);
    const auto it = std::find_if(rules_.begin(),rules_.end(),[&](const auto &r){return r.path == path;});
    if (it == rules_.end()) return false;
    if (it->kind != Rule::Kind::consume) {
        // 10024E60 combines coin and service pulses, spending service pulses first.
        for (unsigned j = 0; j < it->slotCount; ++j) {
            auto *p = slots_.get()+24*it->slots[j];
            uint32_t coins = slotWord(p), service = slotWord(p+4);
            if (it->kind == Rule::Kind::coin) ++coins;
            else ++service;
            if (coins+service >= p[20]) {
                const auto used = std::min(service,uint32_t(p[20]));
                service -= used;
                coins -= p[20]-used;
                setSlotWord(p+8,slotWord(p+8)+p[21]);
                setSlotWord(p+12,slotWord(p+12)+420u*(p[20]-used));
                setSlotWord(p+16,slotWord(p+16)+420u*used);
            }
            setSlotWord(p,coins);
            setSlotWord(p+4,service);
        }
        return true;
    }
    // 10024F30 checks the aggregate before changing any of the player's slots.
    if (freeplay_) return true;
    unsigned remaining = it->credits;
    if (creditsLocked(it->player) < remaining) return false;
    for (unsigned i = 1; remaining && i < capacity_; ++i) {
        auto *p = slots_.get()+24*i;
        if (p[22] != it->player) continue;
        const auto count = std::min(remaining,slotWord(p+8));
        const auto units = count*(420u*p[20]/p[21]);
        const auto service = std::min(units,slotWord(p+16));
        setSlotWord(p+8,slotWord(p+8)-count);
        setSlotWord(p+12,slotWord(p+12)-(units-service));
        setSlotWord(p+16,slotWord(p+16)-service);
        remaining -= count;
    }
    return remaining == 0;
}
Ea3Pos::Binding Ea3Pos::resolveSlot(const Property &entry) const {
    std::array<uint8_t, 134> image{};
    for (const auto &f : slotFields)
        importAvsConfigField(&entry, f, image.data(), image.size());
    // Pass two uses the option document, not the cloned event configuration.
    const auto player = option(optionsRoot_, field(image.data(), 64));
    const auto index = option(optionsRoot_, field(image.data() + 64, 64));
    const auto id = image[130];
    if (!index || index >= std::size(ratios))
        throw Error("Invalid EA3 coin conversion index");
    if (!id || id >= capacity_ || !player || player >= capacity_)
        throw Error("Invalid EA3 coin slot or player");
    const auto [from, to] = ratios[index];
    return {id, {player, from, to}};
}
void Ea3Pos::registerRule(Rule &rule, const std::array<Binding, 4> &pending) {
    // 10023B00 registers the name after validation, before checking whether
    // another rule has already bound this slot. A failed name add is nonfatal.
    if (!client_.registerEventName(rule.event))
        ++nameFailures_;
    for (unsigned i = 0; i < rule.slotCount; ++i) {
        const auto [id, settings] = pending[i];
        rule.slots[i] = id;
        const auto [player, from, to] = settings;
        auto *record = slots_.get() + 24 * id;
        if (record[22] && (record[22] != player || record[20] != from || record[21] != to))
            throw Error("Conflicting EA3 coin slot mappings");
        record[22] = player;
        record[20] = from;
        record[21] = to;
    }
    rules_.push_back(std::move(rule));
}
void Ea3Pos::visit(const Property &parent, const std::string &path) {
    for (const auto &entry : parent.children) {
        const auto full = path + "/" + entry.name;
        if (entry.name.size() > 36 || full.size() >= 64)
            throw Error("EA3 POS event path too long");
        const auto *type = entry.child("type");
        if (type) {
            const auto kind = text(*type, 16);
            Rule rule{};
            std::array<Binding, 4> pending{};
            rule.path = full;
            if (kind == "consume") {
                std::array<uint8_t, 180> image{};
                for (const auto &f : consumeFields)
                    importAvsConfigField(&entry, f, image.data(), image.size());
                rule.kind = Rule::Kind::consume;
                rule.event = field(image.data(), 50);
                rule.player = option(optionsRoot_, field(image.data() + 50, 64));
                rule.credits = option(optionsRoot_, field(image.data() + 114, 64));
                if (!rule.player || rule.player >= capacity_)
                    throw Error("Invalid EA3 POS player reference");
            } else if (kind == "throw") {
                const auto source = text(required(entry, "src"), 16);
                const auto *name = entry.child("event");
                if (name && name->type == 11 && !name->value.empty() && name->value.size() <= 50 &&
                    !name->value.back())
                    rule.event = name->string();
                if (source == "coin") {
                    rule.kind = Rule::Kind::coin;
                    pending[0] = resolveSlot(entry);
                    rule.slotCount = 1;
                } else if (source == "service") {
                    rule.kind = Rule::Kind::service;
                    for (const auto &ref : entry.children)
                        if (ref.name == "coin_event") {
                            const auto &target = required(configRoot_, text(ref, 64));
                            if (text(required(target, "type"), 64) != "throw" ||
                                text(required(target, "src"), 64) != "coin")
                                throw Error("Bad EA3 service-to-coin reference");
                            if (rule.slotCount < rule.slots.size())
                                pending[rule.slotCount++] = resolveSlot(target);
                        }
                } else
                    throw Error("Unsupported EA3 POS source");
            } else
                throw Error("Unsupported EA3 POS event type");
            registerRule(rule, pending);
        }
        visit(entry, full);
    }
}
} // namespace rb
