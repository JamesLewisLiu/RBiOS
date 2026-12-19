#include "rb/AvsSntp.hpp"
#include "rb/AvsThreadLocal.hpp"
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <stdexcept>
#ifdef _WIN32
#define NOMINMAX
#include <winsock2.h>
#else
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif

namespace rb {
namespace {
std::optional<uint32_t> option(const Property *node, const char *key, uint8_t type) {
    const auto *field = node ? node->child(key) : nullptr;
    if (!field || field->type != type || field->value.size() != (type == 52 ? 1u : 4u))
        return std::nullopt;
    return uint32_t(field->integers().front());
}

// 10013570: an unreadable or incomplete backup falls back to local time. A
// missing component must not leave just one of the two differences installed.
bool restore(AvsMountRegistry &fs, uint8_t *workspace, AvsSntp::State &state) {
    std::unique_ptr<AvsMountedFile> file;
    if (fs.open("/dev/nvram/sntp.xml", file, 1, 0644) < 0) return false;
    size_t size = 0;
    while (size < 872) {
        const auto n = file->read(workspace + size, uint32_t(872 - size));
        if (n < 0) return false;
        if (!n) break;
        size += size_t(n);
    }
    uint8_t extra;
    if ((size == 872 && file->read(&extra, 1) != 0) || file->close() < 0) return false;
    try {
        const auto doc = PropertyDocument::decode(Bytes(workspace, workspace + size));
        const auto *diff = doc.root.name == "sntp" ? doc.root.child("diff") : nullptr;
        const auto *adj = diff ? diff->child("adj_rtc") : nullptr;
        const auto *ntp = diff ? diff->child("ntp_rtc") : nullptr;
        if (!adj || !ntp || adj->type != 8 || ntp->type != 8 ||
            adj->value.size() != 8 || ntp->value.size() != 8) return false;
        state.adjustedDifference = adj->integers().front();
        state.networkDifference = ntp->integers().front();
        return true;
    } catch (const Error &) { return false; }
}

// Type 15 socket ownership. No traffic API is exposed by this offline adapter.
class OfflineDatagram {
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

    bool timeout(int name, uint32_t ms) const {
        if (ms > 600000) return false; // 1003A3B0 rejects values over ten minutes.
#ifdef _WIN32
        const DWORD value = ms;
        return setsockopt(fd_, SOL_SOCKET, name, reinterpret_cast<const char *>(&value), sizeof(value)) == 0;
#else
        timeval value{};
        value.tv_sec = ms / 1000;
        value.tv_usec = (ms % 1000) * 1000;
        return setsockopt(fd_, SOL_SOCKET, name, &value, sizeof(value)) == 0;
#endif
    }
    void release() {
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
        if (retained_) { protocols_.release(1); retained_ = false; }
    }
    static int32_t dispose(uintptr_t p) {
        auto &socket = *reinterpret_cast<OfflineDatagram *>(p);
        socket.descriptors_.replace(socket.token_, nullptr, 0);
        socket.token_ = 0;
        socket.release();
        return 0;
    }
public:
    OfflineDatagram(AvsDescriptors &d, AvsPrivateNetwork &n, AvsNetworkBootstrap &protocols)
        : descriptors_(d), network_(n), protocols_(protocols) {}
    ~OfflineDatagram() {
        if (token_) descriptors_.release(token_);
        release();
    }
    void open(AvsBlockHeap &heap, AvsSntp::State &state) {
        const auto protocol = protocols_.retain(1);
        if (!protocol) throw Error("SNTP UDP protocol is not registered");
        retained_ = true;
        {
            std::lock_guard<AvsServiceMutex> lock(network_.socketGuard());
            if (network_.sockets()) slot_ = network_.sockets()->allocate();
        }
        if (!slot_) throw Error("SNTP socket pool exhausted");
        work_ = heap.reservePrivate(int32_t(protocol->socketBytes) + 8);
        token_ = descriptors_.allocate(15, dispose, reinterpret_cast<uintptr_t>(this));
        if (!token_) throw Error("SNTP socket descriptor exhausted");
        fd_ = ::socket(AF_INET, SOCK_DGRAM, 0);
        if (fd_ == invalid) throw Error("SNTP cannot create local UDP socket");
        timeout(SO_SNDTIMEO, 0);
        timeout(SO_RCVTIMEO, 0);
        sockaddr_in addr{};
#ifdef __APPLE__
        addr.sin_len = sizeof(addr);
#endif
        addr.sin_family = AF_INET;
        // The source binds an ephemeral wildcard address. Restrict this to
        // loopback until a live network mode is explicitly selected.
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (::bind(fd_, reinterpret_cast<const sockaddr *>(&addr), sizeof(addr)) != 0)
            throw Error("SNTP cannot bind local UDP socket");
        // Only the low 32 bits are passed in the zero-extended option buffer.
        const auto ms = uint32_t(state.config.receive);
        const bool send = timeout(SO_SNDTIMEO, ms);
        const bool receive = timeout(SO_RCVTIMEO, ms);
        state.timeoutsApplied = send && receive;
        state.socket = token_;
    }
};
} // namespace

AvsSntpSettings AvsSntpSettings::read(const Property *sntp, const Resolver &resolver) {
    AvsSntpSettings result;
    result.eaOn = option(sntp, "ea_on", 52).value_or(1) != 0;
    const auto resolve = [&](std::string_view name) {
        ++result.attempts;
        if (resolver) {
            if (auto ip = resolver(name)) result.servers.push_back(*ip);
        }
    };
    if (result.eaOn) {
        const auto *servers = sntp ? sntp->child("servers") : nullptr;
        if (servers) {
            for (const auto &node : servers->children) {
                if (node.name != "addr") continue;
                if (node.type != 11 || node.value.size() > 80)
                    throw Error("SNTP address must be a string fitting 80 bytes");
                auto name = node.string();
                resolve(std::string_view(name.c_str()));
                if (result.servers.size() == 3) break;
            }
        }
        if (result.servers.empty()) {
            resolve("ntp.eamuse.konami.com");
            resolve("ntp.nict.jp");
        }
    }
    result.adjust = option(sntp, "adjust", 52).value_or(1) != 0;
    const auto duration = [&](const char *key, uint64_t &dest) {
        if (const auto seconds = option(sntp, key, 7)) dest = 1000ull * *seconds;
    };
    duration("recv_timeout", result.receive);
    duration("retry_interval1", result.retry1);
    duration("retry_interval2", result.retry2);
    duration("interval", result.interval);
    return result;
}

uint64_t AvsSntpTimeline::sample(uint64_t tick, bool smooth) const {
    // 10012890: all differences, comparisons and intermediate shifts are unsigned.
    const uint64_t elapsed = tick - baseTick, direct = target + elapsed;
    if (!smooth || target == adjusted) return direct;
    if (target > adjusted) return std::min(direct, adjusted + (elapsed * 4) / 3);
    return std::max(direct, adjusted + (elapsed * 2) / 3);
}

struct AvsSntp::Impl {
    AvsBootClock &clock;
    AvsTasks &tasks;
    State info;
    AvsBlockHeap::Lease backup;
    OfflineDatagram socket;
    std::unique_ptr<AvsServiceMutex> guard, writer;
    std::mutex lifecycle;
    std::condition_variable wake;
    bool stopping = false, installed = false, entered = false;

