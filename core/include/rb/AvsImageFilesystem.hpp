#pragma once
#include "rb/Assets.hpp"
#include "rb/AvsMountRegistry.hpp"

namespace rb {
// libavs-win32 10023270. An image owns a type-12 backing descriptor. Member
// offsets are relative to that handle, never native paths or process addresses.
class AvsImageFilesystem {
  public:
    AvsImageFilesystem(AvsDescriptors &, AvsMutexes &);
    int32_t mount(AvsMountRegistry &, const std::string &device, AvsBlockHeap &);
    int32_t open(std::string_view suffix, uint32_t flags, std::unique_ptr<AvsImageFile> &);
    const std::vector<IfsEntry> &entries() const {
        return entries_;
    }
    static std::string memberPath(std::string_view key);

  private:
    friend class AvsImageFile;
    struct Node {
        uint32_t offset, size;
        int32_t timestamp;
        bool directory;
    };
    AvsServiceMutex guard_;
    AvsBlockHeap::Lease tree_;
    std::unique_ptr<AvsMountedFile> source_;
    std::map<std::string, Node> nodes_;
    std::vector<IfsEntry> entries_;
};
class AvsImageFile {
  public:
    AvsImageFile(AvsImageFilesystem &, const AvsImageFilesystem::Node &);
    int32_t read(const AvsReadBuffer *, size_t count);
    int64_t seek(int64_t, int);
    bool stat(AvsFileStat &) const;

  private:
    AvsImageFilesystem &image_;
    AvsImageFilesystem::Node node_;
    uint32_t position_ = 0;
};
} // namespace rb
