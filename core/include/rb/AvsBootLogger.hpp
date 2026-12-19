#pragma once
#include "rb/AvsAlarms.hpp"
#include "rb/AvsBlockHeap.hpp"
#include "rb/AvsSynchronizationPools.hpp"
#include "rb/AvsTasks.hpp"
#include "rb/Property.hpp"
#include <string_view>

namespace rb {
// Early output lives before descriptor, thread and heap services exist.
class AvsEarlyLog {
public:
    explicit AvsEarlyLog(const Property *log);
    void write(uint32_t level, std::string_view text);
    uint32_t level() const { return level_; }
    std::string_view bytes() const { return buffer_; }
private:
    uint32_t level_ = 5;
    std::string buffer_;
};

// Default in-memory console adapter for the supplied log configuration.
class AvsBootLogger {
public:
    struct Settings {
        uint32_t hookCount = 8, bufferBytes = 4096, outputDelay = 10;
        uint32_t xrpcBuffer = 0, retryTime = 1000, retryCount = 3;
        bool netsci = true;
        std::string baseName;
        static Settings read(const Property *);
    };
    struct Handles { uint32_t condition, task, serviceMutex, bufferCondition, delayAlarm, outputMutex; };
    AvsBootLogger(const Property *log, const AvsEarlyLog &, AvsDescriptors &, AvsMutexes &,
                  AvsSynchronizationPools &, AvsTasks &, AvsAlarms &, AvsBlockHeap &, uint32_t limit);
    ~AvsBootLogger();
    AvsBootLogger(const AvsBootLogger &) = delete;
    AvsBootLogger &operator=(const AvsBootLogger &) = delete;
    Handles handles() const;
    void write(uint32_t level, std::string_view);
    std::string flush();
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace rb
