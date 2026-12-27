#include "rb/OriginalUpdate.hpp"
#include "rb/AvsMountRegistry.hpp"
#include "rb/AvsTasks.hpp"
#include "rb/Binary.hpp"
#include "rb/Ea3Packages.hpp"
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <filesystem>
#include <mutex>

namespace rb {
struct OriginalUpdate::Impl {
    AvsTasks &tasks;
    Ea3Packages &packages;
    // 100A01F0. The vector proxy and its owner use local indices, never host pointers.
    std::unique_ptr<uint8_t[]> record{new uint8_t[0x434]()}, proxy{new uint8_t[4]()};
    State info;
    mutable std::mutex gate;
    std::condition_variable wake;
    Impl(AvsTasks &t, Ea3Packages &p) : tasks(t), packages(p) {}
    void put(unsigned offset, uint32_t value) {
        std::memcpy(record.get() + offset, &value, 4);
    }
    void step(uint32_t n) {
        put(0, n);
        info.step = n;
    }
    void start(AvsMountRegistry &files) {
        record[4] = 1;
        put(540, 2);
        proxy[0] = 1;
        constexpr char path[] = "/e_drive/up";
        std::memcpy(record.get() + 564, path, sizeof(path));
        // 100A0150 reaches the update directory before starting the watcher.
        // Preserve existing contents and provision only the mapped E drive.
        info.removalDeclined = true;
        namespace fs = std::filesystem;
        std::string host, root;
        if (files.convertPath("/",root) < 0 || files.convertPath(path,host) < 0 ||
            !fs::path(root).is_absolute() || fs::path(host) != fs::path(root)/"dev/vfs/drive_e/up")
            throw Error("Unsafe update directory mapping. Check dev/vfs/drive_e/up");
        auto cursor = fs::path(root);
        std::error_code ec;
        for (const auto *part : {"dev","vfs","drive_e","up"}) {
            cursor /= part;
            auto status = fs::symlink_status(cursor,ec);
            if (status.type() == fs::file_type::not_found) {
                fs::create_directory(cursor,ec);
                if (ec) throw Error("Cannot create " + cursor.lexically_relative(root).string() +
                                    " in the game directory. " + ec.message());
                status = fs::symlink_status(cursor,ec);
            }
            if (ec || !fs::is_directory(status))
                throw Error("Invalid update directory " + cursor.lexically_relative(root).string());
        }
        { fs::directory_iterator opened(host, ec); }
        if (ec) throw Error("Cannot open dev/vfs/drive_e/up. " + ec.message());
        info.directoryOpened = true;
        std::unique_lock<std::mutex> lock(gate);
        const auto task = tasks.create(worker, reinterpret_cast<uintptr_t>(this), 8192, 2);
        if (task <= 0)
            throw Error("Cannot start the game package watcher");
        info.task = uint32_t(task);
        put(24, info.task);
        record[4] = 0;
        info.enabled = true;
        wake.notify_all();
    }
    static int32_t worker(uintptr_t arg) {
        auto &s = *reinterpret_cast<Impl *>(arg);
        std::unique_lock<std::mutex> lock(s.gate);
        s.wake.wait(lock, [&] { return !s.record[4] || s.record[6]; });
        uint32_t token = 0, listReads = 0;
        try {
            // 100A0140 -> 1009FD20. A null list is the offline retry path,
            // not a successful empty manifest. Never start an update transfer.
            while (!s.record[6]) {
                ++s.info.attempts;
                token = s.packages.openList();
                if (token) {
                    s.step(1);
                    s.put(20, 0);
                    Ea3Packages::Record entry{};
                    const int32_t result = s.packages.next(token, entry);
                    s.put(12, ++listReads);
                    if (result > 0) {
                        s.put(20, 1);
                        s.record[5] = 1;
                        s.info.transferRequested = true;
                        s.step(4);
                        break;
                    }
                }
                s.step(2);
                if (token && !s.packages.closeList(token))
                    throw Error("Cannot release package list");
                token = 0;
                s.step(3);
                s.info.waiting = true;
                s.wake.wait_for(lock, std::chrono::seconds(5), [&] { return s.record[6] != 0; });
                s.info.waiting = false;
                s.step(0);
            }
        } catch (...) {
            s.info.failed = true;
        }
        if (token) {
            try {
                if (!s.packages.closeList(token))
                    s.info.failed = true;
            } catch (...) {
                s.info.failed = true;
            }
        }
        return s.info.failed ? -1 : 0;
    }
    ~Impl() {
        if (!info.task)
            return;
        {
            std::lock_guard<std::mutex> lock(gate);
            record[6] = 1;
        }
        wake.notify_all();
        tasks.wait(info.task);
        tasks.destroy(info.task);
    }
};
OriginalUpdate::OriginalUpdate(AvsMountRegistry &files, AvsTasks &t, Ea3Packages &p)
    : impl_(std::make_unique<Impl>(t, p)) {
    impl_->start(files);
}
OriginalUpdate::~OriginalUpdate() = default;
OriginalUpdate::State OriginalUpdate::state() const {
    std::lock_guard<std::mutex> lock(impl_->gate);
    auto result = impl_->info;
    result.progressPercent = impl_->packages.state().progressPercent;
    return result;
}
} // namespace rb
