#include "rb/Ea3Session.hpp"
#include "rb/AvsConfigImport.hpp"
#include "rb/AvsThreadLocal.hpp"
#include <algorithm>
#include <chrono>

namespace rb {
std::string Ea3Session::cardGroup(const Property &root) {
    constexpr AvsConfigField fields[] = {{10, 0, 4, "soft/model", 0, nullptr, true},
                                         {10, 4, 16, "sidmgr/cardgid", 0, ""}};
    std::array<uint8_t, 48> config{};
    for (const auto &field : fields)
        importAvsConfigField(&root, field, config.data(), config.size());
    const auto start = config.begin() + (config[4] ? 4 : 0);
    const auto end = std::find(start, start + 16, 0);
    // AVS export 06A at 1000A730 uses the node-name byte table. It is
    // not the stricter software model or XRPC method-name grammar.
    if (end == start + 16 || !std::all_of(start, end, [](uint8_t c) {
            return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                   c == '_' || c == ':';
        }))
        throw Error("Invalid EA3 session card group");
    return {start, end};
}
Ea3Session::Ea3Session(const Property &root, AvsDescriptors &d, AvsMutexes &m,
                       AvsResourcePool &events, AvsTasks &tasks)
    : group_(cardGroup(root)), tasks_(tasks),
      mutex_(std::make_unique<AvsServiceMutex>(d, m, "EA3 session")),
      wake_(std::make_unique<AvsEvent>(d, events)),
      completion_(std::make_unique<AvsEvent>(d, events)) {
    const auto id = tasks_.create(worker, reinterpret_cast<uintptr_t>(this), 4096, 2);
    if (id <= 0)
        throw Error("EA3 session worker creation failed");
    task_ = uint32_t(id);
    try {
        std::unique_lock<std::mutex> lock(lifecycle_);
        if (!progress_.wait_for(lock, std::chrono::seconds(5),
                                [&] { return entered_ || failed_; }) ||
            failed_)
            throw Error("EA3 session worker did not enter with AVS TLS");
    } catch (...) {
        stop();
        throw;
    }
}
int32_t Ea3Session::worker(uintptr_t context) {
    auto &self = *reinterpret_cast<Ea3Session *>(context);
    try {
        {
            std::lock_guard<std::mutex> lock(self.lifecycle_);
            self.entered_ = AvsThreadLocal::currentDescriptor() != 0;
            self.failed_ = !self.entered_;
            self.progress_.notify_all();
            if (!self.entered_)
                return -1;
        }
        for (;;) {
            const auto status = self.wake_->wait(UINT32_MAX, AvsEvent::any, nullptr, 1000);
            if (self.stopping_)
                return 0;
            if (status && status != AvsEvent::timeout)
                throw Error("EA3 session wait failed");
            // 1001BC70 takes the mutex even when 10058FCC is empty. No SID
            // is allocated and no touch or expiry can run without a session.
            std::lock_guard<AvsServiceMutex> scan(*self.mutex_);
            std::lock_guard<std::mutex> lock(self.lifecycle_);
            ++self.passes_;
            self.progress_.notify_all();
        }
    } catch (...) {
        std::lock_guard<std::mutex> lock(self.lifecycle_);
        self.failed_ = true;
        self.progress_.notify_all();
        return -1;
    }
}
bool Ea3Session::wakeAndWait(uint32_t milliseconds) {
    std::unique_lock<std::mutex> lock(lifecycle_);
    const auto previous = passes_;
    if (!wake_->signal(1))
        return false;
    return progress_.wait_for(lock, std::chrono::milliseconds(milliseconds), [&] {
        return passes_ != previous || failed_;
    }) && !failed_;
}
Ea3Session::Handles Ea3Session::handles() const {
    return {mutex_->token(), wake_->token(), completion_->token(), task_};
}
void Ea3Session::stop() {
    stopping_ = true;
    wake_->signal(1);
    try {
        tasks_.wait(task_);
    } catch (...) { /* destroy still owns the descriptor */
    }
    try {
        tasks_.destroy(task_);
    } catch (...) { /* worker has already exited */
    }
    task_ = 0;
    completion_.reset();
    group_.clear();
    mutex_.reset();
    wake_.reset();
}
Ea3Session::~Ea3Session() {
    stop();
}
} // namespace rb
