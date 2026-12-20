#include "rb/OriginalProcessMail.hpp"
#include "rb/Binary.hpp"
#include <cstring>

namespace rb {
namespace {
uint32_t word(const uint8_t *p) {
    uint32_t v;
    std::memcpy(&v, p, 4);
    return v;
}
} // namespace
static_assert(sizeof(OriginalProcessMail::Message) == OriginalProcessMail::stride);
static_assert(sizeof(OriginalProcessMail::Transition) == 24);
bool OriginalProcessMail::Queue::append(Message m) {
    // 10068BF0: kind zero and the sentinel are rejected. Negative relative
    // IDs are filtered by the router, not the enqueue operation.
    if (!m.kind || m.id == empty)
        return false;
    for (uint32_t i = 0; i < capacity; ++i) {
        auto *p = data_ + i * stride;
        if (word(p + 4) == empty) {
            std::memcpy(p, &m, sizeof(m));
            return true;
        }
    }
    return false;
}
std::optional<OriginalProcessMail::Message> OriginalProcessMail::Queue::remove(uint32_t i) {
    auto *p = data_ + stride * i;
    Message m;
    std::memcpy(&m, p, stride);
    if (m.id == empty)
        return std::nullopt;
    if (i + 1 < capacity)
        std::memmove(p, p + stride, (capacity - i - 1) * stride);
    const Message tail{0, empty, 0};
    std::memcpy(data_ + (capacity - 1) * stride, &tail, stride);
    return m;
}
std::optional<OriginalProcessMail::Message> OriginalProcessMail::Queue::next() {
    return remove(0); // 100688E0
}
std::optional<OriginalProcessMail::Message> OriginalProcessMail::Queue::take(uint32_t id) {
    // 10068A30: stop at the first empty row, not at the end of the vector.
    for (uint32_t i = 0; i < capacity; ++i) {
        const auto target = word(data_ + i * stride + 4);
        if (target == empty)
            break;
        if (target == id)
            return remove(i);
    }
    return std::nullopt;
}
void OriginalProcessMail::Queue::discard(uint32_t id) {
    while (take(id)) {
    }
}
void OriginalProcessMail::Queue::clear() {
    const Message row{0, empty, 0};
    for (uint32_t i = 0; i < capacity; ++i)
        std::memcpy(data_ + i * stride, &row, stride);
}
bool OriginalProcessMail::activate(uint32_t id) {
    if (!outgoing.append({2, id, 0}))
        return false;
    outgoing.append({1, id, payload});
    return true;
}
bool OriginalProcessMail::replace(uint32_t self, const uint8_t *seq, uint32_t current, uint32_t id,
                                  uint32_t arg) {
    // 10068350: resolve relative targets against the last initialized scene.
    if (id == 0x80000000u)
        id = word(seq + 16);
    else if (id == UINT32_MAX)
        id = current - 1;
    else if (id == UINT32_MAX - 1)
        id = current + 1;
    transfer_ = {word(seq), arg, 1, word(seq + 8), word(seq + 12), self};
    return outgoing.append({3, self, 0}) && activate(id);
}
bool OriginalProcessMail::push(uint32_t self, uint8_t *seq, uint32_t child, uint32_t arg,
                               bool keepDrawing) {
    // 10068250: no rollback on a full mailbox, even for the sequence field.
    transfer_ = {word(seq), arg, 2, self, empty, empty};
    std::memcpy(seq + 12, &child, 4);
    if (!outgoing.append({4, self, 0}))
        return false;
    if (keepDrawing)
        outgoing.append({7, self, 0});
    return activate(child);
}
bool OriginalProcessMail::returnTo(uint32_t self, uint32_t parent) {
    if (!outgoing.append({3, self, 0}))
        return false;
    if (outgoing.append({5, parent, 0}))
        outgoing.append({1, parent, payload});
    return true;
}
bool OriginalProcessMail::pop(uint32_t self, const uint8_t *seq, uint32_t arg) {
    transfer_ = {word(seq), arg, 3, empty, empty, empty}; // 10068190
    return returnTo(self, word(seq + 8));
}
bool OriginalProcessMail::unwind(uint32_t self, const uint8_t *seq, uint32_t target, uint32_t arg) {
    if (target == word(seq + 8))
        return pop(self, seq, arg);
    transfer_ = {word(seq), arg, 4, target, empty, empty}; // 100680C0
    return returnTo(self, word(seq + 8));
}
const OriginalProcessMail::Transition *OriginalProcessMail::receive(uint32_t id) {
    const auto m = incoming.take(id);
    if (!m || m->kind != 1)
        return nullptr;
    if (m->value != payload)
        throw Error("Unsupported game process payload");
    return &transfer_;
}
} // namespace rb
