#pragma once
#include "rb/AvsDefaultFile.hpp"
#include "rb/AvsBlockHeap.hpp"
#include <filesystem>
#include "rb/AvsMount.hpp"
#include <memory>
namespace rb {
class AvsMountedFile;
class AvsDescriptors;
class AvsResourcePool;
class AvsServiceMutex;
class AvsImageFile;
class AvsImageFilesystem;
class IfsArchive;
class AvsMountRegistry {
public:
    struct State;
    explicit AvsMountRegistry(uint32_t descriptorCapacity = 256, uint32_t mountCapacity = 32);
    // Boot-owned mode borrows the runtime services. All operations, including
    // teardown, require registered AVS threads. Teardown closes outstanding files.
    AvsMountRegistry(AvsDescriptors &, AvsResourcePool &mounts, AvsResourcePool &files, AvsServiceMutex &);
    AvsMountRegistry(const AvsMountRegistry &) = delete;
    AvsMountRegistry &operator=(const AvsMountRegistry &) = delete;
    ~AvsMountRegistry();
    // Explicitly registers the recovered read-only native capability. This is
    // not the original addfs API, which requires all 27 filesystem callbacks.
    void registerReadOnlyDefaultFilesystem();
    int32_t mount(const AvsMountRequest &);
    int32_t unmount(std::string_view virtualPath);
    int32_t open(std::string_view virtualPath, std::unique_ptr<AvsMountedFile> &,
                 uint32_t flags = 1, uint16_t permissions = 0444);
    int32_t convertPath(std::string_view virtualPath, std::string &hostPath) const;
    // Read immutable members through AVS descriptors before a package unmounts.
    IfsArchive readImage(std::string_view virtualPath);
    size_t mountedCount() const;
    std::string_view currentDirectory() const;
private:
    friend class AvsNativeFilesystem;
    int32_t mount(const AvsMountRequest &, AvsMutexes *imageMutexes);
    void bindDefault(const std::filesystem::path &root, AvsBlockHeap &heap);
    void detachDefault();
    std::shared_ptr<State> state_;
};
class AvsMountedFile {
public:
    ~AvsMountedFile();
    AvsMountedFile(const AvsMountedFile &) = delete;
    AvsMountedFile &operator=(const AvsMountedFile &) = delete;
    int32_t read(void *buffer, uint32_t size);
    int32_t readv(const std::vector<AvsReadBuffer> &buffers);
    int64_t seek(int64_t offset, int origin);
    bool stat(AvsFileStat &info) const;
    int32_t close();
    uint32_t descriptor() const { return token_; }
private:
    friend class AvsMountRegistry;
    AvsMountedFile(std::shared_ptr<AvsMountRegistry::State>, uint32_t mount);
    std::shared_ptr<AvsMountRegistry::State> state_;
    static int32_t dispose(uintptr_t);
    int32_t finish();
    uint32_t mount_, token_ = 0;
    void *slot_ = nullptr;
    AvsBlockHeap::Lease work_;
    AvsDefaultFile file_;
    std::shared_ptr<AvsImageFilesystem> imageOwner_;
    std::unique_ptr<AvsImageFile> image_;
};
}
