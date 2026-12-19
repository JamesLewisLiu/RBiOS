#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace rb {
// An unstarted secure peer. Preparing one must not resolve or contact a host.
// Active stream I/O is separate from the launcher's protocol registration.
class AvsTlsPeer {
public:
    virtual ~AvsTlsPeer() = default;
    virtual void cancel() noexcept = 0;
};
class AvsTlsProvider {
public:
    virtual ~AvsTlsProvider() = default;
    virtual std::unique_ptr<AvsTlsPeer> prepare(const std::string &host, uint16_t port) const = 0;
};
using AvsTlsFactory = std::function<std::unique_ptr<AvsTlsProvider>()>;
} // namespace rb
