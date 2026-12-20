#include "rb/Binary.hpp"
#include "rb/Ea3CachePeers.hpp"
#include <algorithm>
#include <chrono>
#include <cstring>
#ifdef _WIN32
#define NOMINMAX
#include <winsock2.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif

namespace rb {
namespace {
#ifdef _WIN32
using Handle = SOCKET;
using Length = int;
constexpr Handle invalid = INVALID_SOCKET;
void closeHandle(Handle h) {
    closesocket(h);
}
bool nonblocking(Handle h) {
    u_long on = 1;
    return ioctlsocket(h, FIONBIO, &on) == 0;
}
#else
using Handle = int;
using Length = socklen_t;
constexpr Handle invalid = -1;
void closeHandle(Handle h) {
    ::close(h);
}
bool nonblocking(Handle h) {
    const auto prior = fcntl(h, F_GETFL, 0);
    return prior >= 0 && fcntl(h, F_SETFL, prior | O_NONBLOCK) == 0;
}
#endif
// Both AVS 104 and 110 retain protocol zero and allocate a socket record,
// private work and a type-15 token *before* calling the stream driver.
class Stream {
    AvsDescriptors &descriptors;
    AvsPrivateNetwork &network;
    AvsNetworkBootstrap &protocols;
    AvsBlockHeap &heap;
    bool retained = false;
    void *slot = nullptr;
    AvsBlockHeap::Lease work;
    static int32_t dispose(uintptr_t payload) {
        auto &stream = *reinterpret_cast<Stream *>(payload);
        stream.descriptors.replace(stream.token, nullptr, 0);
        stream.token = 0;
        stream.release();
        return 0;
    }
    void release() {
        if (handle != invalid) {
            closeHandle(handle);
            handle = invalid;
        }
        work.reset();
        if (slot) {
            std::lock_guard<AvsServiceMutex> guard(network.socketGuard());
            network.sockets()->release(slot);
            slot = nullptr;
        }
        if (retained) {
            protocols.release(0);
            retained = false;
        }
    }

  public:
    uint32_t token = 0;
    Handle handle = invalid;
    Stream(AvsDescriptors &d, AvsPrivateNetwork &n, AvsNetworkBootstrap &p, AvsBlockHeap &h)
        : descriptors(d), network(n), protocols(p), heap(h) {}
    ~Stream() {
        close();
    }
    Stream(const Stream &) = delete;
    Stream &operator=(const Stream &) = delete;
    void close() {
        if (token)
            descriptors.release(token);
        release();
    }
    bool acquire() {
        if (retained)
            throw Error("Repeated AVS stream acquisition");
        auto entry = protocols.retain(0);
        if (!entry)
            return false;
        retained = true;
        {
            std::lock_guard<AvsServiceMutex> guard(network.socketGuard());
            if (network.sockets())
                slot = network.sockets()->allocate();
        }
        if (slot) {
            work = AvsBlockHeap::Lease(
                static_cast<uint8_t *>(heap.allocatePrivate(int32_t(entry->socketBytes) + 8)),
                AvsBlockHeap::Free{&heap});
            if (work) {
                std::memcpy(work.get(), &entry->sourceID, 4);
                token = descriptors.allocate(15, dispose, reinterpret_cast<uintptr_t>(this));
                if (token)
                    return true;
            }
        }
        release();
        return false;
    }
};
class LocalDriver final : public Ea3CacheListener::Driver {
    Stream listener, peer;
    uint16_t port_ = 0;
    uint32_t deadlineMs = 1000;
    template <class T> bool set(int key, const T &value) {
        return setsockopt(listener.handle, SOL_SOCKET, key, reinterpret_cast<const char *>(&value),
                          sizeof(value)) == 0;
    }

