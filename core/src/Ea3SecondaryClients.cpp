#include "rb/Ea3SecondaryClients.hpp"
#include <cstring>
#include <vector>

namespace rb {
namespace {
uint32_t read(const uint8_t *p) {
    uint32_t value;
    std::memcpy(&value, p, 4);
    return value;
}
void put(uint8_t *p, uint32_t value) {
    std::memcpy(p, &value, 4);
}
AvsBlockHeap::Lease reserve(AvsBlockHeap &heap, uint32_t bytes) {
    if (bytes > INT32_MAX)
        throw Error("EA3 secondary client buffer exceeds signed heap range");
    return heap.reservePrivate(int32_t(bytes), AvsBlockHeap::End::high);
}
} // namespace
struct Ea3SecondaryClients::Impl {
    struct Client {
        AvsBlockHeap::Lease configuration, options, slots;
        std::unique_ptr<AvsServiceMutex> mutex;
        AvsBlockHeap::Lease pageTable;
        std::array<AvsBlockHeap::Lease, 2> pages;
    };
    Ea3PrimaryClient &primary;
    const uint16_t entries;
    std::vector<Client> clients;
    AvsBlockHeap::Lease records, pos, machines, pageBindings;
    Impl(Ea3PrimaryClient &parent, uint8_t count, uint16_t entries)
        : primary(parent), entries(entries), clients(count) {}
    void initialize(AvsDescriptors &d, AvsMutexes &m, AvsBlockHeap &heap, const Ea3ConfigImage &cfg,
                    const BeforePart &before) {
        const auto count = uint32_t(clients.size());
        if (count)
            records = reserve(heap, 312 * count);
        if (before)
            before(Part::pos);
        if (count) {
            pos = reserve(heap, 48 * count);
            const auto configBytes = read(cfg.data() + 484), optionBytes = read(cfg.data() + 488);
            const auto slots = uint8_t(cfg[492] + 1);
            for (uint32_t i = 0; i < count; ++i) {
                auto &client = clients[i];
                auto *record = pos.get() + 48 * i;
                // The owner index resolves native leases; no host address is
                // narrowed into a reference field on the 32-bit layout.
                put(record + 4, configBytes);
                client.configuration = reserve(heap, configBytes);
                put(record + 8, i + 1);
                put(record + 16, optionBytes);
                client.options = reserve(heap, optionBytes);
                put(record + 20, i + 1);
                client.mutex = std::make_unique<AvsServiceMutex>(d, m, "EA3 secondary POS");
                put(record + 36, client.mutex->token());
                record[43] = slots;
                client.slots = reserve(heap, 24u * slots);
                put(record + 44, i + 1);
            }
        }
        if (before)
            before(Part::packages);
        if (!count)
            return;
        machines = reserve(heap, 60 * count);
        pageBindings = reserve(heap, 4 * count);
        for (uint32_t i = 0; i < count; ++i) {
            auto &client = clients[i];
            // 1001B910 -> 100196C0 uses the shared package list capacity,
            // independently of nr_files and the number of secondary clients.
            client.pageTable = reserve(heap, 8);
            for (unsigned j = 0; j < 2; ++j) {
                client.pages[j] = reserve(heap, 604u * entries);
                put(client.pageTable.get() + 4 * j, j + 1);
            }
            put(pageBindings.get() + 4 * i, i + 1);
        }
    }
    ~Impl() {
        // 1001B890 and 1001DCD0 walk forward even though the outer owners
        // unwind in reverse order. This also covers a partially built owner.
        machines.reset();
        for (auto &client : clients) {
            for (auto &page : client.pages)
                page.reset();
            client.pageTable.reset();
        }
        pageBindings.reset();
        for (auto &client : clients) {
            client.slots.reset();
            client.mutex.reset();
            client.options.reset();
            client.configuration.reset();
        }
        pos.reset();
        records.reset();
    }
};
Ea3SecondaryClients::Ea3SecondaryClients(AvsDescriptors &d, AvsMutexes &m, AvsBlockHeap &heap,
                                         Ea3PrimaryClient &primary, const Ea3ConfigImage &cfg,
                                         uint16_t entries, const BeforePart &before)
    : impl_(std::make_unique<Impl>(primary, cfg[480], entries)) {
    impl_->initialize(d, m, heap, cfg, before);
}
Ea3SecondaryClients::~Ea3SecondaryClients() = default;
Ea3PrimaryClient &Ea3SecondaryClients::primary() const {
    return impl_->primary;
}
uint8_t Ea3SecondaryClients::count() const {
    return uint8_t(impl_->clients.size());
}
Ea3SecondaryClients::Work Ea3SecondaryClients::work(unsigned id) const {
    if (!id || id > count())
        throw std::out_of_range("EA3 secondary client index");
    const auto *record = impl_->pos.get() + 48 * (id - 1);
    return {read(record + 4), read(record + 16), read(record + 36), record[43], impl_->entries};
}
} // namespace rb
