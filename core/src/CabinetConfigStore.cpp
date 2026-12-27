#include "rb/CabinetConfigStore.hpp"
#include <fstream>
#ifdef __APPLE__
#include <stdio.h>
#include <cerrno>
#endif
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif
namespace rb {
namespace fs = std::filesystem;
namespace {
bool within(const fs::path &child, const fs::path &parent) {
    auto c = child.begin();
    for (auto p = parent.begin(); p != parent.end(); ++p, ++c)
        if (c == child.end() || *c != *p) return false;
    return true;
}
void writeBytes(const fs::path &path, const Bytes &bytes) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) throw Error("Cannot create cabinet configuration staging file");
    out.write(reinterpret_cast<const char *>(bytes.data()), std::streamsize(bytes.size()));
    out.flush();
    if (!out) throw Error("Cannot write cabinet configuration staging file");
    out.close();
    if (!out) throw Error("Cannot close cabinet configuration staging file");
}
#ifdef _WIN32
// A Windows reader may temporarily hold a configuration file without
// FILE_SHARE_DELETE. Never retry a replacement against a different file.
struct FileVersion {
    BY_HANDLE_FILE_INFORMATION data{};
    bool valid = false;
    explicit FileVersion(const fs::path &path) {
        HANDLE file = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
            OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (file == INVALID_HANDLE_VALUE) return;
        valid = GetFileInformationByHandle(file, &data) &&
            !(data.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_READONLY));
        CloseHandle(file);
    }
    bool matches(const fs::path &path) const {
        const FileVersion other(path);
        return valid && other.valid && data.dwVolumeSerialNumber == other.data.dwVolumeSerialNumber &&
            data.nFileIndexHigh == other.data.nFileIndexHigh && data.nFileIndexLow == other.data.nFileIndexLow &&
            data.nFileSizeHigh == other.data.nFileSizeHigh && data.nFileSizeLow == other.data.nFileSizeLow &&
            !CompareFileTime(&data.ftLastWriteTime, &other.data.ftLastWriteTime);
    }
};
void replaceWindows(const fs::path &temporary, const fs::path &target) {
    const FileVersion original(target), pending(temporary);
    for (unsigned attempt = 0;; ++attempt) {
        if (MoveFileExW(temporary.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            return;
        const auto error = GetLastError();
        if (attempt == 5 || !original.valid || !pending.valid ||
            (error != ERROR_SHARING_VIOLATION && error != ERROR_LOCK_VIOLATION && error != ERROR_ACCESS_DENIED))
            throw Error("Cannot replace cabinet configuration file (Windows error " + std::to_string(error) + ")");
        Sleep(4u << attempt); // Bounded to 124 ms. No deletion or in-place write fallback.
        if (fs::canonical(temporary.parent_path()) != temporary.parent_path() ||
            !original.matches(target) || !pending.matches(temporary))
            throw Error("Cabinet configuration changed during replacement");
    }
}
#endif
}
CabinetConfigStore::CabinetConfigStore(fs::path root, fs::path backups)
    : root_(fs::canonical(root)), backups_(fs::weakly_canonical(fs::absolute(backups))) {
    if (!fs::is_directory(root_) || within(backups_, root_) || within(root_, backups_))
        throw Error("Cabinet backup root must be separate from resource root");
}
void CabinetConfigStore::replace(const fs::path &relative, const Bytes &bytes) {
    commit(relative, bytes, false);
}
bool CabinetConfigStore::createMissing(const fs::path &relative, const Bytes &bytes) {
    return commit(relative, bytes, true);
}
bool CabinetConfigStore::commit(const fs::path &relative, const Bytes &bytes, bool onlyIfMissing) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (relative.empty() || relative.is_absolute() || relative.has_root_name())
        throw Error("Cabinet configuration path must be relative");
    for (const auto &part : relative)
        if (part == ".." || part == ".") throw Error("Cabinet configuration path traversal");
    const auto first = *relative.begin();
    if ((first != "prop" && first != "dev") || relative.extension() != ".xml")
        throw Error("Only cabinet XML configuration under prop/dev may be replaced");
    const auto target = root_ / relative;
    // Reject symlinks at every existing component, including the final file.
    const bool bootstrapClock = relative == fs::path("dev/nvram/clock.xml");
    auto cursor = root_;
    for (const auto &part : relative) {
        cursor /= part;
        if (bootstrapClock && cursor != target) {
            // A folder transfer may omit empty directories. Create only
            // the clock's two parents, checking each before descending.
            std::error_code ec;
            auto status = fs::symlink_status(cursor, ec);
            if (status.type() == fs::file_type::not_found) {
                fs::create_directory(cursor, ec);
                if (ec) throw Error("Cannot create " + cursor.lexically_relative(root_).string() +
                                    " in the selected game folder. " + ec.message());
                status = fs::symlink_status(cursor, ec);
            }
            if (ec || !fs::is_directory(status))
                throw Error("Invalid cabinet directory " + cursor.lexically_relative(root_).string() +
                            (ec ? ". " + ec.message() : ". Expected a directory without symlinks."));
            continue;
        }
        if (fs::is_symlink(fs::symlink_status(cursor))) throw Error("Cabinet configuration symlink");
    }
    if (!fs::is_directory(target.parent_path()))
        throw Error("Cabinet configuration directory is unavailable. Check " + relative.parent_path().string());
    if (onlyIfMissing && fs::exists(target)) {
        if (!fs::is_regular_file(target)) throw Error("Cabinet configuration is not a regular file");
        return false;
    }
    const auto backup = backups_ / relative;
    fs::create_directories(backup.parent_path());
    if (!within(fs::canonical(backup.parent_path()), backups_) || fs::is_symlink(fs::symlink_status(backup)))
        throw Error("Cabinet backup path escapes backup root");
    if (!onlyIfMissing && fs::exists(target)) {
        if (!fs::is_regular_file(target)) throw Error("Cabinet configuration is not a regular file");
        // First version is retained across later writes. Existing backups are
        // never overwritten. Failure to back up prevents replacement.
        if (!fs::exists(backup)) fs::copy_file(target, backup, fs::copy_options::none);
        else if (!fs::is_regular_file(backup)) throw Error("Cabinet backup is not a regular file");
    }
    // An exclusively created staging directory avoids clobbering user files.
    fs::path staging;
    for (unsigned i = 0; i < 1024; ++i) {
        const auto candidate = target.parent_path() / (".rbios-config-" + std::to_string(i));
        if (fs::create_directory(candidate)) { staging = candidate; break; }
    }
    if (staging.empty()) throw Error("Cannot reserve cabinet configuration staging directory");
    const auto temporary = staging / "replacement";
    try {
        writeBytes(temporary, bytes);
        if (onlyIfMissing) {
            // Publish without clobbering a file created between the check and
            // commit. Both names are on the same selected volume.
            std::error_code ec;
#ifdef __APPLE__
            // File providers can reject hard links. Publish on the same
            // volume without replacing a concurrently created file.
            if (::renamex_np(temporary.c_str(), target.c_str(), RENAME_EXCL) != 0)
                ec = std::error_code(errno, std::generic_category());
#else
            fs::create_hard_link(temporary, target, ec);
#endif
            if (ec && ec != std::errc::file_exists)
                throw Error("Cannot create " + relative.string() + ". " + ec.message());
            std::error_code ignored;
            fs::remove(temporary, ignored);
            fs::remove(staging, ignored);
            return !ec;
        }
#ifdef _WIN32
        replaceWindows(temporary, target);
#else
        fs::rename(temporary, target);
#endif
        // Replacement has committed. Cleanup failure must not report a failed
        // write after the destination has already changed.
        std::error_code cleanupError;
        fs::remove(staging, cleanupError);
        return true;
    } catch (...) {
        std::error_code ignored;
        fs::remove(temporary, ignored);
        fs::remove(staging, ignored);
        throw;
    }
}
}
