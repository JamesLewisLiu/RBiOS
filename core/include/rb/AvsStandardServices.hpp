#pragma once
#include "rb/AvsBlockHeap.hpp"
#include "rb/Property.hpp"
#include <array>
#include <cstdio>
#include <string_view>

namespace rb {
// AVS owns the descriptor bindings and private work areas, not the host streams.
class AvsStandardStreams {
public:
    struct Stream {
        std::FILE *handle = nullptr;
        uint32_t mode = 0;
        AvsBlockHeap::Lease work;
    };
    AvsStandardStreams(AvsDescriptors &, AvsBlockHeap &,
                       std::array<std::FILE *, 3> handles = {stdin, stdout, stderr});
    ~AvsStandardStreams();
    const Stream *lookup(uint32_t token) const;
    static constexpr uint32_t firstToken = 12u << 17;
private:
    static int32_t close(uintptr_t);
    void detach();
    AvsDescriptors &descriptors_;
    AvsBlockHeap::Lease filesystem_, mount_;
    std::array<Stream, 3> streams_{};
};

// The fixed AVS 2.15.8 environment has a private property arena even though
// standard malloc has already been initialized by this point.
class AvsBootEnvironment {
public:
    AvsBootEnvironment(AvsBlockHeap &, bool product);
    const Property &root() const { return root_; }
    // Bounded initial insertion only, not a host process environment variable.
    void addString(std::string_view group, std::string_view key, std::string_view value);
    void setProfileString(std::string_view key, std::string_view value);
    uint32_t randomState() const { return seed_; }
private:
    uint32_t seed_ = 1103515245;
    AvsBlockHeap::Lease storage_;
    Property root_;
    size_t text_ = 576, nodes_ = 3320 - 48;
};
} // namespace rb
