#pragma once
#include "rb/Binary.hpp"
#include <array>
#include <functional>
#include <string_view>

namespace rb {
class AvsMountRegistry;

// The first six lists come from the mounted file. Only the final list of
// removals is supplied by the verified module. All comparisons are bytewise.
class OriginalWordFilter {
  public:
    using Removals = std::array<std::string, 29>;
    static Removals readRemovals(const Bytes &module);
    enum class Part { open, parse, append };
    using Before = std::function<void(Part)>;
    enum class Result { idle, openFailed, readFailed, signature, checksum, columns, pairs, ready };
    struct State {
        Result result = Result::idle;
        uint32_t bytes = 0;
        std::array<uint32_t, 7> counts{};
        bool ready() const {
            return result == Result::ready;
        }
    };
    bool load(AvsMountRegistry &, const Removals &, const Before &before = {});
    bool loadBytes(const Bytes &, const Removals &, const Before &before = {});
    State state() const;
    std::string normalize(std::string_view cp932) const;
    bool matches(std::string_view cp932) const;
    const std::vector<std::string> &entries(size_t i) const {
        return lists_.at(i);
    }

  private:
    Result parse(const Bytes &);
    std::array<std::vector<std::string>, 7> lists_;
    uint32_t bytes_ = 0;
    Result result_ = Result::idle;
};
} // namespace rb
