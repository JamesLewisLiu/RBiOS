#pragma once
#include "rb/AvsNativeFilesystem.hpp"
#include "rb/CabinetConfigStore.hpp"
#include "rb/AvsStandardServices.hpp"
#include "rb/AvsTls.hpp"
#include "rb/OriginalEntryIdentity.hpp"
#include "rb/OriginalCabinet.hpp"
#include <functional>
#include <optional>

namespace rb {
// Native launch dependencies. A missing adapter stops the caller, rather than
// accepting a default transport or trying to execute a Windows module.
struct LauncherPlatform {
    AvsTlsFactory makeTls;
    std::function<PropertyDocument(const Bytes &)> decodeXml;
};

class OriginalLauncher {
public:
    struct Results {
        uint32_t installedDefaults = 0, rebuiltFiles = 0;
        bool appFallback = false, identFallback = false, accountFound = false;
        bool rebuildSucceeded = false, apsMatched = false;
        bool usedOfflineCabinetDefaults = false;
    };
    OriginalLauncher(AvsNativeFilesystem &, AvsBootEnvironment &, const LauncherPlatform &,
                     std::filesystem::path backupRoot);
    void copyDefaults();
    void loadConfiguration();
    void initializeIdentity();
    void rebuildNvram();
    // Returns false for an unported write branch, never for successful init.
    bool checkApsManager();
    bool cabinetServiceEnabled(uint32_t regionSetting) const;
    // Refresh the MBR software fields after entry_init. Cabinet defaults are
    // confined to this offline session, never a remote or player identity.
    Property &prepareOfflineEa3();
    void releaseBootDocuments();
    std::optional<PropertyDocument> readKeepalive(AvsArenaSpan) const;
    std::optional<PropertyDocument> readCoinOptions(AvsArenaSpan) const;
    std::optional<PropertyDocument> readEacoinOptions(AvsArenaSpan) const;
    std::optional<Bytes> readBookkeeping(unsigned bank) const;
    std::optional<PropertyDocument> readGameRecord(OriginalCabinet::Record) const;
    bool writeGameOptions(OriginalCabinet::Prices);
    bool writeTestBook(const OriginalCabinet::BookRecord &);
    bool writeTestGame(const OriginalCabinet::GameRecord &);
    bool writeTestSound(const OriginalCabinet::SoundRecord &);
    bool writeTestClock(const OriginalCabinet::ClockRecord &);
    bool writeTestNetwork(const OriginalCabinet::NetworkRecord &);
    std::optional<PropertyDocument> readShareConfig(std::string_view path) const;
    std::optional<PropertyDocument> readUploader() const;
    const Results &results() const { return results_; }
    const OriginalEntryIdentity &identity() const { return identity_; }
    const std::array<uint8_t,16> &softwareId() const { return code_; }
    const PropertyDocument &ea3() const { return ea3_; }
    const PropertyDocument &app() const { return app_; }
private:
    std::optional<Bytes> read(std::string_view path) const;
    PropertyDocument parse(const Bytes &) const;
    bool save(const std::string &name, const Bytes &, bool onlyMissing);
    bool repair(const char *name, const char *root, const char *marker);
    AvsNativeFilesystem &files_;
    AvsBootEnvironment &env_;
    LauncherPlatform platform_;
    std::filesystem::path backupRoot_;
    std::unique_ptr<CabinetConfigStore> store_;
    Results results_;
    OriginalEntryIdentity identity_;
    std::array<uint8_t,16> code_{};
    std::string account_;
    bool korea_ = false;
    PropertyDocument ea3_, app_;
};
} // namespace rb