    Impl(AvsDescriptors &d, AvsPrivateNetwork &privateNet, AvsNetworkBootstrap &protocols,
         AvsBootClock &c, AvsTasks &t) : clock(c), tasks(t), socket(d, privateNet, protocols) {}
    ~Impl() {
        if (installed) clock.removeNetworkTime();
        if (info.task) {
            { std::lock_guard<std::mutex> lock(lifecycle); stopping = true; }
            wake.notify_all();
            // The task must leave its wait before stopping the worker pool.
            try { tasks.destroy(info.task); } catch (...) { /* The task result has already been joined. */ }
        }
    }
    static int32_t run(uintptr_t argument) {
        auto &self = *reinterpret_cast<Impl *>(argument);
        std::unique_lock<std::mutex> lock(self.lifecycle);
        // 100120B0, no resolved servers. The initial scan ends without a
        // successful adjustment. No EA3 address can arrive in offline mode.
        self.entered = true;
        self.info.waiting = AvsThreadLocal::currentDescriptor() != 0;
        self.wake.notify_all();
        while (!self.stopping)
            self.wake.wait_for(lock, std::chrono::seconds(1), [&] { return self.stopping; });
        return 0;
    }
    void start(const Property *node, AvsDescriptors &d, AvsMutexes &m, AvsBlockHeap &heap,
               AvsMountRegistry &registry) {
        info.config = AvsSntpSettings::read(node);
        backup = heap.reservePrivate(872, AvsBlockHeap::End::high);
        socket.open(heap, info);
        guard = std::make_unique<AvsServiceMutex>(d, m, "SNTP state");
        info.mutex = guard->token();
        writer = std::make_unique<AvsServiceMutex>(d, m, "SNTP backup");
        info.writeMutex = writer->token();
        info.restored = restore(registry, backup.get(), info);
        auto &time = info.timeline;
        if (info.restored) {
            time.adjusted = clock.milliseconds(5) + uint64_t(info.networkDifference);
            time.baseTick = clock.milliseconds(6);
        } else {
            time.baseTick = clock.milliseconds(6);
            time.adjusted = clock.milliseconds(5);
        }
        time.target = time.adjusted;
        const auto task = tasks.create(run, reinterpret_cast<uintptr_t>(this), 4096, 1);
        if (task <= 0) throw Error("SNTP task admission failed");
        info.task = uint32_t(task);
        clock.installNetworkTime([this](unsigned index) {
            std::lock_guard<AvsServiceMutex> lock(*guard);
            return info.timeline.sample(clock.milliseconds(6), index == 1);
        });
        installed = true;
        std::unique_lock<std::mutex> lock(lifecycle);
        if (!wake.wait_for(lock, std::chrono::seconds(5), [&] { return entered; }) || !info.waiting)
            throw Error("SNTP task did not enter with AVS TLS");
    }
};
AvsSntp::AvsSntp(const Property *node, AvsDescriptors &d, AvsMutexes &m, AvsBlockHeap &heap,
                 AvsPrivateNetwork &privateNet, AvsNetworkBootstrap &protocols, AvsMountRegistry &registry,
                 AvsBootClock &clock, AvsTasks &tasks)
    : impl_(std::make_unique<Impl>(d, privateNet, protocols, clock, tasks)) {
    impl_->start(node, d, m, heap, registry);
}
AvsSntp::~AvsSntp() = default;
bool AvsSntp::waitForInitialScan() const {
    std::unique_lock<std::mutex> lock(impl_->lifecycle);
    impl_->wake.wait(lock,[&]{ return impl_->info.waiting || impl_->stopping; });
    return impl_->info.waiting && !impl_->stopping;
}
AvsSntp::State AvsSntp::state() const {
    std::lock_guard<std::mutex> lock(impl_->lifecycle);
    return impl_->info;
}
} // namespace rb
