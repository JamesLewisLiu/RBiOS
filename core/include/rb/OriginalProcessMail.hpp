#pragma once
#include <array>
#include <cstdint>
#include <optional>

namespace rb {
// CProcessMail keeps two different 16-row vectors. They never trade places.
// The dispatcher owns their storage and outlives this non-owning view.
class OriginalProcessMail {
  public:
    static constexpr uint32_t empty = 0x7fffffff, payload = 0x10371fb4;
    static constexpr uint32_t capacity = 16, stride = 12;
    struct Message {
        uint32_t kind, id, value;
    };
    struct Transition {
        uint32_t tag, argument, mode, parent, child, previous;
    };
    class Queue {
        uint8_t *data_;
        std::optional<Message> remove(uint32_t index);

      public:
        explicit Queue(uint8_t *data) : data_(data) {}
        bool append(Message);
        std::optional<Message> next();
        std::optional<Message> take(uint32_t id);
        void discard(uint32_t id);
        void clear();
    };
    Queue outgoing, incoming;
    OriginalProcessMail(uint8_t *out, uint8_t *in) : outgoing(out), incoming(in) {}
    // All transition messages reference ONE six-word record per game.
    // The original writes it before attempting any of the individual posts.
    const Transition &transition() const {
        return transfer_;
    }
    bool replace(uint32_t self, const uint8_t *sequence, uint32_t current, uint32_t id,
                 uint32_t argument);
    bool push(uint32_t self, uint8_t *sequence, uint32_t child, uint32_t argument,
              bool keepDrawing);
    bool pop(uint32_t self, const uint8_t *sequence, uint32_t argument);
    bool unwind(uint32_t self, const uint8_t *sequence, uint32_t target, uint32_t argument);
    const Transition *receive(uint32_t id);

  private:
    Transition transfer_{0, 0, 0, empty, empty, empty};
    bool activate(uint32_t id);
    bool returnTo(uint32_t self, uint32_t parent);
};
} // namespace rb
