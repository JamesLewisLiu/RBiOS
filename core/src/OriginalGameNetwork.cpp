#include "rb/OriginalGameNetwork.hpp"
#include "rb/OriginalGameXrpc.hpp"
#include "rb/CPU.hpp"
#include "rb/AvsChecksum.hpp"
#include "rb/AvsOfflineDatagram.hpp"
#include "rb/Ea3CachePeers.hpp"
#include "rb/Protocol.hpp"
#include <algorithm>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <utility>

namespace rb {
namespace {
using Network = OriginalGameNetwork;
using Kind = Network::Kind;
// Driver lifetime belongs to the registered AVS thread. Both sockets bind
// to 127.0.0.1 even though the Windows request specifies INADDR_ANY.
class LocalDriver final : public Network::Driver {
    AvsDescriptors &descriptors;
    AvsPrivateNetwork &network;
    AvsNetworkBootstrap &protocols;
    AvsBlockHeap &heap;
    std::unique_ptr<AvsOfflineDatagram> udp;
    std::unique_ptr<Ea3CacheListener::Driver> tcp;
    int32_t stream = -1;
    bool datagram(int32_t id) const {
        return udp && id > 0 && udp->token() == uint32_t(id);
    }

  public:
    LocalDriver(AvsDescriptors &d, AvsPrivateNetwork &n, AvsNetworkBootstrap &p, AvsBlockHeap &h)
        : descriptors(d), network(n), protocols(p), heap(h) {}
    int32_t open(Kind kind) override {
        try {
            if (kind == Kind::datagram) {
                if (udp)
                    return -1;
                auto next = std::make_unique<AvsOfflineDatagram>(descriptors, network, protocols);
                auto token = next->open(heap, AvsOfflineDatagram::Kind::udp);
                udp = std::move(next);
                return int32_t(token);
            }
            if (tcp)
                return -1;
            auto next = Ea3CacheListener::loopback(descriptors, network, protocols, heap);
            stream = next->open();
            if (stream > 0)
                tcp = std::move(next);
            return stream;
        } catch (const Error &) {
            return -1;
        }
    }
    int32_t bind(int32_t id, uint16_t port) override {
        if (datagram(id))
            return udp->bindLoopback(port) ? 0 : -1;
        return tcp && stream == id && tcp->bind(port) ? 0 : -1;
    }
    int32_t enable(int32_t id, unsigned option) override {
        if (datagram(id))
            return udp->enableOption(option) ? 0 : -1;
        return tcp && stream == id && tcp->option(option, 1) ? 0 : -1;
    }
    int32_t listen(int32_t id, unsigned backlog) override {
        return tcp && stream == id && tcp->listen(backlog) ? 0 : -1;
    }
    void close(int32_t id) noexcept override {
        if (datagram(id))
            udp.reset();
        if (tcp && stream == id) {
            tcp.reset();
            stream = -1;
        }
    }
};
void put(uint8_t *p, uint32_t n) {
    std::memcpy(p, &n, 4);
}
void half(uint8_t *p, uint16_t n) {
    std::memcpy(p, &n, 2);
}
uint32_t word(const uint8_t *p) {
    uint32_t n;
    std::memcpy(&n, p, 4);
    return n;
}
// Original handler identities are metadata only. No address is converted
// into a host code pointer. Packet execution is not part of registration.
constexpr uint32_t streamMethods[] = {0x1007b9a0, 0x1007b970, 0x1007c980, 0x1007aaf0,
                                      0x1007bd00, 0x1007b920, 0x1007b8b0, 0x1007b820,
                                      0x1007b7d0, 0x1007b790, 0x1007b730, 0x10028b90};
constexpr uint32_t datagramMethods[] = {0x1007bba0, 0x1007ba80, 0x1007c900, 0x1007c880,
                                        0x1007c7f0, 0x1007c780, 0x1007c710, 0x1007b460};
constexpr uint32_t model = uint32_t('M') | (uint32_t('B') << 8) | (uint32_t('R') << 16);
} // namespace

// 1005C390 supplies the existing EA3 owner to 100A2270. Only the
// interface projection and game-service state belong to this adapter.
bool OriginalGameNetwork::initializeService(AvsArenaSpan publication,bool enabled,const Query &query,
                                             ServicePoll &poll,const ServiceInit &init) {
    if (!publication.data || publication.size<680 || !query || !poll.read || poll.started)
        throw Error("Invalid game service initialization");
    auto *p=publication.data;
    p[0]=1;
    p[1]=uint8_t(enabled);
    p[2]=0;
    std::array<uint8_t,112> interfaces{};
    const auto length=query(7,{interfaces.data(),interfaces.size()});
    if (length < 28) interfaces.fill(0);
    std::copy_n(interfaces.data(),28,p+540);
    query(8,{p+568,4});
    const auto address=word(p+548);
    if (enabled && (!address || (address & 0xffffu)==0xfea9u)) {
        put(p+16,2000);
        p[3]=1;
    }
    // 100A1B10 waits even if service is disabled or the interface failed.
    auto boot=poll.read(11);
    while (!boot.phase) {
        if (!init.wait) throw Error("Missing EA3 startup wait");
        init.wait();
        boot=poll.read(11);
    }
    if (enabled && boot.code) {
        if (!p[3]) {
            put(p+16,boot.code);
            put(p+20,boot.detail);
        }
    } else {
        put(p+16,0);
        put(p+20,0);
    }
    const bool bound=init.bindRequests && init.bindRequests();
    poll.started=true;
    return bound && !p[3] && !(enabled && boot.code);
}

// 100A1FA0 consumes two independent EA3 publications. The prior error
// survives ticks where neither ordinal replaces it.
void OriginalGameNetwork::pollService(AvsArenaSpan publication,const ServicePoll &poll) {
    if (!publication.data || publication.size<672) throw Error("Short game service record");
    auto *p=publication.data;
    const auto finish=[&](uint32_t state,uint32_t reason=0) {
        put(p+12,reason);
        put(p+4,state);
    };
    if (!p[1]) return finish(5);
    if (p[3]) return finish(3);
    if (!poll.started) return finish(1);
    if (!poll.read) throw Error("Missing EA3 publication reader");
    const auto boot=poll.read(11);
    if (boot.phase) {
        put(p+16,boot.code);
        put(p+20,boot.detail);
        if (boot.code==2012) return finish(6,7);
    }
    const auto live=poll.read(12);
    if (live.code==2012) return finish(6,7);
    switch (live.phase) {
    case 0: return finish(1);
    case 1: return finish(2);
    case 2:
        put(p+16,live.code);
        put(p+20,live.detail);
        return finish(3);
    case 3:
        if (!word(p+668)) put(p+668,1);
        return finish(0);
    case 4: return finish(4);
    default: return finish(0);
    }
}

struct OriginalGameNetwork::Impl {
    // A block ID is one-based. The first twelve bytes of a list/tree node
    // contain local links, never truncated native or module addresses.
    struct Collection {
        uint32_t owner = 0, head = 0;
    };
    struct Receive {
        uint32_t record = 0;
        Collection queue;
        std::recursive_mutex mutex;
    };
    struct Dispatch {
        Collection tree;
        std::map<uint32_t, uint32_t> byKey;
    };
    State info;
    std::deque<Bytes> blocks;
    std::array<Collection, 3> lists{};
    Collection peers, sessionMap, addressMap;
    std::array<Dispatch, 2> callbacks;
    std::array<std::unique_ptr<Receive>, 4> receives;
    std::array<std::array<uint8_t, 1064>, 16> connections{};
    std::array<uint8_t, 4> subnetMask{};
    std::unique_ptr<Driver> driver;
    uint32_t global = 0, main = 0, manager = 0, forward = 0, forwardProxy = 0;
    Facility facility;
    Auxiliary auxiliary;
    // 10177A7E constructs player method 3 once, outside the card scene.
    std::unique_ptr<OriginalGameXrpc> rpc;
    XrpcCallbackState offlinePlayerStart;
    XrpcCallbackState &playerStart() {
        return rpc ? rpc->playerStart() : offlinePlayerStart;
    }
    uint32_t playerId = 0; // +596, initialized by the 56-byte clear at 10177AAC
    uint32_t modeChoice = 0; // 12477E80 +0
    bool closed = false;
    uint32_t create(uint32_t bytes) {
        blocks.emplace_back(bytes, 0);
        info.bytes += bytes;
        return ++info.allocations;
    }
    Bytes &block(uint32_t id) {
        return blocks.at(id - 1);
    }
    uint8_t *data(uint32_t id) {
        return block(id).data();
    }
    Collection collection(uint32_t size) {
        Collection c{create(4), create(size)};
        auto *head = data(c.head);
        put(head, c.head);
        put(head + 4, c.head);
        if (size != 12) {
            put(head + 8, c.head);
            head[size - 4] = head[size - 3] = 1;
        }
        put(data(c.owner), c.head);
        return c;
    }
    Impl() {
        // CRT entries 10187BC0, 10188430, 10188450, 10188470. The MBR
        // model tag is the same in both separately owned dispatch trees.
        global = create(2768);
        for (auto &list : lists)
            list = collection(12);
        peers = collection(24);
        for (auto &table : callbacks)
            table.tree = collection(24);
    }
    void resetSession() {
        // 1007C100 also runs on TEST entry. The offline path has no
        // pending owner to release via 10059B70. Never drop a live handle.
        if (closed || !main)
            throw Error("No game network session");
        auto *p = data(main);
        if (word(p + 12888))
            throw Error("Active game network session release is not bound");
        p[12864] = p[12865] = 1;
        p[12868] = p[12869] = 0;
        std::memset(p + 12892, 0, 7);
        put(p + 12900, 0);
    }
    void construct(const Before &before) {
        main = create(0x3440);
        auxiliary.reset();
        auto *p = data(main);
        put(p + 36, 600);
        sessionMap = collection(144);
        addressMap = collection(28);
        if (before)
            before(Part::reset);
        p[12857] = 1;
        resetSession();
        manager = create(20);
        if (before)
            before(Part::receive);
        // CRecvDataList for Just Reflec, judgment, message and score, in order.
        for (size_t i = 0; i < receives.size(); ++i) {
            auto &r = receives[i];
            r = std::make_unique<Receive>();
            r->record = create(56);
            r->queue = collection(12);
            put(data(manager) + 4 + 4 * i, r->record);
            put(data(r->record) + 4, r->queue.owner);
            put(data(r->record) + 24, r->queue.head);
            ++info.receiveLists;
        }
        p[13360] = 'E';
        put(p + 13364, UINT32_MAX);
    }
    void slots() {
        // 10059C00 appends sixteen numbered records to the free list before
        // the first stream socket attempt. Retain the list on bind failure.
        auto *head = data(lists[0].head);
        for (uint32_t i = 0; i < connections.size(); ++i) {
            auto *slot = connections[i].data();
            put(slot, i + 1);
            put(slot + 24, 2);
            const uint32_t node = create(12), tail = word(head + 4);
            put(data(node), lists[0].head);
            put(data(node) + 4, tail);
            put(data(node) + 8, i + 1);
            put(data(tail), node);
            put(head + 4, node);
            ++info.connectionSlots;
        }
    }
    void closeSocket(int32_t &id) noexcept {
        if (id > 0)
            driver->close(id);
        id = 0;
    }
    Failure openPair(const Inputs &in, const Before &before) {
        if (before)
            before(Part::datagram);
        auto udp = driver->open(Kind::datagram);
        if (udp < 0)
            return Failure::udpOpen;
        info.udp = udp;
        if (driver->bind(udp, port) < 0)
            return Failure::udpBind;
        if (driver->enable(udp, 9) < 0 || driver->enable(udp, 0) < 0)
            return Failure::udpOption;
        if (before)
            before(Part::stream);
        slots();
        auto tcp = driver->open(Kind::stream);
        if (tcp < 0)
            return Failure::tcpOpen;
        info.tcp = tcp;
        if (driver->enable(tcp, 9) != 0)
            return Failure::tcpOption;
        if (driver->bind(tcp, port) < 0)
            return Failure::tcpBind;
        if (driver->listen(tcp, 16) < 0)
            return Failure::tcpListen;
        if (before)
            before(Part::address);
        std::array<uint8_t, 8> temp{};
        if (query(in, 0, {temp.data(), temp.size()}) < 4)
            return Failure::localAddress;
        std::copy_n(temp.data(), 4, data(main) + 13288);
        if (query(in, 3, {temp.data(), temp.size()}) < 4)
            return Failure::subnetMask;
        std::copy_n(temp.data(), 4, subnetMask.begin());
        half(data(main) + 13292, port);
        return Failure::none;
    }
    static uint32_t query(const Inputs &in, unsigned selector, AvsArenaSpan span) {
        const auto n = in.interfaces(selector, span);
        // The x86 code uses unsigned length tests. Do not treat a negative
        // AVS error as a valid byte count and publish uninitialized bytes.
        if (n < 0 || size_t(n) > span.size || n % 4)
            throw Error("Invalid game interface result length");
        return uint32_t(n);
    }
    template <size_t N> void registerMethods(Kind kind, const uint32_t (&methods)[N]) {
        auto &table = callbacks[size_t(kind)];
        for (unsigned i = 0; i < N; ++i) {
            const uint32_t key = model | (uint32_t(i) << 24);
            if (table.byKey.count(key))
                continue;
            auto node = create(24);
            put(data(node) + 12, key);
            put(data(node) + 16, methods[i]);
            table.byKey.emplace(key, node);
        }
        (kind == Kind::stream ? info.streamBindings : info.datagramBindings) =
            uint32_t(table.byKey.size());
    }
    void allocateEndpoint(bool bindCallback) {
        forward = create(0x1058);
        forwardProxy = create(4);
        put(data(forwardProxy), forward);
        // +4152 is method metadata. Only 1007DC80 binds the callback.
        if (bindCallback)
            put(data(forward) + 4152, 0x1007b400);
        info.endpointAllocated = true;
    }
    void endpoints(const Inputs &in, const Before &before) {
        if (before)
            before(Part::endpoint);
        allocateEndpoint(true);
        if (before)
            before(Part::forwarding);
        refreshEndpoint(in);
    }
    void refreshEndpoint(const Inputs &in) {
        auto *out = data(forward);
        std::array<uint8_t, 64> entries{};
        const auto n = query(in, 0, {entries.data(), entries.size()}) / 4;
        // 1007A1D0 uses the count of zero and link-local entries as the
        // chosen index, not a first-nonzero search.
        unsigned index = 0;
        for (unsigned i = 0; i < n; ++i) {
            const auto ip = word(entries.data() + 4 * i);
            if (!ip || (ip & 0xffff) == 0xfea9)
                ++index;
        }
        const auto local = word(entries.data() + 4 * (index < n ? index : 0));
        const auto localPort = in.facility(6, "portfw/privateport");
        const auto remote = in.facility(9, "portfw/globalip");
        const auto remotePort = in.facility(6, "portfw/globalport");
        if (!local || !localPort || !remote || !remotePort)
            return;
        const auto encode = [&](uint8_t *p, uint32_t ip, uint32_t number) {
            p[7] = uint8_t(in.ticks());
            p[6] = uint8_t(in.ticks() >> 8);
            p[0] = uint8_t(number >> 8);
            put(p + 1, ip);
            p[5] = uint8_t(number);
        };
        encode(out + 8, *remote, *remotePort);
        encode(out, local, *localPort);
        put(out + 4160, *remote);
        half(out + 4164, uint16_t(*remotePort));
        put(out + 4168, local);
        half(out + 4172, uint16_t(*localPort));
        info.forwardingReady = true;
    }
    void pollOffline(const Inputs &in) {
        // Local descriptors can be bound before the service session exists.
        // Keep both-or-neither ownership and reject actual peer traffic.
        const bool pair = info.pairReady ? info.udp > 0 && info.tcp > 0 : !info.udp && !info.tcp;
        if (closed || !main || !in.interfaces || !in.facility || !in.ticks || !pair ||
            word(data(peers.head)) != peers.head ||
            word(data(lists[1].head)) != lists[1].head ||
            word(data(lists[2].head)) != lists[2].head)
            throw Error("Game network tick requires consistent local sockets and no active peers");
        auto *publication = data(global);
        pollService({publication,block(global).size()},in.service);
        info.serviceState = word(publication+4);
        info.serviceReason = word(publication+12);
        info.serviceCode = word(publication+16);
        info.serviceDetail = word(publication+20);
        auto *p = data(main);
        uint32_t remaining = word(p + 13356) - 1;
        if (!remaining || remaining > INT32_MAX) {
            // 1007B480 -> 10059210 -> 1005ABD0. Preserve the exact bytes at
            // the send boundary, even though AVS 114 rejects descriptor zero.
            auto &packet = info.heartbeat;
            put(packet.data(), model);
            packet[4] = packet[6] = packet[7] = packet[8] = 0;
            packet[5] = uint8_t(packet.size());
            packet[9] = p[13360];
            const auto crc = avsCrc16(0, packet.data(), packet.size());
            packet[6] = uint8_t(crc >> 8);
            packet[7] = uint8_t(crc);
            if (info.pairReady) {
                // The loopback driver has no broadcast or peer-send method.
                // No descriptor error or transmission is claimed here.
                info.heartbeatWithheld = true;
            } else {
                ++info.heartbeatAttempts;
                info.heartbeatResult = int32_t(0x80080009u);
            }
            remaining = 36000;
        }
        put(p + 13356, remaining);
        // The receive and accept paths are inactive. 1007A8A0 can still be
        // the first owner of the endpoint when startup returned early.
        if (!forward)
            allocateEndpoint(false);
        if (std::all_of(data(forward), data(forward) + 16, [](uint8_t b) { return b == 0; }))
            refreshEndpoint(in);
        ++info.offlineTicks;
    }
    bool start(Inputs in, const Before &before) {
        if (!in.driver || !in.interfaces || !in.facility || !in.ticks)
            throw Error("Missing game network service");
        facility = in.facility;
        driver = std::move(in.driver);
        info.attempted = true;
        if (before)
            before(Part::construct);
        construct(before);
        const auto failure = info.pairFailure = openPair(in, before);
        if (failure != Failure::none) {
            // The stream helper closes its own descriptor first. An address
            // query failure instead closes UDP then TCP in the parent.
            if (failure == Failure::tcpOption || failure == Failure::tcpBind ||
                failure == Failure::tcpListen)
                closeSocket(info.tcp);
            closeSocket(info.udp);
            closeSocket(info.tcp);
        } else
            info.pairReady = true;
        if (before)
            before(Part::streamTable);
        registerMethods(Kind::stream, streamMethods);
        if (before)
            before(Part::datagramTable);
        registerMethods(Kind::datagram, datagramMethods);
        if (before)
            before(Part::publish);
        // AVS 100261B3 computes selector 2 as IP | ~mask. Selector 3
        // at 1003AC37 reads the actual subnet mask from offset 16.
        std::array<uint8_t, 16> broadcasts{};
        if (query(in, 2, {broadcasts.data(), broadcasts.size()}) < 4)
            return false;
        auto *p = data(main);
        std::copy_n(broadcasts.data(), 4, p + 13294);
        std::copy_n(p + 13292, 2, p + 13298);
        auto *published = data(global);
        std::copy_n(p + 13288, 4, published + 2761);
        std::copy_n(p + 13292, 2, published + 2766);
        endpoints(in, before);
        info.initialized = true;
        return true;
    }
    void stop() noexcept {
        if (closed)
            return;
        closed = true;
        // 10079CF0 retires score, message, judgment, then Just Reflec.
        // 1001CFD0 enters each queue lock even when the queue is empty.
        for (auto i = receives.rbegin(); i != receives.rend(); ++i) {
            if (!*i)
                continue;
            if ((*i)->queue.head) {
                std::lock_guard<std::recursive_mutex> lock((*i)->mutex);
                const auto id = (*i)->queue.head;
                auto *head = data(id);
                put(head, id);
                put(head + 4, id);
                put(data((*i)->record) + 28, 0);
            }
            i->reset();
        }
        closeSocket(info.udp);
        closeSocket(info.tcp);
        driver.reset();
        for (auto &c : callbacks)
            c.byKey.clear();
        blocks.clear();
        rpc.reset();
        offlinePlayerStart = {};
        playerId = 0;
        subnetMask = {};
        info = {};
        main = global = forward = 0;
    }
    ~Impl() {
        stop();
    }
};
OriginalGameNetwork::OriginalGameNetwork() : impl_(std::make_unique<Impl>()) {}
OriginalGameNetwork::~OriginalGameNetwork() = default;
std::unique_ptr<Network::Driver> OriginalGameNetwork::loopback(AvsDescriptors &d,
                                                               AvsPrivateNetwork &net,
                                                               AvsNetworkBootstrap &protocols,
                                                               AvsBlockHeap &heap) {
    return std::make_unique<LocalDriver>(d, net, protocols, heap);
}
bool OriginalGameNetwork::start(Inputs in, const Before &before) {
    if (impl_->closed)
        throw Error("Game network owner is retired");
    if (impl_->main)
        return false;
    try {
        return impl_->start(std::move(in), before);
    } catch (...) {
        impl_->stop();
        throw;
    }
}
bool OriginalGameNetwork::startService(Inputs &in,bool enabled,const ServiceInit &init) {
    auto &s=*impl_;
    if (!s.global || s.closed) throw Error("Missing game service owner");
    auto &storage=s.block(s.global);
    auto bindings=init;
    if (in.createRpc) {
        bindings.bindRequests=[&] {
            if (!s.rpc) s.rpc=in.createRpc();
            if (!s.rpc) return false;
            const auto &state=s.rpc->state();
            s.info.rpcTask=state.task;
            s.info.rpcCapacity=state.bufferCapacity;
            s.info.rpcFormat=state.format;
            s.info.rpcModules=state.modules;
            s.info.rpcMethods=state.methods;
            s.info.rpcPublished=state.published;
            return true;
        };
    }
    const bool ready=initializeService({storage.data(),storage.size()},enabled,in.interfaces,in.service,bindings);
    if (!ready) {
        // 1005C5E0 state 22 polls again on failure before choosing the exit.
        pollService({storage.data(),storage.size()},in.service);
        s.info.serviceState=word(storage.data()+4);
        s.info.serviceReason=word(storage.data()+12);
        s.info.serviceCode=word(storage.data()+16);
        s.info.serviceDetail=word(storage.data()+20);
    }
    return ready;
}
void OriginalGameNetwork::pollOffline(const Inputs &in) {
    impl_->pollOffline(in);
}
void OriginalGameNetwork::leaveResult() {
    if (!impl_->main || impl_->closed) throw Error("Missing result network owner");
    auto *p = impl_->data(impl_->main);
    p[12916] = p[12917] = 0;
    std::memset(p+13243,0,4);
}
void OriginalGameNetwork::Auxiliary::reset() {
    // 100832A0 leaves the original padding intact. Use one-based self
    // references for the two callback receivers, never host pointers.
    auto *p = image.data();
    std::memset(p,0,98);
    for (unsigned i = 0; i < 2; ++i) {
        auto *callback = p+48*i;
        put(callback,1);
        put(callback+4,i ? 0x10083160 : 0x10083200);
        callback[29] = 1;
    }
    std::memset(p+100,0,25);
    std::memset(p+126,0,13);
    std::memset(p+140,0,46);
    for (auto &list : pending) list.clear();
}
void OriginalGameNetwork::resetAuxiliary() {
    if (!impl_->main || impl_->closed) throw Error("Missing game auxiliary owner");
    impl_->auxiliary.reset();
}
const OriginalGameNetwork::Auxiliary &OriginalGameNetwork::auxiliary() const {
    return impl_->auxiliary;
}
bool OriginalGameNetwork::beginGuest() {
    auto &s = *impl_;
    if (!s.global || s.closed) throw Error("Missing guest network owner");
    // 100B1610 -> 1009BB30. Rejection at +32 precedes endpoint lookup,
    // request storage and every EA3 call. The caller still polls 100B15A0.
    if (!s.playerStart().prepare(word(s.data(s.global)+4))) return false;
    throw Error("Online player start submission 1009EAF0 unavailable");
}
int32_t OriginalGameNetwork::guestStatus() const {
    if (!impl_->global || impl_->closed) throw Error("Missing guest network owner");
    return impl_->playerStart().originalStatus();
}
uint32_t OriginalGameNetwork::guestResult() const {
    if (!impl_->global || impl_->closed) throw Error("Missing guest network owner");
    return impl_->playerId;
}
void OriginalGameNetwork::resetSession() {
    impl_->resetSession();
}
void OriginalGameNetwork::beginMusicSession(unsigned mode,unsigned side,OriginalRandom &random) {
    // 100E35B0 dispatches 1007DBC0 with the live battle mode. The
    // receive manager and queue sentinels are reused on the offline path.
    auto &s = *impl_;
    if (!s.main || s.closed || !modeFlag()) throw Error("Live music selection network unavailable");
    auto *p = s.data(s.main);
    if (mode > 2) mode = 0;
    if (mode == 1) {
        // 1007B9D0 draws both provisional values before 1007DBC0
        // overwrites them. The state of the application's RNG is observable.
        put(p+32,0);
        put(p+12904,0);
        put(p+13284,random.next()&0x7fffffffu);
        put(p+13280,random.range(0.f,100.f) >= 50.f);
    } else {
        s.resetSession();
        put(p,0);
        std::memset(p+24,0,12);
        std::memset(p+52,0,12800);
        put(p+12852,0);
        p[12856] = 0;
        p[12857] = 1;
        put(p+12860,0);
        p[12864] = p[12865] = 1;
        std::memset(p+12866,0,7);
        std::memset(p+12876,0,23);
        put(p+12900,0);
        std::memset(p+12908,0,34);
        auto *head = s.data(s.sessionMap.head);
        for (unsigned i = 0; i < 3; ++i) put(head+4*i,s.sessionMap.head);
        put(p+12972,0);
        std::memset(p+12976,0,271);
        std::memset(p+13248,0,16);
        for (auto &receiver : s.receives) {
            std::lock_guard<std::recursive_mutex> guard(receiver->mutex);
            auto *list = s.data(receiver->queue.head);
            put(list,receiver->queue.head);
            put(list+4,receiver->queue.head);
            put(s.data(receiver->record)+28,0);
        }
        put(p+13280,0);
        std::memset(p+13306,0,16);
        p[13360] = 'E';
        put(p+13364,UINT32_MAX);
        p[13368] = 0;
        put(p+13372,0);
        if (mode == 0) {
            put(p+4,0);
            // 100A25F0 leaves a missing field unchanged. These queries
            // read the existing EA3 facility cache and never open a socket.
            if (auto ip = s.facility(9,"portfw/globalip")) put(p+13300,*ip);
            if (auto port = s.facility(6,"portfw/globalport")) half(p+13304,uint16_t(*port));
        }
    }
    s.info.musicSearch = {};
    put(p,mode);
    put(p+13284,random.next()&0x7fffffffu);
    put(p+13280,side == 1 ? 0u : side == 2 ? 1u : unsigned(random.range(0.f,100.f) >= 50.f));
}
bool OriginalGameNetwork::pollMusicSession(bool cancel,const uint8_t *account,size_t accountSize,
                                            const uint8_t *profile,size_t profileSize) {
    auto &s = *impl_;
    if (!s.main || s.closed || !modeFlag()) throw Error("Live music session poll unavailable");
    auto *p = s.data(s.main);
    if (word(p+12888) || p[12856] || word(p+12852))
        throw Error("Active music peer list unavailable");
    switch (word(p)) {
    case 0: {
        // 1007CC00 states zero and one, with the offline admission failure
        // of 1009ABD0. No request is submitted and no peer is synthesized.
        auto &search = s.info.musicSearch;
        if (!account || accountSize < 24 || !profile || profileSize < 308+28*128)
            throw Error("Missing music search profile");
        if (!word(p+4)) {
            // 100A0ED0 snapshots the grade group and the account option.
            const auto grade = int32_t(word(profile+24));
            search = {};
            search.grade = uint8_t(grade <= 47 ? grade : grade < 60 ? 48+(grade-48)/3 : 0);
            search.option = account[23];
            put(p+24,0);
            put(p+4,1);
        }
        if (word(p+4) != 1) throw Error("Live music search state unavailable");
        if (cancel) {
            p[12864] = p[12865] = 1;
            p[12868] = p[12869] = 0;
            put(p+24,3);
            return true;
        }
        if (!search.state) {
            // 100A0F10 collects the eligible rows on each attempt. Keep only
            // the count after the service declines the request.
            search.friends = 0;
            for (unsigned i = 0; i < 28; ++i) {
                const auto *row = profile+308+128*i;
                if (word(row+4) && row[88]) ++search.friends;
            }
            ++search.attempts;
            search.elapsed = 0;
            search.state = 2;
        } else if (search.state == 2) {
            // 1036470C and 10364710 are both 360. The comparison is strict
            // and 100A13A0 waits for another call before retrying.
            if (++search.elapsed > 360) search.state = 0;
        } else throw Error("Pending music search request unavailable");
        return false;
    }
    case 1:
        // 1007CA30 looks up the connection and resets a missing handle.
        put(p+32,word(p+32)+1);
        s.resetSession();
        if (!word(p+12904)) return false;
        p[13368] = 1;
        return true;
    default:
        return true;
    }
}
bool OriginalGameNetwork::matchingAvailable() const {
    // 100A21E0 reads the published service status, not the mode flag.
    const auto &s = *impl_;
    if (s.closed || !s.main) throw Error("Missing matching service");
    return !s.global || !word(publication().data()+4);
}
void OriginalGameNetwork::submitLocalSelection() {
    auto &s = *impl_;
    if (s.closed || !s.main) throw Error("Missing local music session");
    auto *p = s.data(s.main);
    if (word(p) != 1 || !p[12865] || word(p+12888))
        throw Error("Active peer selection 1007C510 unavailable");
    // 1007C510 publishes the current poll counter. The following call
    // to 1007CA30 observes it even when there is no remote connection.
    put(p+12904,word(p+32));
}
bool OriginalGameNetwork::finishLocalSelection() {
    auto &s = *impl_;
    if (s.closed || !s.main) throw Error("Missing local music completion");
    auto *p = s.data(s.main);
    if (word(p) != 1 || !p[12865] || word(p+12888) || !word(p+12904))
        throw Error("Invalid local selection completion");
    put(p+32,3600);
    put(p+44,1800);
    put(p+20,p[13368] ? 0 : 4);
    return p[13368] != 0;
}
uint32_t OriginalGameNetwork::battleSide() const {
    const auto &s = *impl_;
    if (s.closed || !s.main) throw Error("Missing battle session");
    return word(record().data()+13280);
}
void OriginalGameNetwork::stop() noexcept {
    impl_->stop();
}
void OriginalGameNetwork::resetSceneCompletion() {
    if (!impl_->main || impl_->closed) throw Error("Missing scene network owner");
    impl_->modeChoice = 0;
    auto *p = impl_->data(impl_->main);
    p[0x3274] = 0;
    put(p+0x20,0);
}
bool OriginalGameNetwork::beginModeChoice() {
    if (!impl_->main || impl_->closed || !modeFlag())
        throw Error("Live mode acknowledgement unavailable");
    // 100BB090 and 100BB155. Local mode acknowledges on the first visit.
    impl_->data(impl_->main)[0x3274] = 1;
    return takeModeChoice().has_value();
}
void OriginalGameNetwork::submitModeChoice(unsigned mode) {
    if (!impl_->main || impl_->closed || !modeFlag() || mode > 3)
        throw Error("Invalid or unbound mode selection");
    // 1007C1D0, local branch. No matching packet is sent.
    impl_->modeChoice = mode;
    impl_->data(impl_->main)[0x3274] = 1;
}
std::optional<unsigned> OriginalGameNetwork::takeModeChoice() {
    if (!impl_->main || impl_->closed || !modeFlag())
        throw Error("Live mode selection polling unavailable");
    auto *p = impl_->data(impl_->main);
    put(p+0x33bb,impl_->modeChoice); // 1007C240
    if (!p[0x3274]) return {};
    const auto mode = word(p+0x33bb);
    p[0x3274] = p[0x3275] = 0;
    put(p+0x33bb,0);
    return mode;
}
bool OriginalGameNetwork::tutorialCompletion(bool request) {
    // 1013AE70 and 1007C390: local mode has no matching handle to poll.
    if (!impl_->main || !modeFlag()) throw Error("Live tutorial completion unavailable");
    auto *p = impl_->data(impl_->main);
    if (request) p[0x3274] = 1;
    return p[0x3274] != 0;
}
bool OriginalGameNetwork::modeFlag() const {
    return !impl_->main || impl_->data(impl_->main)[0x3241] != 0;
}
Network::State OriginalGameNetwork::state() const {
    return impl_->info;
}
uint32_t OriginalGameNetwork::binding(Kind k, uint32_t key) const {
    const auto &table = impl_->callbacks.at(size_t(k)).byKey;
    auto found = table.find(key);
    return found == table.end() ? 0 : word(impl_->data(found->second) + 16);
}
std::vector<uint32_t> OriginalGameNetwork::allocationSizes() const {
    std::vector<uint32_t> sizes;
    for (const auto &b : impl_->blocks)
        sizes.push_back(uint32_t(b.size()));
    return sizes;
}
const Bytes &OriginalGameNetwork::record() const {
    return impl_->block(impl_->main);
}
const Bytes &OriginalGameNetwork::publication() const {
    return impl_->block(impl_->global);
}
const Bytes &OriginalGameNetwork::endpoint() const {
    return impl_->block(impl_->forward);
}
const std::array<uint8_t, 1064> &OriginalGameNetwork::connection(size_t i) const {
    if (i >= impl_->info.connectionSlots)
        throw Error("No connection slot");
    return impl_->connections.at(i);
}
std::array<uint8_t, 4> OriginalGameNetwork::subnetMask() const {
    return impl_->subnetMask;
}
} // namespace rb
