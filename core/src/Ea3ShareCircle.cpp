#include "rb/AvsConfigImport.hpp"
#include "rb/AvsPropertyStat.hpp"
#include "rb/AvsXmlProperty.hpp"
#include "rb/Ea3CachePeers.hpp"
#include "rb/Ea3Share.hpp"
#include <algorithm>
#include <cstring>
#include <mutex>

namespace rb {
namespace {
using Failure = Ea3ShareCircle::Failure;
using State = Ea3ShareCircle::State;
using Fields = std::array<uint8_t, 328>;
// 10053000. The communication wrapper supplies a generated property, not
// the outer share document. Reserved bytes retain their original offsets.
constexpr AvsConfigField map[] = {{5, 144, 2, "port", 5854, nullptr},
                                  {10, 148, 70, "filter", 0, "-"},
                                  {7, 104, 4, "nr_node", 16, nullptr},
                                  {5, 146, 2, "sz_data", 256, nullptr},
                                  {7, 124, 4, "broadcast_interval", 180000, nullptr},
                                  {7, 116, 4, "syn_interval", 10000, nullptr},
                                  {7, 112, 4, "ack_limit", 2000, nullptr},
                                  {7, 120, 4, "syn_retry_interval", 2000, nullptr},
                                  {3, 219, 1, "syn_retry_max", 3, nullptr},
                                  {7, 108, 4, "expire_limit", 160000, nullptr},
                                  {50, 218, 1, "remove_oldest", 0, nullptr},
                                  {10, 220, 54, "event_discard_mask", 0, ""},
                                  {10, 274, 39, "event_interval_mask", 0, "*"},
                                  {7, 136, 4, "event_interval", 10, nullptr},
                                  {7, 140, 4, "write_interval", 20, nullptr},
                                  {50, 313, 1, "discard_old_version", 1, nullptr},
                                  {50, 326, 1, "log_enable", 0, nullptr}};
uint32_t word(const uint8_t *p) {
    uint32_t n;
    std::memcpy(&n, p, 4);
    return n;
}
void put(uint8_t *p, uint32_t n) {
    std::memcpy(p, &n, 4);
}
std::string_view field(const uint8_t *p, size_t size) {
    const auto *end = std::find(p, p + size, 0);
    if (end == p + size)
        throw Error("Unterminated EA3 circle setting");
    return {reinterpret_cast<const char *>(p), size_t(end - p)};
}
// AVS 166, 1000AFB0: a short-lived type-21 memory reader. Model only the
// closed grammar emitted by 10034F60; this is not a public XML tokenizer.
struct MemorySource {
    std::array<uint8_t, 1024> storage{};
    AvsDescriptors &descriptors;
    uint32_t token = 0;
    MemorySource(AvsDescriptors &d, std::string_view xml) : descriptors(d) {
        if (xml.size() >= storage.size())
            throw Error("EA3 circle XML exceeds original buffer");
        std::copy(xml.begin(), xml.end(), storage.begin());
        token = d.allocate(21, nullptr, reinterpret_cast<uintptr_t>(this));
    }
    ~MemorySource() {
        if (token)
            descriptors.release(token);
    }
    std::optional<PropertyDocument> parse() {
        uintptr_t payload = 0;
        if (!token || !descriptors.lookup(token, &payload) ||
            payload != reinterpret_cast<uintptr_t>(this))
            return {};
        auto text = field(storage.data(), storage.size());
        const auto consume = [&](std::string_view literal) {
            if (text.substr(0, literal.size()) != literal)
                throw Error("Invalid EA3 generated circle property");
            text.remove_prefix(literal.size());
        };
        AvsXmlPropertyBuilder builder(0x80, false);
        consume("<?xml version=\"1.0\"?><config>");
        builder.begin("config", {});
        while (text.substr(0, 3) == "  <") {
            consume("  <");
            const auto end = text.find(' ');
            if (end == text.npos)
                return {};
            std::string name(text.substr(0, end));
            text.remove_prefix(end);
            consume(" __type=\"");
            const auto quote = text.find('"');
            if (quote == text.npos)
                return {};
            builder.begin(name, {{"__type", Bytes(text.begin(), text.begin() + quote)}});
            text.remove_prefix(quote);
            consume("\">");
            const auto close = text.find('<');
            if (close == text.npos)
                return {};
            builder.text(Bytes(text.begin(), text.begin() + close));
            text.remove_prefix(close);
            consume("</" + name + ">");
            builder.end(name);
        }
        consume("</config>");
        builder.end("config");
        auto doc = builder.finish();
        if (!text.empty() || packedPropertyStat(doc.root).minimumBytes > 2424)
            return {};
        return doc;
    }
};
std::optional<uint32_t> eventBits(AvsBlockHeap &heap, std::string_view list, bool interval) {
    // 10054300/10054380 via AVS 321. Each of these two invocations uses
    // an independent 80-byte temporary token buffer.
    AvsBlockHeap::Lease work(static_cast<uint8_t *>(heap.allocatePrivate(80)),
                             AvsBlockHeap::Free{&heap});
    if (!work || list.size() >= 80)
        return {};
    std::copy(list.begin(), list.end(), work.get());
    list = field(work.get(), 80);
    constexpr std::string_view labels[] = {"SEND",          "RECV",   "CHANGE_NODE",
                                           "NODE_OVERFLOW", "REJECT", "TERMINATE"};
    uint32_t mask = 0;
    while (!list.empty()) {
        auto comma = list.find(',');
        auto key = list.substr(0, comma);
        if (key == "*")
            mask |= interval ? 0x1eu : 0x3fu;
        else {
            auto it = std::find(std::begin(labels), std::end(labels), key);
            if (it == std::end(labels) || (interval && (it == labels || it == labels + 5)))
                return {};
            mask |= 1u << unsigned(it - labels);
        }
        if (comma == list.npos)
            break;
        list.remove_prefix(comma + 1);
    }
    return mask;
}
// 10036C00 uses two chains. Store offsets instead of process addresses.
void preparePool(uint8_t *work, uint32_t count, uint32_t stride) {
    const uint32_t start = 816, data = start + count * 128;
    put(work + 152, start);
    put(work + 160, data);
    for (uint32_t i = 0; i < 2 * count; ++i)
        put(work + start + i * 64 + 48, i + 1 == 2 * count ? 0u : start + (i + 1) * 64);
    for (uint32_t i = 0; i < 2 * count + 3; ++i)
        put(work + data + i * stride, i + 1 == 2 * count + 3 ? 0u : data + (i + 1) * stride);
}
Failure openCircle(AvsDescriptors &d, AvsBlockHeap &heap, AvsResourcePool &conditions,
                   uint32_t limit, const Ea3ShareConfig &cfg, std::string_view software,
                   State &info, const Ea3ShareCircle::Interfaces &query,
                   const Ea3ShareCircle::BeforeStage &before) {
    Fields image{};
    std::optional<PropertyDocument> doc;
    {
        MemorySource reader(d, Ea3ShareCircle::configuration(cfg));
        try {
            doc = reader.parse();
        } catch (const Error &) { /* Null config takes AVS defaults. */
        }
    }
    info.parsed = bool(doc);
    for (const auto &entry : map)
        importAvsConfigField(doc ? &doc->root : nullptr, entry, image.data(), image.size());
    if (!image[144] && !image[145]) {
        image[144] = uint8_t(5854 & 255);
        image[145] = uint8_t(5854 >> 8);
    }
    const uint32_t count = word(image.data() + 104);
    const uint32_t size = image[146] + 256u * image[147];
    // Zero nodes would underflow the source's free-list loop.
    if (!count || count > UINT16_MAX || size > 464)
        throw Error("Invalid EA3 circle pool dimensions");
    auto tag = Ea3CircleFilter::parseTag(std::string(software) + ":GRP");
    if (!tag)
        return Failure::badTag;
    auto own = Ea3CircleFilter::parse(std::string(software.substr(0, 6)) + "*:*:*:*");
    if (!own || !own->matches(*tag))
        return Failure::badTag;
    auto filter = Ea3CircleFilter::parse(field(image.data() + 148, 70));
    if (!filter)
        return Failure::badFilter;
    auto discard = eventBits(heap, field(image.data() + 220, 54), false);
    if (!discard)
        return Failure::badMask;
    auto interval = eventBits(heap, field(image.data() + 274, 39), true);
    if (!interval)
        return Failure::badMask;
    std::memcpy(image.data() + 8, tag->data(), 16);
    std::memcpy(image.data() + 24, filter->words.data(), 80);
    put(image.data() + 128, *discard);
    put(image.data() + 132, *interval);
    put(image.data() + 316, cfg.image[100]);
    put(image.data() + 320, 1);
    const uint32_t stride = ((size + 15) & ~15u) + 24;
    info.workBytes = 816 + 128 * count + (2 * count + 3) * stride;
    AvsBlockHeap::Lease owner(static_cast<uint8_t *>(heap.allocatePrivate(int32_t(info.workBytes))),
                              AvsBlockHeap::Free{&heap});
    if (!owner)
        return Failure::memory;
    put(owner.get() + 580, UINT32_MAX);
    preparePool(owner.get(), count, stride);
    // 1002E1A0 fits the current model plus seven other three-letter
    // models in 32 bytes, suppressing occurrences of the current model.
    unsigned codes = 1;
    if (filter->words[18]) {
        std::memcpy(owner.get(), filter->words.data(), 80);
        for (unsigned i = 10; i < 18 && filter->words[i]; ++i)
            if (filter->words[i] != ((*tag)[3] >> 14) && ++codes > 8)
                return Failure::tooManyModels;
    }
    std::unique_ptr<AvsConditionState> state;
    try {
        state = std::make_unique<AvsConditionState>(d, conditions, limit);
    } catch (const std::runtime_error &) {
        return Failure::condition;
    }
    put(owner.get() + 200 + 216, state->token());
    if (before)
        before(Ea3ShareCircle::Stage::interfaceQuery);
    // 100366A0. Never query unrelated NICs or fabricate a positive interface.
    std::array<uint8_t, 224> interfaces{};
    const int32_t bytes = query ? query(interfaces) : int32_t(0x80080013u);
    if (bytes < 0)
        return Failure::interfaceUnavailable;
    if (bytes > int32_t(interfaces.size()))
        throw Error("Invalid EA3 interface table extent");
    if (info.interfaceIndex < bytes / 28) {
        const auto *entry = interfaces.data() + 28 * info.interfaceIndex;
        if (!entry[0] || !entry[1])
            return Failure::adapterDown;
        if (word(entry + 8) == 0x0100007f)
            return Failure::loopback;
    }
    // The original nonnegative short-table result also attempts EAUDP.
    // That is not the unavailable-interface branch and cannot be faked.
    throw Error("EA3 active peer discovery requires an authorized network adapter");
}
} // namespace
std::string Ea3ShareCircle::configuration(const Ea3ShareConfig &cfg) {
    std::string xml = "<?xml version=\"1.0\"?><config>";
    const auto add = [&](const std::string &name, const char *type, const std::string &value) {
        xml += "  <" + name + " __type=\"" + type + "\">" + value + "</" + name + ">";
    };
    add("filter", "str", std::string(field(cfg.image.data() + 102, 64)));
    add("log_enable", "bool", std::to_string(cfg.image[208]));
    add("port", "u16", std::to_string(cfg.word(98)));
    add("nr_node", "u32", std::to_string(cfg.word(96)));
    add("sz_data", "u16", "464");
    add("expire_limit", "u32", std::to_string(cfg.dword(92)));
    add("remove_oldest", "bool", std::to_string(cfg.image[101]));
    add("syn_retry_interval", "u32", "1000");
    add("syn_retry_max", "u8", "2");
    add("event_interval", "u32", "200");
    add("event_interval_mask", "str", "*");
    add("write_interval", "u32", "200");
    add("event_discard_mask", "str", "NODE_OVERFLOW,REJECT,SEND,TERMINATE");
    add("discard_old_version", "bool", "0");
    xml += "</config>";
    return xml;
}
struct Ea3ShareCircle::Impl {
    struct Selection {
        State info;
        AvsBlockHeap::Lease nodes, allow;
        std::unique_ptr<AvsServiceMutex> allowMutex, commMutex;
        uint32_t retry = 0;
        ~Selection() {
            commMutex.reset();
            nodes.reset();
            allowMutex.reset();
            allow.reset();
        }
    };
    mutable std::mutex gate;
    std::unique_ptr<Selection> selected;
};
Ea3ShareCircle::Ea3ShareCircle() : impl_(std::make_unique<Impl>()) {}
Ea3ShareCircle::~Ea3ShareCircle() = default;
void Ea3ShareCircle::start(AvsDescriptors &d, AvsMutexes &m, AvsBlockHeap &heap,
                           AvsResourcePool &conditions, uint32_t limit, const Ea3ShareConfig &cfg,
                           std::string_view software, const Interfaces &query,
                           const BeforeStage &before) {
    auto next = std::make_unique<Impl::Selection>();
    auto &s = next->info;
    s.nodes = cfg.word(96);
    s.slots = cfg.word(10);
    s.interfaceIndex = cfg.image[100];
    next->retry = cfg.dword(180);
    next->nodes = heap.reservePrivate(4 * s.slots + 4, AvsBlockHeap::End::high);
    std::memcpy(next->nodes.get() + 2, &s.slots, 2);
    next->allow = heap.reservePrivate(12 * s.nodes + 8, AvsBlockHeap::End::high);
    next->allowMutex = std::make_unique<AvsServiceMutex>(d, m, "EA3 cache peer selection");
    s.allowMutex = next->allowMutex->token();
    std::memcpy(next->allow.get(), &s.nodes, 2);
    put(next->allow.get() + 4, s.allowMutex);
    next->commMutex = std::make_unique<AvsServiceMutex>(d, m, "EA3 cache communication");
    s.commMutex = next->commMutex->token();
    if (before)
        before(Stage::configuration);
    s.failure = openCircle(d, heap, conditions, limit, cfg, software, s, query, before);
    // 10034F60 explicitly retains the communication lock on a null circle.
    s.localAddress = {127, 0, 0, 1};
    s.localId = 0;
    std::lock_guard<std::mutex> guard(impl_->gate);
    if (impl_->selected)
        throw Error("EA3 circle already initialized");
    impl_->selected = std::move(next);
}
void Ea3ShareCircle::stop() noexcept {
    std::lock_guard<std::mutex> guard(impl_->gate);
    impl_->selected.reset();
}
Ea3ShareCircle::State Ea3ShareCircle::state() const {
    std::lock_guard<std::mutex> guard(impl_->gate);
    return impl_->selected ? impl_->selected->info : State{};
}
bool Ea3ShareCircle::permits(uint32_t address, uint32_t now) const {
    std::lock_guard<std::mutex> guard(impl_->gate);
    if (!address || !impl_->selected)
        return false;
    auto &selection = *impl_->selected;
    std::lock_guard<AvsServiceMutex> lock(*selection.allowMutex);
    for (unsigned i = 0; i < selection.info.nodes; ++i) {
        const auto *record = selection.allow.get() + 8 + 12 * i;
        if (word(record) == address)
            return now - word(record + 8) > selection.retry;
    }
    return false;
}
} // namespace rb
