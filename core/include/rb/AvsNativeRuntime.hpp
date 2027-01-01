#pragma once
#include "rb/AvsArena.hpp"
#include "rb/AvsBootConfig.hpp"
#include "rb/Property.hpp"
#include "rb/OriginalLauncher.hpp"
#include "rb/OriginalGameMain.hpp"
#include <optional>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace rb {
class Ea3Discovery;
// Owns the recovered startup prefix on one real native thread. It does not
// manufacture a completed AVS boot or dispatch an unrecovered game scene.
class AvsNativeRuntime {
public:
    enum class Stage { earlyLog, descriptors, platform, tasks, workers, mutexes,
        synchronization, alarms, descriptorService, mainThread, filesystem,
        privateNetwork, privateHeap, standardStreams, standardHeap, environment, clock, mounts, clockFile, network, sntp, netsci, logger, finish,
        launcher, cabinetDefaults, ea3Configuration, gameIdentity, gameNvram, gameAps, ea3Policy,
        ea3Boot, ea3Import, ea3Debug, ea3Profile, ea3Time, ea3Services, ea3Xrpc,
        ea3Protocol, ea3Modules, ea3ServiceList, ea3Messages, ea3Routes, ea3Keepalive,
        ea3Session, ea3Options, ea3Metadata, ea3Facility, ea3ClientInput, ea3Client,
        ea3ClientWorker, ea3CoreMachines, ea3OptionalModules, ea3Pos,
        ea3PosConfiguration, ea3PosOptions, ea3PosRules, ea3Bookkeeping, ea3Share,
        ea3ShareConfiguration, ea3ShareDirectory, ea3ShareEntries, ea3ShareFiles, ea3ShareControl,
        ea3ShareCommands, ea3ShareServer, ea3ShareListener, ea3ShareCircle,
        ea3ShareCircleConfig, ea3ShareInterface, ea3SharePackages, ea3PackageBuffers,
        ea3PackageMachine, ea3PackageListTask, ea3PackageDownloadTask, ea3ShareFix, ea3Coin,
        ea3CoinModule, ea3CoinConfiguration, ea3CoinSlots, ea3CoinOptions, ea3CoinRules, ea3CoinTask,
        ea3Traceroute, ea3Icmp, ea3Udp, ea3DiagnosticTask, ea3Status, ea3Clients,
        ea3SecondaryPos, ea3SecondaryPackages, ea3Start, ea3RegisterPrimary, ea3ServiceRequest,
        ea3Watchers, ea3Fix, gameMain, gameWrapper, gameConstruct, gameInitialize, gameSeed,
        gameDelay, gameWindow, gameDevice, gamePresent, gameTargets, gameBind, gamePaths, gameBoot, gameData,
        gameCommon, gamePhase, gameStageResult, gameAccount, gameItems, gameAnnouncements,
        gamePlayerInfo, gamePlayerConfig, gameMusicInfo, gameMusicRecord, gameCabinetSettings, gameCabinetLog, gameHitChart,
        gameShopScores, gameShopDaily, gameItemShop, gameClassCheck, gamePlayerParam, gameEpisode,
        gameContinue, gameTopRanker, gameRivalScore, gameLoginBonus, gameMyList, gameShareBox,
        gameRivalRanking, gameRankPoints, gameJustCollection, gameCharaCard, gameQuest, gamePickUpFriend,
        gameGhost, gameGeneralEvent, gameAuxFirst, gameAuxTree, gameAuxThird, gameAuxFourth,
        gameFileCache, gameMount, gameNetwork, gameNetworkConstruct, gameNetworkReset,
        gameReceive, gameDatagram, gameStream, gameLocalAddress, gameStreamTable, gameDatagramTable,
        gamePublish, gameEndpoint, gameForward,
        gameBmAllocator, gameBmBoot, gameAfpMemory, gameAfpBoot, gameAfpStreams,
        gameAfpuMemory, gameAfpuBoot, gameRenderBinding, gameViewport, gameEffects,
        gameRenderCapacity, gameBmResources, gameBmSlots, gameBmCapabilities, gameBmReset,
        gameBmSprites, gameBmLayers, gameBmNames, gameBmDraw, gamePostBm,
        gameResidentFirst, gameResidentSecond, gameSound, gameSoundConstruct, gameSoundDevice,
        gameSoundMixer, gameSoundMaster, gameSoundTask, gameSoundSelection, gameSoundPath,
        gameSoundTable, gameSoundFirst, gameSoundBank, gameSoundReset, gameTaboo,
        gameWordParse, gameWordAppend, gameFonts, gameFontFiles, gameFontWorkspace, gameFontAtlas,
        gameFontInitial, gameFontStyles, gameFontRegional, gameErrorStatus, gameErrorShow,
        gameDispatcher, gameProcessAccess, gameProcessMail, gameProcessTable, gameProcessAdmit,
        gameBootScene, gameProcessBind, gameFlags, gameLogProbes, gameFrequency, gameCabinetIo,
        gameInitialized, gameLoop, gameFrameCounter, gamePump, gameFrameErrors, gameFrameNetwork,
        gameFrameGraphics, gameFrameProcesses, gameSceneEnter, gameUpdate, gameProgress,
        gameFrameDisplay, gameBootLabels, gameFramePresent, gameFrameSound, gameDeviceTask,
        gameDeviceCollect,gameDeviceError,gameDevicePanel,gameDeviceWait,gameDeviceReady };
    enum class Status { idle, starting, blocked, booted, failed, stopped };
    struct Context {
        AvsArena standard, avs;
        int32_t standardUtcOffset;
        // Headless prefix tests supply neither path and never use the process cwd.
        std::string resourceRoot = {}, backupRoot = {};
        // SNTP uses the property tree itself, not the 2,528-byte import map.
        std::optional<Property> sntp = {}, log = {};
        std::optional<std::array<uint8_t, 6>> cabinetInterface = {};
        std::optional<LauncherPlatform> launcher = {};
        OriginalGameMain::Input game{};
        AvsInterfaceTable gameInterfaces{};
        // Only the game and local TEST display use this snapshot. It is not a
        // source for cabinet identity, discovery payloads or remote listeners.
        std::function<AvsInterfaceTable()> readGameInterface = {};
        // Read the verified module only once the application binds its allocator.
        std::function<OriginalGameTables()> gameTables = {};
        std::shared_ptr<OriginalSoundOutput> sound = {};
        std::shared_ptr<OriginalFontDevice> fonts = {};
        // Called on the owner only for failure after start() published a
        // running report. Dispatch UI work asynchronously and never join here.
        std::function<void(Stage, const std::string &)> onRuntimeFailure = {};
        std::shared_ptr<Ea3Discovery> discovery = {};
        std::function<void(const std::string &)> onServiceNotice = {};
    };
    struct ServiceHandles {
        uint32_t filesystemMutex = 0;
        std::array<uint32_t, 4> filesystemPools{};
        uint32_t tableMutex = 0, socketMutex = 0, socketPool = 0;
        uint32_t cacheCondition = 0, xrpcMutex = 0;
        uint32_t loggerTask = 0, loggerAlarm = 0, loggerMutex = 0;
        uint32_t serviceListMutex = 0, serviceListEvent = 0, serviceListTask = 0, serviceListAlarm = 0;
        uint32_t notifierPool = 0, messageMutex = 0;
        uint32_t posMutex = 0, bookkeepingMutex = 0, bookkeepingEvent = 0, bookkeepingTask = 0;
        uint32_t shareMutex = 0, shareEntryMutex = 0, shareEntryPool = 0, shareAlarm = 0;
        uint32_t shareCommandMutex = 0, shareCommandPool = 0, shareEvent = 0, shareTask = 0;
        uint32_t shareSocket = 0, shareListenerTask = 0, shareAllowMutex = 0, shareCommMutex = 0;
        uint32_t packageListPool = 0, packageFilePool = 0, packageMutex = 0, packageSwapMutex = 0;
        uint32_t packageEvent = 0, packageListTask = 0, packageDownloadTask = 0;
        uint32_t eacoinMutex = 0, eacoinEvent = 0, eacoinTask = 0;
        uint32_t primaryEventTask = 0;
        uint32_t gameRamfs = 0, gameDrive = 0;
        uint32_t diagnosticsIcmp = 0, diagnosticsUdp = 0, diagnosticsMutex = 0, diagnosticsTask = 0;
        uint32_t statusMutex = 0, statusTask = 0, statusServer = 0;
        uint32_t keepaliveMutex = 0, keepaliveEvent = 0;
        uint32_t sessionMutex = 0, sessionWake = 0, sessionCompletion = 0, sessionTask = 0;
        uint32_t servicesMutex = 0, facilityMutex = 0;
        uint32_t clientEvent = 0, clientWorker = 0, clientWake = 0, clientCompletion = 0;
        uint32_t clientRpcMutex = 0, clientCoreMutex = 0, clientEventMutex = 0;
        uint32_t sntpSocket = 0, sntpTask = 0, sntpMutex = 0, sntpWriteMutex = 0;
        uint32_t privateMutex = 0, standardMutex = 0, clockMutex = 0, clockAlarm = 0;
    };
    struct Report {
        Stage stage = Stage::descriptors;
        Status status = Status::idle;
        // AVS core initialization only; not launcher, EA3 or game readiness.
        bool bootComplete() const { return status == Status::booted; }
        bool threadPrefixReady = false;
        ServiceHandles handles;
        uint64_t threadArenaBytes = 0, filesystemArenaBytes = 0;
        uint32_t privateHeapBlocks = 0, privatePayloadOffset = 0, privateUsedBytes = 0;
        uint32_t standardHeapBlocks = 0, standardPayloadOffset = 0;
        int32_t gmtOffset = 0, localOffset = 0;
        uint32_t registeredFilesystems = 0, mountedFilesystems = 0;
        bool clockRestored = false, clockCreated = false;
        uint32_t registeredProtocols = 0, addressCacheCapacity = 0;
        bool sntpBackup = false, sntpWaiting = false;
        uint32_t sntpServerAttempts = 0, cabinetHeapBytes = 0, sntpHeapBytes = 0;
        int32_t netsciRegistration = 0;
        uint32_t descriptorGroup = 0;
        std::string bootLog;
        bool tlsRegistered = false, gameInitRan = false;
        bool ea3ConfigReady = false, ea3TimeReady = false;
        uint32_t ea3Finalizers = 0, ea3FilterCount = 0, ea3Modules = 0, ea3Methods = 0;
        uint32_t serviceListCount = 0, serviceRetryMs = 0, ea3Routes = 0;
        uint32_t clientMachines = 0, clientOperationMask = 0, clientBufferBytes = 0;
        uint32_t posConfigBytes = 0, posRules = 0, posNames = 0;
        uint32_t bookkeepingLoaded = 0, bookkeepingInvalid = 0, bookkeepingWriteFailures = 0;
        uint32_t shareFinalizers = 0, shareEntryCapacity = 0, shareCommandCapacity = 0;
        uint32_t shareFiles = 0, shareWriteFailures = 0;
        uint64_t shareBytes = 0;
        uint32_t shareBindCalls = 0, shareOptionFailures = 0, shareCircleWorkBytes = 0;
        bool shareListening = false, shareInterfaceUnavailable = false;
        uint32_t packageUnavailableWorkers = 0;
        bool packageWaiting = false;
        uint32_t secondaryClients = 0;
        // Returning from EA3 boot is separate from a positive service response.
        bool ea3BootReturned = false;
        uint32_t ea3Watchers = 0, primaryDispatches = 0, primaryGroup = 0;
        std::optional<int32_t> serviceAdmission;
        std::string discoverySummary, trackerSummary;
        bool trackerSubmissionUnavailable = false;
        bool diagnosticsWaiting = false;
        int32_t statusPending = -1;
        uint32_t serviceBootPhase = 0, serviceBootCode = 0;
        uint32_t eacoinConfigBytes = 0, eacoinSlots = 0, eacoinRules = 0, eacoinNames = 0;
        bool eacoinEnabled = false, eacoinOptions = false, eacoinTracking = false, eacoinWaiting = false;
        bool shareConfigLoaded = false, shareDirectoryOpened = false;
        uint32_t keepalivePeers = 0;
        bool keepaliveRestored = false;
        OriginalLauncher::Results launcher;
        OriginalGameMain::State game;
        bool failed = false;
        std::string message;
        std::vector<std::string> trace;
        uint64_t originalArenaBytes = 0;
        uint32_t mainDescriptor = 0, descriptorMutex = 0, initialWorkers = 0;
        uint32_t processors = 0, spinCount = 0;
        bool alarmEntered = false, alarmPriorityApplied = false;
    };
    // A stage observer supports deterministic allocation/cancellation fault
    // tests. It runs before the named stage and cannot declare stage success.
    using BeforeStage = std::function<void(Stage)>;
    AvsNativeRuntime();
    ~AvsNativeRuntime();
    AvsNativeRuntime(const AvsNativeRuntime &) = delete;
    AvsNativeRuntime &operator=(const AvsNativeRuntime &) = delete;
    Report start(const AvsBootConfigImage &, uint32_t processAffinityMask,
                 uint64_t avsHeapBytes, BeforeStage = {});
    Report start(const AvsBootConfigImage &, uint32_t processAffinityMask, Context, BeforeStage = {});
    void requestStop();
    void stop();
    Report report() const;
    static const char *address(Stage) noexcept;
    // Apple exposes an online processor count, not a Windows affinity mask.
    // The adapter represents that count as the original 32-bit low-bit mask.
    static uint32_t nativeProcessAffinityMask();
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace rb
