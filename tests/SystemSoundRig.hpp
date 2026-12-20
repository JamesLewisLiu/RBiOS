#pragma once
#include "SoundFixture.hpp"
#include "rb/AvsConfigImport.hpp"
#include "rb/AvsNativeFilesystem.hpp"
#include "rb/AvsTasks.hpp"
#include "rb/AvsThreadLocal.hpp"
#include <algorithm>

namespace rb::test {
// Exercise the shipping file registry, task pool and TLS on a registered
// owner. Neither the fixture nor the read-only path creates an AVS clock.
struct SystemSoundRig {
    struct Thread {
        AvsDescriptors descriptors{128};
        AvsMutexes mutexes{descriptors, 24};
        Thread() {
            auto id = reinterpret_cast<uintptr_t>(this);
            AvsThreadLocal::bind(id);
            mutexes.registerCurrentThread(id);
        }
        ~Thread() {
            mutexes.unregisterCurrentThread();
            AvsThreadLocal::unbind(reinterpret_cast<uintptr_t>(this));
        }
    } thread;
    static AvsBootConfigImage config() {
        auto image = importAvsBootConfig();
        std::copy_n("posix=0", 8, image.begin() + 412);
        image[686] = image[1217] = 0;
        return image;
    }
    static AvsThreadBootstrapPlan bootstrap() {
        AvsThreadBootstrapPlan p;
        p.threadCount = p.initialCount = 4;
        p.minimumStack = 4096;
        p.maximumStack = 131072;
        p.workerStack = 65536;
        p.affinityMask = 3;
        return p;
    }
    AvsBootConfigImage image = config();
    AvsArena arena{0x300000};
    AvsFilesystemResources resources{thread.descriptors, thread.mutexes, image, arena};
    AvsBlockHeap heap{thread.descriptors, thread.mutexes, arena.tail(),
                      AvsBlockHeap::Kind::privateHeap};
    AvsAlarms alarms{thread.descriptors, 2, 2};
    AvsThreadBootstrapPlan plan = bootstrap();
    AvsNativeWorkerPool workers{plan, thread.mutexes};
    AvsTasks tasks{thread.descriptors, workers, plan};
    AvsNativeFilesystem files;
    explicit SystemSoundRig(const std::filesystem::path &root)
        : files(resources, thread.descriptors, thread.mutexes, alarms, heap, root) {
        if (runAvsFilesystemBoot(image, files) != 0)
            throw Error("Unable to mount sound fixture");
    }
};
} // namespace rb::test
