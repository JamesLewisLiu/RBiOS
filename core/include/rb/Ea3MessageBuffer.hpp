#pragma once
#include "rb/AvsBlockHeap.hpp"
#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace rb {
struct Property;

// EA3 msgbuf. The two arenas store offsets for original four-byte links.
class Ea3MessageBuffer {
  public:
    struct Item {
        std::string name, data;
        uint32_t start, end;
    };
    struct State {
        uint32_t active;
        std::array<uint32_t, 2> front, back, readers, writers;
    };
    static std::unique_ptr<Ea3MessageBuffer> create(AvsDescriptors &, AvsMutexes &, AvsBlockHeap &);
    Ea3MessageBuffer(const Ea3MessageBuffer &) = delete;
    Ea3MessageBuffer &operator=(const Ea3MessageBuffer &) = delete;
    uint32_t mutexToken() const {
        return mutex_.token();
    }
    bool begin();
    bool append(std::string_view name, uint32_t start, uint32_t end, std::string_view data);
    void finish(bool publish);
    // Pass the accepted message method directly. The timed overload takes AVS
    // clock 0 at receipt, in milliseconds. The standalone reader uses wall time.
    bool publishResponse(const Property &method);
    bool publishResponse(const Property &method, uint64_t milliseconds);
    std::vector<Item> snapshot() const;
    State state() const;

  private:
    Ea3MessageBuffer(AvsDescriptors &, AvsMutexes &, AvsBlockHeap::Lease);
    AvsBlockHeap::Lease storage_;
    mutable AvsServiceMutex mutex_;
    int writing_ = -1;
};
} // namespace rb