  public:
    LocalDriver(AvsDescriptors &d, AvsPrivateNetwork &n, AvsNetworkBootstrap &p, AvsBlockHeap &h)
        : listener(d, n, p, h), peer(d, n, p, h) {}
    int32_t open() override {
        if (!listener.acquire())
            return -1;
        listener.handle = ::socket(AF_INET, SOCK_STREAM, 0);
        if (listener.handle == invalid || !nonblocking(listener.handle)) {
            listener.close();
            return -1;
        }
        return int32_t(listener.token);
    }
    bool option(unsigned option, uint32_t value) override {
        if (option==9 && value==1) return nonblocking(listener.handle);
        if (option == 4) {
#ifdef _WIN32
            // Windows SO_REUSEADDR can take a live listener's address. A
            // shared port is not permitted in this profile. Report refusal.
            return false;
#else
            return set(SO_REUSEADDR, int(value != 0));
#endif
        }
        if ((option != 2 && option != 3) || !value || value > 600000)
            return false;
        if (option == 3)
            deadlineMs = value;
        const auto key = option == 2 ? SO_SNDTIMEO : SO_RCVTIMEO;
#ifdef _WIN32
        return set(key, DWORD(value));
#else
        timeval timeout{};
        timeout.tv_sec = value / 1000;
        timeout.tv_usec = (value % 1000) * 1000;
        return set(key, timeout);
#endif
    }
    bool bind(uint16_t port) override {
        sockaddr_in local{};
#ifdef __APPLE__
        local.sin_len = sizeof(local);
#endif
        local.sin_family = AF_INET;
        local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        local.sin_port = htons(port);
        if (::bind(listener.handle, reinterpret_cast<const sockaddr *>(&local), sizeof(local)) != 0)
            return false;
        Length size = sizeof(local);
        if (getsockname(listener.handle, reinterpret_cast<sockaddr *>(&local), &size) != 0 ||
            local.sin_family != AF_INET || local.sin_addr.s_addr != htonl(INADDR_LOOPBACK))
            throw Error("EA3 cache listener binding could not be verified");
        port_ = ntohs(local.sin_port);
        return true;
    }
    uint16_t port() const override {
        return port_;
    }
    bool listen(unsigned backlog) override {
        return ::listen(listener.handle, int(backlog)) == 0;
    }
    int32_t accept(uint32_t &address, const std::atomic<bool> &stop) override {
        if (!peer.acquire())
            return int32_t(0x8008000cu);
        const auto status = wait(address, stop);
        if (status <= 0)
            peer.close();
        return status;
    }
    void releasePeer() override {
        peer.close();
    }

  private:
    int32_t wait(uint32_t &address, const std::atomic<bool> &stop) {
        using namespace std::chrono;
        const auto deadline = steady_clock::now() + milliseconds(deadlineMs);
        // Bound the join delay without closing the parent's socket from a
        // different thread. Individual wait slices are not AVS accept calls.
        while (!stop.load()) {
            const auto left = ceil<milliseconds>(deadline - steady_clock::now()).count();
            if (left <= 0)
                break;
            const int ms = int(std::min<int64_t>(left, 20));
#ifdef _WIN32
            WSAPOLLFD record{listener.handle, POLLRDNORM, 0};
            const auto n = WSAPoll(&record, 1, ms);
            if (n < 0 && WSAGetLastError() == WSAEINTR)
                continue;
#else
            pollfd record{listener.handle, POLLIN, 0};
            const auto n = ::poll(&record, 1, ms);
            if (n < 0 && errno == EINTR)
                continue;
#endif
            if (n < 0)
                return -1;
            if (!n)
                continue;
            sockaddr_in remote{};
            Length size = sizeof(remote);
            peer.handle = ::accept(listener.handle, reinterpret_cast<sockaddr *>(&remote), &size);
            if (peer.handle == invalid) {
#ifdef _WIN32
                if (WSAGetLastError() == WSAEWOULDBLOCK)
                    continue;
#else
                if (errno == EAGAIN || errno == EWOULDBLOCK)
                    continue;
#endif
                return -1;
            }
            address = remote.sin_addr.s_addr;
            return int32_t(peer.token);
        }
        return Ea3CacheListener::timeout;
    }
};
} // namespace
std::unique_ptr<Ea3CacheListener::Driver> Ea3CacheListener::loopback(AvsDescriptors &d,
                                                                     AvsPrivateNetwork &n,
                                                                     AvsNetworkBootstrap &p,
                                                                     AvsBlockHeap &h) {
    return std::make_unique<LocalDriver>(d, n, p, h);
}
} // namespace rb
