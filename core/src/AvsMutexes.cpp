#include "rb/AvsThreadLocal.hpp"
#include "rb/AvsMutexes.hpp"
#include "rb/AvsResourcePool.hpp"
#include <stdexcept>
#include <system_error>
#include <chrono>

namespace rb {
namespace {
uint16_t externalCapacity(const AvsResourcePool &pool) {
    if (pool.elementSize() < 16 || pool.capacity() > UINT16_MAX)
        throw std::invalid_argument("AVS mutex resource pool requires 16-byte elements and a 16-bit capacity");
    return uint16_t(pool.capacity());
}
AvsMutexes::Sleep nativeSleep(AvsMutexes::Sleep sleep) {
    return sleep ? std::move(sleep) : AvsMutexes::Sleep([](uint32_t milliseconds) {
        std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
    });
}
}
AvsMutexes::AvsMutexes(AvsDescriptors &descriptors) : descriptors_(descriptors) {}
AvsMutexes::AvsMutexes(AvsDescriptors &descriptors, uint16_t capacity, uint16_t delay, Sleep sleep)
    : descriptors_(descriptors),delayMilliseconds_(delay),sleep_(nativeSleep(std::move(sleep))) {
    if (!capacity) throw std::invalid_argument("AVS mutex pool count must be nonzero");
    records_.reserve(capacity);
    free_.reserve(capacity);
    for (uint32_t i = 0; i < capacity; ++i) {
        records_.push_back(std::make_unique<Resource>(this, i));
        free_.push_back(capacity - i - 1);
    }
    poolBound_ = true;
}
AvsMutexes::AvsMutexes(AvsDescriptors &descriptors, AvsResourcePool &pool, uint16_t delay, Sleep sleep)
    : AvsMutexes(descriptors) { bindResourcePool(pool,delay,std::move(sleep)); }
void AvsMutexes::bindResourcePool(AvsResourcePool &pool, uint16_t delay, Sleep sleep) {
    std::lock_guard<std::mutex> lock(poolMutex_);
    if (poolBound_) throw std::logic_error("AVS mutex resource pool is already bound");
    const auto count = externalCapacity(pool);
    uintptr_t payload=0;
    if (!descriptors_.lookup(pool.descriptor(),&payload) || payload!=reinterpret_cast<uintptr_t>(&pool))
        throw std::invalid_argument("AVS mutex resource pool must belong to the same descriptor service");
    std::vector<std::unique_ptr<Resource>> records;
    records.reserve(count);
    for (size_t i=0;i<count;++i) records.push_back(std::make_unique<Resource>(this,i));
    auto sleeper=nativeSleep(std::move(sleep));
    records_ = std::move(records);
    sleep_ = std::move(sleeper);
    delayMilliseconds_ = delay;
    externalPool_ = &pool;
    poolBound_ = true;
}
bool AvsMutexes::resourcePoolBound() const { std::lock_guard<std::mutex> lock(poolMutex_);return poolBound_; }
uint16_t AvsMutexes::delayMilliseconds() const { std::lock_guard<std::mutex> lock(poolMutex_);return delayMilliseconds_; }
AvsMutexes::~AvsMutexes() {
    // Native owner lifetime cleanup, separate from the original 023 operation.
    for (const auto &record : records_) if (record->native) dispose(reinterpret_cast<uintptr_t>(record.get()));
    for (auto token : ownedTokens_) {
        uintptr_t payload = 0;
        if (!descriptors_.lookup(token, &payload)) continue;
        for (const auto &record : records_) if (reinterpret_cast<uintptr_t>(record.get()) == payload) {
            descriptors_.replace(token, nullptr, 0);
            descriptors_.release(token);
            break;
        }
    }
}
uint32_t AvsMutexes::create() {
    std::lock_guard<std::mutex> lock(poolMutex_);
    if (externalPool_ || !free_.empty()) {
        try { ownedTokens_.reserve(ownedTokens_.size() + 1); }
        catch (const std::bad_alloc &) { return 0; }
        void *slot = externalPool_ ? externalPool_->allocate() : nullptr;
        if (externalPool_ && !slot) return 0;
        const size_t index = externalPool_ ? externalPool_->indexOf(slot) : free_.back();
        const auto &record = records_[index];
        const auto abandon = [&] {
            record->native.reset();
            if (externalPool_) externalPool_->release(slot);
        };
        try { record->native = std::make_shared<std::recursive_mutex>(); }
        catch (const std::system_error &) { abandon(); return 0; }
        catch (const std::bad_alloc &) { abandon(); return 0; }
        uint32_t token;
        try { token = descriptors_.allocate(3, dispose, reinterpret_cast<uintptr_t>(record.get())); }
        catch (...) { abandon(); throw; }
        if (!token) { abandon(); return 0; }
        record->poolSlot = slot;
        record->token = token;
        record->users = 0;
        record->depth = 0;
        record->closing = false;
        ownedTokens_.push_back(token);
        if (!externalPool_) free_.pop_back();
        return token;
    }
    return 0;
}
int32_t AvsMutexes::dispose(uintptr_t payload) {
    auto &record = *reinterpret_cast<Resource *>(payload);
    std::lock_guard<std::mutex> lock(record.owner->poolMutex_);
    if (record.users) throw std::logic_error("AVS mutex cannot be destroyed with holders or waiters");
    record.closing = true;
    if (record.native) {
        record.native.reset();
        if (record.owner->externalPool_) {
            record.owner->externalPool_->release(record.poolSlot);
            record.poolSlot = nullptr;
        } else record.owner->free_.push_back(record.index);
    }
    return 0;
}
AvsMutexes::Resource &AvsMutexes::resource(uint32_t token) {
    uintptr_t payload = 0;
    if (((token >> 17) & 63) != 3 || !descriptors_.lookup(token, &payload))
        throw std::invalid_argument("AVS mutex descriptor is invalid");
    for (const auto &record : records_)
        if (reinterpret_cast<uintptr_t>(record.get()) == payload && record->native && !record->closing) return *record;
    throw std::invalid_argument("AVS mutex resource is unavailable");
}
int32_t AvsMutexes::destroy(uint32_t token) {
    {
        std::lock_guard<std::mutex> lock(poolMutex_);
        auto &record = resource(token);
        if (record.users) throw std::logic_error("AVS mutex cannot be destroyed with holders or waiters");
        // Reserve destruction before dropping the pool lock. A new lock caller
        // must not acquire this resource while descriptor release runs its
        // callback (which needs the same nonrecursive pool lock).
        record.closing = true;
    }
    return descriptors_.release(token);
}
uint32_t AvsMutexes::startDescriptorService() {
    if (service_) throw std::logic_error("AVS descriptor service already owns a mutex");
    service_ = create();
    if (!service_) throw std::runtime_error("AVS descriptor service cannot create mutex");
    return service_;
}
void AvsMutexes::stopDescriptorService() {
    if (!service_) throw std::logic_error("AVS descriptor service mutex is not started");
    uintptr_t payload = 0;
    if (!descriptors_.lookup(service_, &payload)) throw std::logic_error("AVS descriptor service mutex is invalid");
    dispose(payload); // Original 023 invokes the callback without descriptor release.
    service_ = 0;
}
void AvsMutexes::lock(uint32_t token, uintptr_t identity) {
    if (!identity) throw std::logic_error("AVS lock requires registered thread identity");
    std::shared_ptr<std::recursive_mutex> mutex;
    {
        std::lock_guard<std::mutex> lock(poolMutex_);
        const auto registered = registrations_.find(std::this_thread::get_id());
        if (registered == registrations_.end() || registered->second != identity)
            throw std::logic_error("AVS calling thread is not registered with that identity");
        auto &record = resource(token); mutex = record.native; ++record.users;
    }
    try { mutex->lock(); }
    catch (...) { std::lock_guard<std::mutex> lock(poolMutex_); --resource(token).users; throw; }
    { std::lock_guard<std::mutex> lock(poolMutex_); auto &record = resource(token);
      record.holder = std::this_thread::get_id(); ++record.depth; }
    // Original 10022940 delays after successful acquisition, including a
    // recursive lock, while retaining ownership. Its zero guard skips Sleep
    // and SwitchToThread altogether. Binding is immutable after publication.
    if (delayMilliseconds_) {
        try { sleep_(delayMilliseconds_); }
        catch (...) { unlock(token); throw; } // Native injected-call failure.
    }
}
void AvsMutexes::unlock(uint32_t token) {
    std::lock_guard<std::mutex> lock(poolMutex_);
    auto &record = resource(token);
    if (!record.depth || record.holder != std::this_thread::get_id())
        throw std::logic_error("AVS mutex unlock requires its owning thread");
    record.native->unlock();
    --record.depth;
    --record.users;
}
size_t AvsMutexes::available() const {
    std::lock_guard<std::mutex> lock(poolMutex_);
    return externalPool_ ? externalPool_->freeCount() : free_.size();
}
void AvsMutexes::registerCurrentThread(uintptr_t identity) {
    if (!identity) throw std::invalid_argument("AVS thread identity must be nonzero");
    std::lock_guard<std::mutex> lock(poolMutex_);
    const auto current = std::this_thread::get_id();
    for (const auto &entry : registrations_)
        if (entry.first != current && entry.second == identity)
            throw std::logic_error("AVS thread identity is already registered to another thread");
    const auto found = registrations_.find(current);
    if (found != registrations_.end() && found->second != identity)
        throw std::logic_error("AVS current thread is already registered");
    registrations_[current] = identity;
}
void AvsMutexes::checkCurrentThreadCanUnregister() const {
    std::lock_guard<std::mutex> lock(poolMutex_);
    const auto current = std::this_thread::get_id();
    for (const auto &record : records_)
        if (record->depth && record->holder == current)
            throw std::logic_error("AVS thread still owns a mutex");
}
void AvsMutexes::unregisterCurrentThread() {
    std::lock_guard<std::mutex> lock(poolMutex_);
    const auto current = std::this_thread::get_id();
    for (const auto &record : records_)
        if (record->depth && record->holder == current)
            throw std::logic_error("AVS thread still owns a mutex");
    registrations_.erase(current);
}
size_t AvsMutexes::releaseCurrentThreadLocksAfterFailure() {
    std::lock_guard<std::mutex> lock(poolMutex_);
    const auto current = std::this_thread::get_id();
    size_t released = 0;
    for (const auto &record : records_) {
        if (record->holder != current) continue;
        while (record->depth) {
            record->native->unlock();
            --record->depth; --record->users; ++released;
        }
    }
    return released;
}

AvsServiceMutex::AvsServiceMutex(AvsDescriptors &descriptors, AvsMutexes &mutexes, const char *name)
    : descriptors_(descriptors), mutexes_(mutexes), token_(mutexes.create()) {
    if (!token_) throw std::runtime_error(std::string("AVS cannot allocate mutex for ") + name);
}
AvsServiceMutex::~AvsServiceMutex() { descriptors_.release(token_); }
void AvsServiceMutex::lock() { mutexes_.lock(token_, AvsThreadLocal::currentIdentity()); }
void AvsServiceMutex::unlock() { mutexes_.unlock(token_); }

} // namespace rb
