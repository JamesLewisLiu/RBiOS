#include "rb/AvsOfflineDatagram.hpp"
#include "rb/Binary.hpp"
#include <cstring>
#include <mutex>
#ifdef _WIN32
#define NOMINMAX
// clang-format off: Winsock must precede Windows, and ICMP depends on IP Helper.
#include <winsock2.h>
#include <windows.h>
#include <iphlpapi.h>
#include <icmpapi.h>
// clang-format on
#else
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif

namespace rb {
// Type 15 socket ownership. No traffic API is exposed by this offline adapter.
struct AvsOfflineDatagram::Impl {
#ifdef _WIN32
    using Handle = SOCKET;
    static constexpr Handle invalid = INVALID_SOCKET;
#else
    using Handle = int;
    static constexpr Handle invalid = -1;
#endif
    AvsDescriptors &descriptors_;
    AvsPrivateNetwork &network_;
    AvsNetworkBootstrap &protocols_;
    void *slot_ = nullptr;
    AvsBlockHeap::Lease work_;
    Handle fd_ = invalid;
    uint32_t token_ = 0;
    bool retained_ = false;
    Kind kind_ = Kind::udp;
#ifdef _WIN32
    HANDLE control_ = INVALID_HANDLE_VALUE;
#endif

    bool timeout(int name, uint32_t ms) const {
        if (ms > 600000)
            return false; // 1003A3B0 rejects values over ten minutes.
#ifdef _WIN32
        const DWORD value = ms;
        return setsockopt(fd_, SOL_SOCKET, name, reinterpret_cast<const char *>(&value),
                          sizeof(value)) == 0;
#else
        timeval value{};
        value.tv_sec = ms / 1000;
        value.tv_usec = (ms % 1000) * 1000;
        return setsockopt(fd_, SOL_SOCKET, name, &value, sizeof(value)) == 0;
#endif
    }
    void release() {
#ifdef _WIN32
        if (control_ != INVALID_HANDLE_VALUE) {
            IcmpCloseHandle(control_);
            control_ = INVALID_HANDLE_VALUE;
        }
#endif
        if (fd_ != invalid) {
#ifdef _WIN32
            closesocket(fd_);
#else
            ::close(fd_);
#endif
            fd_ = invalid;
        }
        work_.reset();
        if (slot_) {
            std::lock_guard<AvsServiceMutex> lock(network_.socketGuard());
            network_.sockets()->release(slot_);
            slot_ = nullptr;
        }
        if (retained_) {
            protocols_.release(uint32_t(kind_));
            retained_ = false;
        }
    }
    static int32_t dispose(uintptr_t p) {
        auto &socket = *reinterpret_cast<Impl *>(p);
        socket.descriptors_.replace(socket.token_, nullptr, 0);
        socket.token_ = 0;
        socket.release();
        return 0;
    }
    Impl(AvsDescriptors &d, AvsPrivateNetwork &n, AvsNetworkBootstrap &protocols)
        : descriptors_(d), network_(n), protocols_(protocols) {}
    ~Impl() {
        if (token_)
            descriptors_.release(token_);
        release();
    }
    void open(AvsBlockHeap &heap, Kind kind) {
        if (retained_ || token_)
            throw Error("Duplicate offline datagram request");
        kind_ = kind;
        const auto protocol = protocols_.retain(uint32_t(kind));
        if (!protocol)
            throw Error(kind == Kind::icmp ? "AVS diagnostic protocol is not registered"
                                           : "AVS UDP protocol is not registered");
        retained_ = true;
        {
            std::lock_guard<AvsServiceMutex> lock(network_.socketGuard());
            if (network_.sockets())
                slot_ = network_.sockets()->allocate();
        }
        if (!slot_)
            throw Error("AVS datagram socket pool exhausted");
        work_ = heap.reservePrivate(int32_t(protocol->socketBytes) + 8);
        std::memcpy(work_.get(), &protocol->sourceID, 4);
        token_ = descriptors_.allocate(15, dispose, reinterpret_cast<uintptr_t>(this));
        if (!token_)
            throw Error("AVS datagram descriptor exhausted");
#ifdef _WIN32
        // The portable host uses the OS diagnostic handle, not an elevated
        // raw socket. No API for sending an echo request is called.
        if (kind == Kind::icmp) {
            control_ = IcmpCreateFile();
            if (control_ == INVALID_HANDLE_VALUE)
                throw Error("Native ICMP diagnostics unavailable");
            return;
        }
#endif
        // Darwin supports a datagram ICMP endpoint. Do not request raw
        // packet privileges or silently substitute UDP if it is unavailable.
        fd_ = ::socket(AF_INET, SOCK_DGRAM, kind == Kind::icmp ? IPPROTO_ICMP : IPPROTO_UDP);
        if (fd_ == invalid)
            throw Error(kind == Kind::icmp ? "Native ICMP diagnostics unavailable"
                                           : "AVS UDP creation failed");
        timeout(SO_SNDTIMEO, 0);
        timeout(SO_RCVTIMEO, 0);
    }
    bool enableOption(unsigned option) {
        if (!token_ || kind_ != Kind::udp)
            return false;
        if (option == 9) {
#ifdef _WIN32
            u_long on = 1;
            return ioctlsocket(fd_, FIONBIO, &on) == 0;
#else
            const auto flags = fcntl(fd_, F_GETFL, 0);
            return flags >= 0 && fcntl(fd_, F_SETFL, flags | O_NONBLOCK) == 0;
#endif
        }
        if (option != 0)
            return false;
        // Option 0 enables the socket flag only. There is no send API.
        const int on = 1;
        return setsockopt(fd_, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char *>(&on),
                          sizeof(on)) == 0;
    }
    bool bindLoopback(uint16_t port) {
        if (!token_ || kind_ != Kind::udp)
            return false;
        sockaddr_in addr{};
#ifdef __APPLE__
        addr.sin_len = sizeof(addr);
#endif
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (::bind(fd_, reinterpret_cast<const sockaddr *>(&addr), sizeof(addr)) != 0)
            return false;
#ifdef _WIN32
        int size = sizeof(addr);
#else
        socklen_t size = sizeof(addr);
#endif
        return getsockname(fd_, reinterpret_cast<sockaddr *>(&addr), &size) == 0 &&
               addr.sin_family == AF_INET && addr.sin_addr.s_addr == htonl(INADDR_LOOPBACK) &&
               (!port || ntohs(addr.sin_port) == port);
    }
    bool bindClock(uint32_t ms) {
        if (!bindLoopback(0))
            throw Error("SNTP cannot bind local UDP socket");
        const bool send = timeout(SO_SNDTIMEO, ms);
        const bool receive = timeout(SO_RCVTIMEO, ms);
        return send && receive;
    }
};
AvsOfflineDatagram::AvsOfflineDatagram(AvsDescriptors &d, AvsPrivateNetwork &net,
                                       AvsNetworkBootstrap &protocols)
    : impl_(std::make_unique<Impl>(d, net, protocols)) {}
AvsOfflineDatagram::~AvsOfflineDatagram() = default;
uint32_t AvsOfflineDatagram::open(AvsBlockHeap &heap, Kind kind) {
    if (impl_->token_)
        throw Error("Duplicate AVS datagram open");
    try {
        impl_->open(heap, kind);
    } catch (...) {
        if (impl_->token_)
            impl_->descriptors_.release(impl_->token_);
        impl_->release();
        throw;
    }
    return impl_->token_;
}
uint32_t AvsOfflineDatagram::token() const {
    return impl_->token_;
}
bool AvsOfflineDatagram::enableOption(unsigned n) {
    return impl_->enableOption(n);
}
bool AvsOfflineDatagram::bindLoopback(uint16_t port) {
    return impl_->bindLoopback(port);
}
bool AvsOfflineDatagram::bindClock(uint32_t ms) {
    return impl_->bindClock(ms);
}
} // namespace rb
