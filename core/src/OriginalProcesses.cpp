#include "rb/OriginalProcesses.hpp"
#include "rb/Assets.hpp"
#include <algorithm>
#include <cstring>
#include <deque>

namespace rb {
namespace {
constexpr auto emptyId = OriginalProcessTable::end;
void put(uint8_t *p, uint32_t value) {
    std::memcpy(p, &value, 4);
}
uint32_t word(const uint8_t *p) {
    uint32_t value;
    std::memcpy(&value, p, 4);
    return value;
}
void white(uint8_t *p) {
    for (unsigned i = 0; i < 4; ++i)
        put(p + 4 * i, 0x3f800000);
}
void component(uint8_t *p, uint32_t tag) {
    put(p, tag);
    p[12] = 1;
    p[13] = 1;
}
} // namespace
OriginalBootText OriginalBootText::read(const Bytes &module) {
    // 100EAA80 reads the active software fields, not the DLL's default date.
    // Only format the one supported title placeholder. Never pass a table
    // string to a platform printf implementation.
    const auto text = [&](uint32_t va) {
        if (va < 0x10000000)
            throw Error("Invalid boot label address");
        return cstring(module, gameTableOffset(module, va - 0x10000000, 128), 128);
    };
    const auto number = [&](uint32_t rva) {
        return Reader(module, gameTableOffset(module, rva, 4)).u32();
    };
    const auto format = text(0x1026fa7c);
    if (format.rfind("%s", 0) != 0 || format.find('%', 2) != std::string::npos ||
        text(0x101a9498) != "%s:%s:%s:%s:%s")
        throw Error("Unsupported game boot text format");
    OriginalBootText out;
    out.title = text(0x1026fa6c) + format.substr(2);
    out.separator = text(0x1026fab0);
    const auto strings = [&](auto &dest, uint32_t rva) {
        for (uint32_t n = 0; n < dest.size(); ++n)
            dest[n] = text(number(rva + n * 4));
    };
    strings(out.captions, 0x3764bc);
    strings(out.status, 0x3764d8);
    strings(out.animation, 0x3758d4);
    out.volumeIds = {number(0x2aedfc), number(0x2aee00), number(0x2aee04), number(0x2aedf0)};
    out.maximumVolume = module[gameTableOffset(module, 0x2aee08 + 127, 1)];
    return out;
}
OriginalProcessTable OriginalProcessTable::read(const Bytes &module) {
    // 1036C438 holds 74 twelve-byte registrations and a terminating id.
    // Do not sort by id: the actual scan order is not monotonic.
    Reader r(module, gameTableOffset(module, 0x36c438, 74 * 12 + 4));
    OriginalProcessTable table;
    for (unsigned i = 0; i < 74; ++i) {
        const auto id = r.u32(), level = r.u32(), factory = r.u32();
        table.rows.push_back({id, level, factory});
    }
    if (r.u32() != end)
        throw Error("Unterminated game process table");
    return table;
}
bool OriginalProcessTable::valid() const {
    bool boot = false;
    for (size_t i = 0; i < rows.size(); ++i) {
        const auto &row = rows[i];
        if (row.id == end)
            break;
        // 10069024 compares the low byte with 8 using JA, not JAE.
        if (uint8_t(row.level) > 8 || !row.factory)
            return false;
        if (!row.id)
            boot = true;
        for (size_t j = 0; j < i; ++j)
            if (rows[j].id == row.id)
                return false;
    }
    return boot;
}
OriginalErrorStatus::OriginalErrorStatus() {
    // 10184B70 -> 100F5260, 100757D0. Numeric type tags are data, never
    // callable host pointers. 1249F248 is still zero at this point.
    component(bytes_.data(), 0x1029043c);
    for (size_t i = 0; i < labels; ++i) {
        auto *p = bytes_.data() + 32 + stride * i;
        component(p, 0x10293950);
        put(p + 20, 2);
        put(p + 1060, 0x3f800000);
        put(p + 1064, 0x3f800000);
    }
}
void OriginalErrorStatus::initialize(uint32_t layer) {
    put(bytes_.data() + 16, layer);
    for (size_t i = 0; i < labels; ++i) {
        auto *p = bytes_.data() + 32 + stride * i;
        put(p + 16, layer);
        put(p + 20, 2);
        put(p + 24, 0);
        white(p + 1068);
        // 100755D0 formats the empty UTF-16 string at 10272C4C.
        p[28] = p[29] = 0;
        put(p + 1052, 0);
        put(p + 1056, 0);
        p[12] = 0;
    }
    put(bytes_.data() + 4, 34);
    put(bytes_.data() + 8, 581);
}
void OriginalErrorStatus::visible(bool value) {
    bytes_[12] = uint8_t(value);
    for (size_t i = 0; i < labels; ++i)
        bytes_[32 + stride * i + 12] = uint8_t(value);
}
void OriginalFrameClock::reset(uint64_t counterFrequency) {
    if (!uint32_t(counterFrequency))
        throw Error("Invalid game performance counter frequency");
    *this = {};
    frequency = counterFrequency;
}
void OriginalFrameClock::sample(uint64_t counter) {
    if (!uint32_t(frequency))
        throw Error("Game performance counter not initialized");
    // 10067CB0 takes only the low DWORD of the unsigned difference and of
    // the frequency, then writes the ring at 12478F00 + 8 * previous index.
    seconds[index] = double(uint32_t(counter - previous)) / double(uint32_t(frequency));
    previous = counter;
    index = (index + 1) % 30;
    ++samples;
}
struct OriginalProcesses::Impl {
    struct Block {
        std::unique_ptr<uint8_t[]> data;
        uint32_t size;
    };
    std::deque<Block> blocks;
    Allocate allocate;
    OriginalProcessTable table;
    OriginalErrorStatus errors;
    std::array<BootCheck, 7> checks{};
    uint32_t callback = 0, currentScene = emptyId, previousScene = emptyId;
    bool drawing = false;
    State info;
    uint32_t dispatcher = 0, access = 0, memory = 0, mail = 0, boot = 0, sequence = 0;
    std::array<uint32_t, 8> layers{};
    std::array<uint32_t, 2> messages{};
    bool closed = false;
    uint32_t create(uint32_t n) {
        auto data = allocate(n);
        if (!data)
            throw Error("Game process allocation failed");
        std::memset(data.get(), 0, n);
        blocks.push_back({std::move(data), n});
        info.bytes += n;
        return info.allocations++;
    }
    uint8_t *at(uint32_t id, uint32_t offset = 0) const {
        const auto &b = blocks.at(id);
        if (offset >= b.size)
            throw Error("Invalid process record offset");
        return b.data.get() + offset;
    }
    View view(uint32_t id) const {
        const auto &b = blocks.at(id);
        return {b.data.get(), b.size};
    }
    // One-based allocation number in the upper half and a byte offset in
    // the lower half. End iterators are allowed, dereferences are checked.
    void link(uint32_t from, uint32_t field, uint32_t to, uint32_t offset = 0) {
        if (field + 4 > blocks.at(from).size || to >= 65535 || offset > blocks.at(to).size ||
            offset > 65535)
            throw Error("Invalid process binding");
        put(at(from, field), ((to + 1) << 16) | offset);
    }
    uint32_t vector(uint32_t owner, uint32_t field, uint32_t stride) {
        const auto v = create(24);
        link(owner, field, v);
        const auto proxy = create(4);
        link(v, 0, proxy);
        link(proxy, 0, v);
        const auto data = create(16 * stride);
        link(v, 12, data);
        link(v, 16, data, 16 * stride);
        link(v, 20, data, 16 * stride);
        for (uint32_t j = 0; j < 16; ++j)
            put(at(data, j * stride + (stride == 12 ? 4 : 0)), emptyId);
        return data;
    }
    void construct(const Before &before) {
        dispatcher = create(20);
        put(at(dispatcher), 0x10293db0);
        const auto list = create(8);
        put(at(list), 0x10293db8);
        put(at(list, 4), 0x1036c438);
        link(dispatcher, 4, list);
        if (before)
            before(Part::access);
        access = create(48);
        put(at(access), 0x10293dc0);
        link(dispatcher, 8, access);
        for (uint32_t i = 0; i < 8; ++i) {
            layers[i] = vector(access, 4 + i * 4, 16);
            ++info.layers;
            info.slots += 16;
        }
        memory = create(4);
        put(at(memory), 0x10293de8);
        link(dispatcher, 12, memory);
        if (before)
            before(Part::mail);
        mail = create(16);
        put(at(mail), 0x10293dc8);
        link(dispatcher, 16, mail);
        for (uint32_t i = 0; i < 2; ++i) {
            const auto box = create(8);
            put(at(box), 0x10293de0);
            link(mail, 4 + i * 4, box);
            messages[i] = vector(box, 4, 12);
            ++info.mailboxes;
            info.messages += 16;
        }
    }
    uint8_t *find(uint32_t id) const {
        for (uint32_t i = 0; i < info.layers; ++i)
            for (uint32_t j = 0; j < 16; ++j) {
                auto *row = at(layers[i], 16 * j);
                if (word(row + 4) && word(row) == id)
                    return row;
            }
        return nullptr;
    }
    void createBoot() {
        // 10001120 -> 100EAEC0 -> 100685C0. Resource and info vtables
        // select native methods on the boot scene, they are not DLL calls.
        boot = create(0x308);
        auto *p = at(boot);
        put(p, 0x10290824);
        put(p + 4, 0x10293e40);
        put(p + 8, 0x10293e20);
        sequence = create(20);
        link(boot, 40, sequence);
        auto *seq = at(sequence);
        put(seq, 0x5345514d);
        seq[4] = 1;
        for (int j : {8, 12, 16})
            put(seq + j, emptyId);
        auto *panel = p + 60;
        component(panel, 0x102926b4);
        for (unsigned i = 0; i < 3; ++i) {
            // 10075BC0 runs after 10188060 has set 1249F238 to white.
            auto *row = panel + 24 + 196 * i;
            put(row, 2);
            put(row + 144, 0x3f800000);
            put(row + 148, 0x3f800000);
            white(row + 152);
            row[194] = 1;
        }
        auto *progress = p + 684;
        component(progress, 0x1028f0b4);
        put(progress + 24, 0x3f800000);
        put(progress + 28, 0x1018a0ec);
        put(progress + 60, 0x1018a094);
    }
    bool admit(uint32_t id, const Before &before) {
        auto row = std::find_if(table.rows.begin(), table.rows.end(),
                                [&](const auto &r) { return r.id == id || r.id == emptyId; });
        if (row == table.rows.end() || row->id == emptyId || find(id))
            return false;
        const auto level = uint8_t(row->level);
        if (level >= layers.size())
            throw Error("Process layer outside native access table");
        if (id != 0 || row->factory != OriginalProcessTable::bootFactory)
            throw Error("Unrestored game process factory");
        if (before)
            before(Part::bootScene);
        createBoot();
        if (before)
            before(Part::bind);
        // 1006A1A0 binds memory, mail, dispatcher, then inserts into the first
        // free entry. 10069340 sets state 1, 10069220 writes the flag byte.
        link(boot, 28, memory);
        link(boot, 32, mail);
        link(boot, 36, dispatcher);
        const auto layer = layers[level];
        uint32_t slot = 0;
        while (slot < 16 && word(at(layer, 16 * slot + 4)))
            ++slot;
        if (slot == 16)
            return false;
        auto *entry = at(layer, 16 * slot);
        put(entry, id);
        put(entry + 4, 1);
        link(layer, 16 * slot + 12, boot);
        if (find(id) != entry)
            throw Error("Lost game process registration");
        put(at(access, 40), slot);
        *at(access, 44) = level;
        entry[8] = 3;
        put(at(boot, 12), id);
        *at(boot, 16) = level;
        put(at(boot, 20), word(entry + 4));
        link(boot, 24, dispatcher);
        info.bootLayer = level;
        info.bootSlot = slot;
        info.bootFlags = entry[8];
        ++info.active;
        return true;
    }
    // 10069090 and the three dispatcher passes walk layers in ascending
    // order. Only CBootScene has been admitted on this cold path.
    uint8_t *selectBoot() {
        if (!info.admitted)
            throw Error("No active boot process");
        auto *row = find(0);
        if (!row || word(row + 12) != ((boot + 1) << 16))
            throw Error("Invalid active boot process");
        put(at(access, 40), info.bootSlot);
        *at(access, 44) = uint8_t(info.bootLayer);
        put(at(boot, 12), word(row));
        *at(boot, 16) = uint8_t(info.bootLayer);
        put(at(boot, 20), word(row + 4));
        put(at(mail, 12), word(row));
        return row;
    }
    void endPass() {
        put(at(access, 40), 0);
        *at(access, 44) = 8;
    }
    void initializeBoot(const BootServices &services) {
        if (!services.startUpdate || !services.resetDeadline || !services.createPrimitives)
            throw Error("Boot scene services unavailable");
        // 100684A0: the cold mailbox has no transition payload.
        if (word(at(messages[1])))
            throw Error("Pending transition on initial boot entry");
        previousScene = currentScene;
        currentScene = word(at(boot, 12));
        callback = create(72);
        link(boot, 44, callback);
        link(callback, 0, boot);
        put(at(callback, 8), 0x100eb320);
        *at(callback, 49) = 1;
        info.callbackBound = true;
        for (uint32_t i = 0; i < checks.size(); ++i)
            checks[i].id = int32_t(i);
        services.startUpdate();
        services.resetDeadline(3);
        services.resetDeadline(4);
        // 10136E40 creates the two primitives before hiding the progress
        // component. Its internal counter still advances on every update.
        const auto handles = services.createPrimitives();
        auto *progress = at(boot, 684);
        for (unsigned i = 0; i < 2; ++i) {
            if (!handles[i])
                throw Error("Invalid update primitive layer");
            auto *prim = progress + 28 + i * 32;
            put(prim + 4, handles[i]);
            put(prim + 12, i ? 4096 : 1024);
            put(prim + 20, i + 1); // indexed primitive storage on the BM2D owner
        }
        put(progress + 8, 400);
        progress[12] = 0;
    }
    bool update(const BootServices &services) {
        if (drawing || info.deviceTaskRequested)
            throw Error("Boot scene callback already pending");
        auto *entry = selectBoot();
        if (word(entry + 4) == 1)
            initializeBoot(services);
        if (!info.callbackBound || !(entry[8] & 1))
            throw Error("Boot scene callback disabled");
        auto *progress = at(boot, 684);
        put(progress + 20, ++info.progressTicks);
        // 1000DEC0 consumes the pending substate before invoking 100EB320.
        auto *cb = at(callback);
        if (word(cb + 32))
            throw Error("Unsupported boot handler transition");
        if (cb[48]) {
            put(cb + 40, word(cb + 44));
            cb[48] = 0;
            put(cb + 56, 0);
            put(cb + 64, 0);
        }
        info.step = word(cb + 40);
        info.stepTicks = word(cb + 56);
        if (info.step == 1) {
            info.deviceTaskRequested = true;
            return false;
        }
        if (info.step != 0 || word(cb + 8) != 0x100eb320 || !cb[49])
            throw Error("Unexpected initial boot substate");
        if (info.stepTicks > 3) {
            put(cb + 44, 1);
            cb[48] = 1;
        }
        // No device task exists yet for 1005C230 to join.
        put(cb + 52, ++info.sceneUpdates);
        put(cb + 56, ++info.stepTicks);
        endPass();
        drawing = true;
        return true;
    }
    std::vector<BootLabel> draw(const OriginalBootText &text,
                                const OriginalEntryIdentity &identity) {
        if (!drawing || info.sceneDraws == info.sceneUpdates || !(selectBoot()[8] & 2) ||
            !*at(sequence, 4))
            throw Error("Boot scene not drawable");
        const auto &id = identity.bytes;
        std::string version;
        for (unsigned pos : {0, 4, 6, 8, 10}) {
            if (pos)
                version += ':';
            const auto end = std::find(id.begin() + pos, id.end(), uint8_t(0));
            if (end == id.end())
                throw Error("Unterminated software identity");
            version.append(id.begin() + pos, end);
        }
        if (version.size() > 20)
            throw Error("Game version label too long");
        constexpr std::array<uint32_t, 8> colors{0xffffffff, 0xff00ff00, 0xffffff00, 0xffff0000,
                                                 0xffffff00, 0xffffff00, 0xffffff00, 0xffffff00};
        std::vector<BootLabel> lines{{35, 35, 0xffffffff, version},
                                     {49, 57, 0xffffffff, text.title}};
        int y = 85;
        for (const auto &row : checks) {
            auto status = std::clamp(row.status, 0, 7);
            auto label = text.status[status];
            if (row.status == 2)
                label += text.animation[(word(at(boot, 48)) / 16) % 6];
            lines.push_back({56, y, 0xffffffff, text.captions[std::clamp(row.id, 0, 6)]});
            lines.push_back({269, y, 0xffffffff, text.separator});
            lines.push_back({276, y, colors[status], std::move(label)});
            auto end = std::find(row.message.begin(), row.message.end(), '\0');
            lines.push_back({339, y, colors[status], std::string(row.message.begin(), end)});
            y += 21;
        }
        put(at(boot, 48), ++info.sceneDraws);
        // 10136FD0 publishes the empty primitive spans even when hidden.
        auto *progress = at(boot, 684);
        if (progress[12])
            throw Error("Update progress rendering not bound");
        for (unsigned offset : {28, 60})
            std::memcpy(progress + offset + 24, progress + offset + 16, 8);
        endPass();
        return lines;
    }
    void complete() {
        if (!drawing || info.sceneDraws != info.sceneUpdates)
            throw Error("Incomplete boot scene update");
        auto *entry = selectBoot();
        if (word(entry + 4) == 1 || word(entry + 4) == 4)
            put(entry + 4, 2);
        endPass();
        // 1006A340 only swaps mailboxes when the source mailbox is nonempty.
        if (word(at(messages[0])))
            throw Error("Unrestored game process message");
        drawing = false;
    }
    void close() noexcept {
        if (closed)
            return;
        closed = true;
        // Native interruption releases the dependent scene before its mailbox
        // and allocator. It does not synthesize a normal game exit callback.
        while (!blocks.empty())
            blocks.pop_back();
        allocate = {};
        table = {};
        errors = OriginalErrorStatus{};
        checks = {};
        drawing = false;
        callback = 0;
        info = {};
    }
    ~Impl() {
        close();
    }
};
OriginalProcesses::OriginalProcesses() : impl_(std::make_unique<Impl>()) {}
OriginalProcesses::~OriginalProcesses() = default;
void OriginalProcesses::start(const OriginalProcessTable &table, Allocate allocate,
                              const Before &before) {
    auto &s = *impl_;
    if (s.closed || s.info.errorReady || !allocate)
        throw Error("Invalid game dispatcher lifetime");
    try {
        s.table = table;
        s.allocate = std::move(allocate);
        if (before)
            before(Part::errors);
        s.errors.initialize(0);
        s.info.errorReady = true;
        if (before)
            before(Part::show);
        s.errors.visible(true);
        s.info.errorVisible = true;
        if (before)
            before(Part::dispatcher);
        s.construct(before);
        if (before)
            before(Part::validate);
        s.info.registrations = uint32_t(table.rows.size());
        s.info.tableValid = table.valid();
        if (s.info.tableValid) {
            if (before)
                before(Part::admit);
            s.info.admitted = s.admit(0, before);
        }
    } catch (...) {
        s.close();
        throw;
    }
}
bool OriginalProcesses::updateBoot(const BootServices &services) {
    return impl_->update(services);
}
std::vector<BootLabel> OriginalProcesses::drawBoot(const OriginalBootText &text,
                                                   const OriginalEntryIdentity &id) {
    return impl_->draw(text, id);
}
void OriginalProcesses::finishBootFrame() {
    impl_->complete();
}
const std::array<BootCheck, 7> &OriginalProcesses::checks() const {
    return impl_->checks;
}
void OriginalProcesses::stop() noexcept {
    impl_->close();
}
const OriginalProcesses::State &OriginalProcesses::state() const {
    return impl_->info;
}
const OriginalErrorStatus &OriginalProcesses::errors() const {
    return impl_->errors;
}
OriginalProcesses::View OriginalProcesses::block(uint32_t index) const {
    return impl_->view(index);
}
OriginalProcesses::View OriginalProcesses::bootScene() const {
    if (!impl_->info.admitted)
        throw Error("No boot scene");
    return impl_->view(impl_->boot);
}
OriginalProcesses::View OriginalProcesses::sequence() const {
    if (!impl_->info.admitted)
        throw Error("No boot sequence");
    return impl_->view(impl_->sequence);
}
bool OriginalProcesses::contains(uint32_t id) const {
    return impl_->find(id) != nullptr;
}
} // namespace rb
