#include "rb/AvsNativeRuntime.hpp"
#include "rb/OriginalGameXrpc.hpp"
#include "rb/Ea3Bootstrap.hpp"
#include "rb/AvsBootClock.hpp"
#include "rb/AvsBootLogger.hpp"
#include "rb/AvsBootServices.hpp"
#include "rb/AvsNativeFilesystem.hpp"
#include "rb/AvsNetworkBootstrap.hpp"
#include "rb/AvsStandardServices.hpp"
#include "rb/AvsSntp.hpp"
#include "rb/AvsReservedAlarmTask.hpp"
#include "rb/AvsSynchronizationPools.hpp"
#include "rb/AvsTasks.hpp"
#include "rb/AvsThreadContext.hpp"
#include "rb/AvsThreadLocal.hpp"
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <chrono>
#include <future>
#include <mutex>
#include <stdexcept>
#include <thread>
#if defined(_WIN32)
#define NOMINMAX
#include <windows.h>
#endif

namespace rb {
namespace {
thread_local const void *activeRuntimeOwner = nullptr;
uint32_t read(const AvsBootConfigImage &image, size_t offset, size_t bytes = 2) {
    uint32_t value = 0;
    for (size_t i = 0; i < bytes; ++i) value |= uint32_t(image[offset+i]) << (8*i);
    return value;
}
}
struct AvsNativeRuntime::Impl {
    std::mutex lifecycle, mutex;
    std::condition_variable wake;
    std::thread owner;
    bool stopping = false;
    std::atomic<uint32_t> bookkeepingWriteFailures{0};
    std::atomic<uint32_t> shareWriteFailures{0};
    Report state;

    void execute(AvsBootConfigImage image, uint32_t mask, Context context,
                 BeforeStage before, std::promise<Report> ready) {
        Report report;
        report.status = Status::starting;
        auto &arena = context.avs;
        bool published = false;
        struct OwnerBinding {
            explicit OwnerBinding(const void *value) { activeRuntimeOwner = value; }
            ~OwnerBinding() { activeRuntimeOwner = nullptr; }
        } ownerBinding(this);
        const auto checkCancellation = [&] {
            std::lock_guard<std::mutex> lock(mutex);
            if (stopping) throw std::runtime_error("Native AVS startup cancelled");
        };
        const auto enter = [&](Stage stage) {
            report.stage = stage;
            checkCancellation();
            if (before) before(stage);
            checkCancellation();
        };
        try {
            enter(Stage::earlyLog);
            const auto *log = context.log ? &*context.log : nullptr;
            AvsEarlyLog early(log);
            early.write(3, "boot: AVS2 2.15.8 r6631,win32\n");
            enter(Stage::descriptors);
            const auto count = read(image,68);
            arena.take((24ull * (count + 4) + 15) & ~15ull);
            AvsDescriptors descriptors(count);
            report.trace.push_back("Descriptor pool allocated: " + std::to_string(count));

            enter(Stage::platform);
            // Native TLS is a statically allocated C++ TLS slot. The monotonic
            // clock and native recursive synchronization replace Windows TLS,
            // multimedia tick resolution and critical-section spin primitives.
            // No Windows priority-boost or timer-resolution result is invented.
            if (AvsThreadLocal::currentIdentity()) throw std::logic_error("Runtime thread already has AVS TLS");
            const auto plan = planAvsThreadBootstrap(image,mask);
            report.processors = plan.processorCount;
            report.spinCount = plan.spinCount;
            report.trace.push_back("Native thread policy and TLS prepared");

            // Declaration order keeps borrowed arenas alive beyond their owners,
            // even when initialization fails halfway through the original chain.
            std::unique_ptr<AvsResourcePool> taskPool, mutexPool;
            AvsMutexes mutexes(descriptors);
            AvsTaskCompletionRegistry completions;
            enter(Stage::tasks);
            arena.take(plan.taskArenaBytes);
            taskPool = std::make_unique<AvsResourcePool>(descriptors,AvsTasks::recordSize(),
                plan.threadCount,AvsTasks::recordAlignment());
            report.trace.push_back("Task resource pool and completion registry initialized");

            enter(Stage::workers);
            arena.take(plan.workerArenaConsumedBytes);
            AvsNativeWorkerPool workers(plan,mutexes);
            AvsTasks tasks(descriptors,workers,plan,*taskPool,&completions);
            report.initialWorkers = uint32_t(workers.initialStartOrder().size());
            report.trace.push_back("Native worker pool started: " + std::to_string(report.initialWorkers));

            enter(Stage::mutexes);
            const auto mutexBytes = AvsResourcePool::wrapperArenaBytes(16,read(image,106));
            mutexPool = std::make_unique<AvsResourcePool>(descriptors,16,read(image,106),8,arena.take(mutexBytes));
            mutexes.bindResourcePool(*mutexPool,uint16_t(read(image,118)));
            report.trace.push_back("Mutex pool bound with original delay setting");

            enter(Stage::synchronization);
            const uint32_t sizes[] = {20,24,4,20};
            for (size_t i = 0; i < 4; ++i)
                arena.take(AvsResourcePool::wrapperArenaBytes(sizes[i],read(image,108+2*i)));
            AvsSynchronizationPools synchronization(descriptors,image);
            report.trace.push_back("Condition, event, semaphore and condition-state arenas allocated");

            enter(Stage::alarms);
            arena.take(40ull * read(image,116)); // 10040BC0 returns start + count * 40.
            AvsAlarms alarms(descriptors,uint16_t(read(image,116)),plan.semaphoreLimit);
            AvsReservedAlarmTask alarmTask(descriptors,mutexes,alarms);
            alarmTask.start();
            const auto alarm = alarmTask.status();
            if (!alarm.taskEntered || alarm.failed) throw std::runtime_error("Reserved alarm worker did not enter its task");
            report.alarmEntered = alarm.taskEntered;
            report.alarmPriorityApplied = alarm.priorityApplied;
            report.trace.push_back("Reserved alarm task 0x40003 entered on its private worker");
            arena.align16();
            report.threadArenaBytes = arena.used();

            enter(Stage::descriptorService);
            report.descriptorMutex = mutexes.startDescriptorService();
            report.trace.push_back("Descriptor service mutex started");
            enter(Stage::mainThread);
            AvsNativeThreadPriority priorities;
            AvsThreadContext main(descriptors,mutexes,priorities);
            main.start(read(image,120,4));
            report.mainDescriptor = main.descriptor();
            report.trace.push_back("Original main-thread context bound on the runtime owner");

            report.threadPrefixReady = true;
            enter(Stage::filesystem);
            AvsFilesystemResources filesystem(descriptors, mutexes, image, arena);
            arena.align16();
            report.filesystemArenaBytes = arena.used() - report.threadArenaBytes;
            auto &handles = report.handles;
            handles.filesystemMutex = filesystem.mutexToken();
            for (size_t i = 0; i < handles.filesystemPools.size(); ++i)
                handles.filesystemPools[i] = filesystem.pool(AvsFilesystemResources::Kind(i)).descriptor();
            report.trace.push_back("Filesystem pools: " + std::to_string(read(image,128)) + " types, " +
                std::to_string(read(image,130)) + " mounts, " + std::to_string(read(image,132)) +
                " tables, " + std::to_string(read(image,134)) + " files");

            enter(Stage::privateNetwork);
            AvsPrivateNetwork network(descriptors, mutexes, image, arena);
            arena.align16();
            handles.tableMutex = network.tableMutex();
            handles.socketMutex = network.socketMutex();
            if (network.sockets()) handles.socketPool = network.sockets()->descriptor();
            report.originalArenaBytes = arena.used();
            report.trace.push_back("Private network records initialized without opening sockets");

            enter(Stage::privateHeap);
            if (arena.remaining() <= 0x10000) throw std::runtime_error("AVS private heap requires more than 64 KiB");
            AvsBlockHeap heap(descriptors, mutexes, arena.tail(), AvsBlockHeap::Kind::privateHeap);
            handles.privateMutex = heap.mutexToken();
            report.privateHeapBlocks = heap.geometry().blocks;
            report.privatePayloadOffset = heap.geometry().payloadOffset;
            report.trace.push_back("Private heap initialized: " + std::to_string(report.privateHeapBlocks) + " blocks");

            enter(Stage::standardStreams);
            AvsStandardStreams streams(descriptors, heap);
            report.trace.push_back("Reserved stdin, stdout and stderr descriptors bound");
            enter(Stage::standardHeap);
            AvsBlockHeap standard(descriptors, mutexes, context.standard.tail(), AvsBlockHeap::Kind::standardHeap);
            handles.standardMutex = standard.mutexToken();
            report.standardHeapBlocks = standard.geometry().blocks;
            report.standardPayloadOffset = standard.geometry().payloadOffset;
            enter(Stage::environment);
            AvsBootEnvironment environment(heap, image[0] != 0);
            report.privateUsedBytes = heap.usage().usedBytes;
            report.trace.push_back("Standard heap and AVS environment initialized");

            enter(Stage::clock);
            AvsBootClock clock(descriptors, mutexes, alarms, image,
                               AvsBootClock::nativeSources(context.standardUtcOffset));
            handles.clockMutex = clock.mutexToken();
            handles.clockAlarm = clock.alarmToken();
            report.gmtOffset = clock.settings().gmtOffset;
            report.trace.push_back("Clock initialized with 60-second correction alarm");
            enter(Stage::mounts);
            std::unique_ptr<AvsNativeFilesystem> backend;
            std::unique_ptr<AvsNetworkBootstrap> systemNetwork;
            std::unique_ptr<AvsSntp> sntp;
            std::unique_ptr<AvsBootLogger> logger;
            std::unique_ptr<OriginalLauncher> launcher;
            std::unique_ptr<Ea3Bootstrap> ea3;
            std::unique_ptr<OriginalGameMain> game;
            std::unique_ptr<PropertyDocument> networkProperty;
            const Property *sntpProperty = nullptr;
            if (context.resourceRoot.empty()) {
                report.message = "No game directory was supplied for AVS mounting.";
            } else {
                backend = std::make_unique<AvsNativeFilesystem>(filesystem, descriptors, mutexes,
                                                               alarms, heap, context.resourceRoot);
                runAvsFilesystemBoot(image, *backend);
                report.registeredFilesystems = uint32_t(backend->registeredCount());
                report.mountedFilesystems = uint32_t(filesystem.registry().mountedCount());
                report.trace.push_back("Registered " + std::to_string(report.registeredFilesystems) +
                    " filesystem types; mounted " + std::to_string(report.mountedFilesystems) + " devices");
                enter(Stage::clockFile);
                const auto result = loadAvsClockFile(*backend, clock, context.backupRoot);
                report.clockRestored = result == AvsClockFileResult::restored;
                report.clockCreated = result == AvsClockFileResult::created;
                report.gmtOffset = clock.current().gmt;
                report.localOffset = clock.current().local;
                report.privateUsedBytes = heap.usage().usedBytes;
                report.trace.push_back(report.clockRestored ? "Cabinet clock offsets loaded" :
                                                             "Created missing cabinet clock configuration");
                enter(Stage::network);
                // 10014140 logs and continues when the optional property file
                // cannot be opened. A readable file still requires the original
                // AVS property-query adapter and must fail explicitly here.
                if (image[2002] != 0) {
                    std::string path;
                    while (path.size() < 256 && image[2002 + path.size()] != 0)
                        path.push_back(char(image[2002 + path.size()]));
                    if (path.size() == 256)
                        throw std::runtime_error("AVS network configuration path is unterminated");
                    std::unique_ptr<AvsMountedFile> propertyFile;
                    const auto opened = filesystem.registry().open(path, propertyFile, 1, 0644);
                    if (opened != 0) {
                        if (propertyFile) propertyFile->close();
                        propertyFile.reset();
                        early.write(2, "boot: avs_fs_open_r() failed for network config; using defaults\\n");
                    } else {
                        Bytes bytes;
                        std::array<uint8_t,4096> buffer{};
                        for (;;) {
                            const auto count = propertyFile->read(buffer.data(), uint32_t(buffer.size()));
                            if (count < 0) throw std::runtime_error("AVS network property read failed");
                            if (!count) break;
                            if (bytes.size() > 16 * 1024 * 1024 - size_t(count))
                                throw std::runtime_error("AVS network property is too large");
                            bytes.insert(bytes.end(), buffer.begin(), buffer.begin() + count);
                        }
                        if (propertyFile->close() < 0)
                            throw std::runtime_error("AVS network property close failed");
                        auto decoded = PropertyDocument::decode(bytes);
                        networkProperty = std::make_unique<PropertyDocument>(std::move(decoded));
                        sntpProperty = networkProperty->root.name == "sntp" ? &networkProperty->root :
                            networkProperty->root.child("sntp");
                    }
                }
                systemNetwork = std::make_unique<AvsNetworkBootstrap>(descriptors, synchronization,
                                                                     network, plan.semaphoreLimit);
                handles.cacheCondition = systemNetwork->conditionToken();
                report.addressCacheCapacity = systemNetwork->cacheSettings().capacity;
                report.registeredProtocols = uint32_t(systemNetwork->protocols().size());
                report.trace.push_back("Local AVS protocols registered: " + std::to_string(report.registeredProtocols) +
                                       "; address cache entries: " + std::to_string(report.addressCacheCapacity));
                enter(Stage::sntp);
                report.cabinetHeapBytes = report.privateUsedBytes;
                sntp = std::make_unique<AvsSntp>(sntpProperty ? sntpProperty : (context.sntp ? &*context.sntp : nullptr), descriptors,
                    mutexes, heap, network, *systemNetwork, filesystem.registry(), clock, tasks);
                const auto sync = sntp->state();
                handles.sntpSocket = sync.socket;
                handles.sntpTask = sync.task;
                handles.sntpMutex = sync.mutex;
                handles.sntpWriteMutex = sync.writeMutex;
                report.sntpBackup = sync.restored;
                report.sntpWaiting = sync.waiting;
                report.sntpServerAttempts = sync.config.attempts;
                report.privateUsedBytes = heap.usage().usedBytes;
                report.trace.push_back(sync.restored ? "SNTP clock backup restored" : "SNTP using local clock baseline");
                report.trace.push_back("SNTP worker waiting offline; " + std::to_string(sync.config.attempts) +
                    " address candidates, no DNS or external clock adjustment");
                if (!sync.timeoutsApplied) report.trace.push_back("SNTP socket timeout option unavailable");
                report.sntpHeapBytes = report.privateUsedBytes;
                enter(Stage::netsci);
                if (image[1] && image[2]) {
                    // This is an optional device: 10014310 logs a failed addfs
                    // and returns to the boot caller without issuing a mount.
                    report.netsciRegistration = backend->registerNetsci(context.cabinetInterface);
                    report.registeredFilesystems = uint32_t(backend->registeredCount());
                    if (report.netsciRegistration <= 0) {
                        report.trace.push_back("Netsci registration unavailable: " +
                                               std::to_string(report.netsciRegistration));
                        early.write(2, "boot: cannot add netsci filesystem\n");
                    } else {
                        report.message = "Netsci is registered; its cabinet transport mount is not recovered.";
                    }
                } else {
                    report.trace.push_back(image[1] ? "Invalid empty netsci server" : "Netsci disabled by configuration");
                    if (image[1]) early.write(2,"boot: bad netsci server address\n");
                }
                if (report.netsciRegistration <= 0) {
                    enter(Stage::logger);
                    logger = std::make_unique<AvsBootLogger>(log,early,descriptors,mutexes,synchronization,
                                                             tasks,alarms,heap,plan.semaphoreLimit);
                    const auto logHandles = logger->handles();
                    handles.loggerTask = logHandles.task;
                    handles.loggerAlarm = logHandles.delayAlarm;
                    handles.loggerMutex = logHandles.serviceMutex;
                    report.trace.push_back("AVS console logger and buffer dispatcher initialized");
                    enter(Stage::finish);
                    {
                        const uint32_t previous = descriptors.setGroup(1);
                        if (previous != 0) throw std::logic_error("Unexpected initial AVS descriptor group");
                    }
                    report.descriptorGroup = 1;
                    logger->write(3,"boot: finish\n");
                    report.bootLog = logger->flush();
                    report.privateUsedBytes = heap.usage().usedBytes;
                    report.trace.push_back("Offline AVS core startup reached the finish marker");
                    enter(Stage::launcher);
                    report.status = Status::booted;
                    if (!context.launcher) {
                        report.message = "Offline AVS core initialized. No launcher platform was supplied.";
                    } else {
                        systemNetwork->installLauncherTls(heap,context.launcher->makeTls);
                        report.tlsRegistered = systemNetwork->tlsProvider() != nullptr;
                        report.trace.push_back("Launcher registered native TLS in protocol slot 0x102");
                        launcher = std::make_unique<OriginalLauncher>(*backend, environment, *context.launcher,
                                                                     context.backupRoot);
                        enter(Stage::cabinetDefaults);
                        launcher->copyDefaults();
                        report.launcher = launcher->results();
                        report.trace.push_back("Missing cabinet defaults installed: " +
                                               std::to_string(report.launcher.installedDefaults));
                        enter(Stage::ea3Configuration);
                        launcher->loadConfiguration();
                        report.trace.push_back("EA3 and application configuration loaded; software identity verified");
                        // Construct the native counterparts of the module's CRT
                        // globals before the game initializer, not in the scene loop.
                        game = std::make_unique<OriginalGameMain>();
                        enter(Stage::gameIdentity);
                        launcher->initializeIdentity();
                        report.trace.push_back("Original game entry identity applied");
                        enter(Stage::gameNvram);
                        launcher->rebuildNvram();
                        report.launcher = launcher->results();
                        report.trace.push_back("Cabinet files rebuilt: " + std::to_string(report.launcher.rebuiltFiles));
                        if (!report.launcher.rebuildSucceeded)
                            report.trace.push_back("Game NVRAM check reported missing configuration");
                        enter(Stage::gameAps);
                        const bool matched = launcher->checkApsManager();
                        report.launcher = launcher->results();
                        report.privateUsedBytes = heap.usage().usedBytes;
                        if (!matched) {
                            report.message = "Cabinet APS setting missing or requires an unrecovered rewrite.";
                        } else {
                            report.gameInitRan = true;
                            report.trace.push_back("Game entry initialization completed; cabinet APS setting matched");
                            enter(Stage::ea3Policy);
                            auto &root = launcher->prepareOfflineEa3();
                            report.trace.push_back(context.discovery
                                ? "EA3 software fields refreshed; configured service discovery enabled"
                                : "EA3 software fields refreshed; external discovery disabled");
                            enter(Stage::ea3Boot);
                            ea3 = std::make_unique<Ea3Bootstrap>(heap);
                            enter(Stage::ea3Import);
                            ea3->configure(root,environment);
                            report.ea3ConfigReady = true;
                            report.trace.push_back("EA3 43-field configuration imported and validated");
                            if (report.launcher.usedOfflineCabinetDefaults)
                                report.trace.push_back("Offline launcher cabinet defaults applied in memory");
                            enter(Stage::ea3Debug);
                            ea3->loadDebugLists(root);
                            for (size_t i=0;i<3;++i) report.ea3FilterCount += uint32_t(ea3->filterCount(i));
                            enter(Stage::ea3Profile);
                            ea3->publishProfile(environment);
                            report.trace.push_back("EA3 initializers registered; cabinet environment updated");
                            enter(Stage::ea3Time);
                            if (!sntp->waitForInitialScan()) throw Error("EA3 time service stopped before initial scan");
                            report.ea3TimeReady = true;
                            report.trace.push_back("EA3 initial clock scan complete without external adjustment");
                            enter(Stage::ea3Services);
                            ea3->prepareServiceUrl();
                            report.ea3Finalizers = uint32_t(ea3->finalizerCount());
                            report.privateUsedBytes = heap.usage().usedBytes;
                            report.trace.push_back("EA3 service address parsed locally");
                            enter(Stage::ea3Xrpc);
                            // No cabinet network interfaces are authorized in the offline profile.
                            // Do not read identifiers from unrelated host adapters.
                            auto &xrpc = ea3->startXrpc(descriptors,mutexes,[&clock]{return clock.milliseconds(0);});
                            handles.xrpcMutex = xrpc.mutexToken();
                            report.ea3Finalizers = uint32_t(ea3->finalizerCount());
                            enter(Stage::ea3Protocol);
                            xrpc.registerProtocol();
                            enter(Stage::ea3Modules);
                            xrpc.registerModules();
                            report.ea3Modules = uint32_t(xrpc.moduleCount());
                            for (size_t i = 0; i < xrpc.moduleCount(); ++i)
                                report.ea3Methods += uint32_t(xrpc.module(i).count);
                            report.privateUsedBytes = heap.usage().usedBytes;
                            report.trace.push_back("Local XRPC tables registered: " + std::to_string(report.ea3Modules) +
                                                   " modules, " + std::to_string(report.ea3Methods) + " methods");
                            enter(Stage::ea3ServiceList);
                            auto &services = ea3->startServiceList(descriptors,mutexes,synchronization,tasks,alarms,context.discovery);
                            const auto list = services.state();
                            handles.serviceListMutex = list.mutex;
                            handles.serviceListEvent = list.event;
                            handles.serviceListTask = list.task;
                            handles.serviceListAlarm = list.alarm;
                            handles.notifierPool = list.notifyPool;
                            report.serviceListCount = uint32_t(list.records.size());
                            report.serviceRetryMs = list.retryMilliseconds;
                            if (context.discovery)
                                report.trace.push_back("EA3 Service URL supplied by iPad settings; HTTP resolution on transport");
                            else
                                report.trace.push_back("EA3 service-list worker scanned " + std::to_string(report.serviceListCount) +
                                                       " local entries; DNS and outbound requests disabled");
                            if (!list.alarm) report.trace.push_back("EA3 service-list expiry alarm unavailable");
                            if (!context.discovery && report.serviceRetryMs && list.warnOnUnknown)
                                report.trace.push_back("EA3 service address unresolved; offline retry scheduled");
                            enter(Stage::ea3Messages);
                            if (auto *messages = ea3->startMessages(descriptors,mutexes)) {
                                handles.messageMutex = messages->mutexToken();
                                report.trace.push_back("EA3 message double buffer allocated");
                            } else report.trace.push_back("EA3 message double buffer unavailable");
                            enter(Stage::ea3Routes);
                            ea3->prepareRoutes();
                            for (const auto &route : ea3->routes()) if (route) ++report.ea3Routes;
                            report.ea3Finalizers = uint32_t(ea3->finalizerCount());
                            report.privateUsedBytes = heap.usage().usedBytes;
                            enter(Stage::ea3Keepalive);
                            auto &keepalive = ea3->startKeepalive(descriptors,mutexes,synchronization.event(),
                                [&clock]{return clock.milliseconds(0);},
                                [&launcher](AvsArenaSpan span){return launcher->readKeepalive(span);});
                            const auto peers = keepalive.state();
                            handles.keepaliveMutex = peers.mutex;
                            handles.keepaliveEvent = peers.event;
                            report.keepaliveRestored = peers.restored;
                            report.keepalivePeers = uint32_t(peers.peers.size());
                            report.trace.push_back("Raw keepalive transport unavailable offline; probes disabled");
                            report.trace.push_back(peers.restored ? "EA3 keepalive backup restored" :
                                                                    "EA3 keepalive backup unavailable; using defaults");
                            if (peers.peers.size() != 3) report.trace.push_back("EA3 keepalive peer registration incomplete");
                            enter(Stage::ea3Session);
                            const auto session = ea3->startSession(root,descriptors,mutexes,synchronization.event(),tasks).handles();
                            handles.sessionMutex = session.mutex;
                            handles.sessionWake = session.wake;
                            handles.sessionCompletion = session.completion;
                            handles.sessionTask = session.task;
                            report.trace.push_back("EA3 session worker entered with no player session");
                            enter(Stage::ea3Options);
                            ea3->configureOptions();
                            enter(Stage::ea3Metadata);
                            ea3->startServices(descriptors,mutexes,environment);
                            handles.servicesMutex = ea3->clientSetup().servicesMutex();
                            enter(Stage::ea3Facility);
                            ea3->startFacility(descriptors,mutexes);
                            handles.facilityMutex = ea3->clientSetup().facilityMutex();
                            enter(Stage::ea3ClientInput);
                            ea3->prepareClient();
                            report.ea3Finalizers = uint32_t(ea3->finalizerCount());
                            report.privateUsedBytes = heap.usage().usedBytes;
                            report.trace.push_back("EA3 service metadata, facility and client arguments prepared");
                            enter(Stage::ea3Client);
                            auto &client = ea3->startPrimary(descriptors,mutexes,synchronization.event(),tasks,
                                [&clock]{ return clock.milliseconds(0); },[&](Ea3PrimaryClient::Part part) {
                                    enter(part == Ea3PrimaryClient::Part::xrpc ? Stage::ea3ClientWorker : Stage::ea3CoreMachines);
                                });
                            const auto primary = client.state();
                            if (!primary.workerEntered) throw Error("EA3 XRPC worker stopped during startup");
                            handles.clientEvent = primary.event;
                            handles.clientWorker = primary.worker;
                            handles.clientWake = primary.wake;
                            handles.clientCompletion = primary.completion;
                            handles.clientRpcMutex = primary.rpcMutex;
                            handles.clientCoreMutex = primary.coreMutex;
                            handles.clientEventMutex = primary.eventMutex;
                            report.clientMachines = primary.machineCount;
                            report.clientOperationMask = primary.operationMask;
                            report.clientBufferBytes = primary.bufferCapacity;
                            report.ea3Finalizers = uint32_t(ea3->finalizerCount());
                            report.trace.push_back("Primary EA3 client allocated: " + std::to_string(primary.machineCount) +
                                " machines, two " + std::to_string(primary.bufferCapacity) + "-byte buffers; XRPC task idle");
                            enter(Stage::ea3OptionalModules);
                            ea3->registerOptionalModules();
                            for (size_t i = report.ea3Modules; i < xrpc.moduleCount(); ++i)
                                report.ea3Methods += uint32_t(xrpc.module(i).count);
                            report.ea3Modules = uint32_t(xrpc.moduleCount());
                            report.privateUsedBytes = heap.usage().usedBytes;
                            report.trace.push_back("Configured XRPC tables: " + std::to_string(report.ea3Modules) +
                                " modules, " + std::to_string(report.ea3Methods) + " methods; no service invocation");
                            enter(Stage::ea3Pos);
                            auto &pos = ea3->preparePos(descriptors,mutexes,root,
                                [&launcher](AvsArenaSpan span){ return launcher->readCoinOptions(span); },
                                [&](Ea3Pos::Part part) {
                                    switch (part) {
                                    case Ea3Pos::Part::configuration: enter(Stage::ea3PosConfiguration); break;
                                    case Ea3Pos::Part::options: enter(Stage::ea3PosOptions); break;
                                    case Ea3Pos::Part::rules: enter(Stage::ea3PosRules); break;
                                    }
                                });
                            handles.posMutex = pos.mutexToken();
                            report.posConfigBytes = pos.configStat().arenaBytes;
                            report.posRules = uint32_t(pos.rules().size());
                            report.posNames = uint32_t(client.eventNameCount());
                            report.privateUsedBytes = heap.usage().usedBytes;
                            report.trace.push_back("EA3 POS configuration: " + std::to_string(report.posConfigBytes) +
                                " bytes, " + std::to_string(report.posRules) + " rules, " +
                                std::to_string(report.posNames) + " registered event names");
                            if (pos.unregisteredNames()) report.trace.push_back("Some POS event names could not be registered");
                            enter(Stage::ea3Bookkeeping);
                            // Cabinet configuration access does not authorize replacing
                            // operational accounting records. Reads use the mounted originals;
                            // a write request fails visibly without creating a shadow file.
                            Ea3Bookkeeping::IO io;
                            io.read = [&launcher](unsigned bank){return launcher->readBookkeeping(bank);};
                            io.writeError = [this](unsigned bank){bookkeepingWriteFailures.fetch_or(1u<<bank);};
                            auto &books = ea3->startBookkeeping(descriptors,mutexes,synchronization.event(),tasks,
                                [&clock]{return clock.milliseconds(0);},std::move(io));
                            if (!books.waitForPass(1,5000)) throw Error("EA3 bookkeeping task failed on first pass");
                            const auto accounting = books.state();
                            handles.bookkeepingMutex = accounting.mutex;
                            handles.bookkeepingEvent = accounting.event;
                            handles.bookkeepingTask = accounting.task;
                            report.bookkeepingLoaded = accounting.loadedMask;
                            report.bookkeepingInvalid = accounting.invalidMask;
                            report.bookkeepingWriteFailures = bookkeepingWriteFailures.load();
                            report.ea3Finalizers = uint32_t(ea3->finalizerCount());
                            report.privateUsedBytes = heap.usage().usedBytes;
                            report.trace.push_back(accounting.loadedMask == 7 ? "All three cabinet bookkeeping records loaded" :
                                "Missing or invalid cabinet bookkeeping records use initial values");
                            report.trace.push_back("Bookkeeping is read-only; requested accounting writes cannot be saved");
                            if (accounting.failures) report.trace.push_back("A bookkeeping write was declined; original files are unchanged");
                            enter(Stage::ea3Share);
                            auto &share = ea3->startShare(descriptors,mutexes,synchronization.event(),tasks,
                                alarms,backend->registry(),root,environment,
                                [&launcher](std::string_view path){return launcher->readShareConfig(path);},
                                [&clock](unsigned index){return clock.milliseconds(index);},
                                [this](uint32_t count){shareWriteFailures.fetch_add(count);},
                                [&](Ea3Share::Part part) {
                                    switch (part) {
                                    case Ea3Share::Part::config: enter(Stage::ea3ShareConfiguration); break;
                                    case Ea3Share::Part::directory: enter(Stage::ea3ShareDirectory); break;
                                    case Ea3Share::Part::entries: enter(Stage::ea3ShareEntries); break;
                                    case Ea3Share::Part::files: enter(Stage::ea3ShareFiles); break;
                                    case Ea3Share::Part::control: enter(Stage::ea3ShareControl); break;
                                    case Ea3Share::Part::commands: enter(Stage::ea3ShareCommands); break;
                                    case Ea3Share::Part::server: enter(Stage::ea3ShareServer); break;
                                    }
                                });
                            share.startPeers(network,*systemNetwork,synchronization,plan.semaphoreLimit,
                                [this] {
                                    std::unique_lock<std::mutex> guard(mutex);
                                    return !wake.wait_for(guard,std::chrono::seconds(1),[&]{return stopping;});
                                }, [&](Ea3Share::PeerPart part) {
                                    switch (part) {
                                    case Ea3Share::PeerPart::listener: enter(Stage::ea3ShareListener); break;
                                    case Ea3Share::PeerPart::selection: enter(Stage::ea3ShareCircle); break;
                                    case Ea3Share::PeerPart::configuration: enter(Stage::ea3ShareCircleConfig); break;
                                    case Ea3Share::PeerPart::interfaceQuery: enter(Stage::ea3ShareInterface); break;
                                    }
                                });
                            const auto cache = share.state();
                            const auto &cfg = share.config();
                            handles.shareMutex = cache.mutex;
                            handles.shareEntryMutex = cache.entryMutex;
                            handles.shareEntryPool = cache.entryPool;
                            handles.shareAlarm = cache.alarm;
                            handles.shareCommandMutex = cache.commandMutex;
                            handles.shareCommandPool = cache.commandPool;
                            handles.shareEvent = cache.event;
                            handles.shareTask = cache.task;
                            report.shareConfigLoaded = cfg.loaded;
                            report.shareFinalizers = cache.finalizers;
                            report.shareEntryCapacity = cfg.word(8);
                            report.shareCommandCapacity = cfg.word(10);
                            report.shareDirectoryOpened = share.files().opened;
                            report.shareFiles = share.files().files;
                            report.shareBytes = share.files().bytes;
                            report.shareWriteFailures = shareWriteFailures.load();
                            report.privateUsedBytes = heap.usage().usedBytes;
                            report.trace.push_back(cfg.loaded ? "EA3 share configuration loaded from mounted file" :
                                "EA3 share property unavailable; original map defaults applied");
                            if (cfg.badDebug) report.trace.push_back("Invalid EA3 cache debug settings ignored");
                            report.trace.push_back("EA3 cache: " + std::to_string(report.shareEntryCapacity) +
                                " entries, " + std::to_string(report.shareCommandCapacity) +
                                " command slots; 100 ms alarm and idle command task started");
                            report.trace.push_back(report.shareDirectoryOpened ?
                                "Read-only cache scan: " + std::to_string(report.shareFiles) + " files, " +
                                std::to_string(report.shareBytes) + " payload bytes" :
                                "Cache directory unavailable; no files loaded");
                            report.trace.push_back("Cache maintenance unavailable on read-only mount; no files changed");
                            handles.shareSocket = cache.listener.socket;
                            handles.shareListenerTask = cache.listener.task;
                            handles.shareAllowMutex = cache.circle.allowMutex;
                            handles.shareCommMutex = cache.circle.commMutex;
                            report.shareBindCalls = cache.listener.bindCalls;
                            report.shareOptionFailures = cache.listener.optionFailures;
                            report.shareListening = cache.listener.listening;
                            report.shareCircleWorkBytes = cache.circle.workBytes;
                            report.shareInterfaceUnavailable = cache.circle.failure == Ea3ShareCircle::Failure::interfaceUnavailable;
                            if (cache.listener.failed) throw Error("EA3 cache listener task failed");
                            report.trace.push_back(!cfg.image[202] ? "EA3 cache listener disabled by configuration" :
                                report.shareListening ? "EA3 cache listener restricted to loopback; no peers authorized" :
                                "EA3 cache listen failed; original task continues with backoff");
                            if (report.shareOptionFailures) report.trace.push_back("An EA3 cache socket option was unavailable");
                            report.trace.push_back(report.shareInterfaceUnavailable ?
                                "EA3 discovery interface unavailable offline; original local fallback selected" :
                                "EA3 circle creation failed before interface selection; using local fallback");
                            enter(Stage::ea3SharePackages);
                            auto &packages = ea3->finishShare(synchronization.event(),[&clock]{return clock.milliseconds(1);},
                                [&](Ea3Packages::Part part) {
                                    switch (part) {
                                    case Ea3Packages::Part::buffers: enter(Stage::ea3PackageBuffers); break;
                                    case Ea3Packages::Part::machine: enter(Stage::ea3PackageMachine); break;
                                    case Ea3Packages::Part::listTask: enter(Stage::ea3PackageListTask); break;
                                    case Ea3Packages::Part::downloadTask: enter(Stage::ea3PackageDownloadTask); break;
                                    case Ea3Packages::Part::fix: enter(Stage::ea3ShareFix); break;
                                    }
                                });
                            const auto package = packages.state();
                            handles.packageListPool = package.listPool;
                            handles.packageFilePool = package.filePool;
                            handles.packageMutex = package.descriptorMutex;
                            handles.packageSwapMutex = package.swapMutex;
                            handles.packageEvent = package.event;
                            handles.packageListTask = package.listTask;
                            handles.packageDownloadTask = package.downloadTask;
                            report.packageWaiting = package.waiting;
                            report.packageUnavailableWorkers = package.unavailableWorkers;
                            report.shareFinalizers = share.state().finalizers;
                            report.ea3Finalizers = uint32_t(ea3->finalizerCount());
                            for (size_t i = report.ea3Modules; i < xrpc.moduleCount(); ++i)
                                report.ea3Methods += uint32_t(xrpc.module(i).count);
                            report.ea3Modules = uint32_t(xrpc.moduleCount());
                            report.privateUsedBytes = heap.usage().usedBytes;
                            report.trace.push_back("EA3 download status registered; share finalizer fixed with " +
                                std::to_string(report.shareFinalizers) + " callbacks");
                            if (package.unavailableWorkers) report.trace.push_back("A package task returned early: memory unavailable");
                            else if (package.waiting) report.trace.push_back("Package list task waiting for service; no download or progress upload");
                            enter(Stage::ea3Coin);
                            auto &coin = ea3->startEacoin(descriptors,mutexes,synchronization.event(),tasks,root,
                                [&launcher](AvsArenaSpan span){ return launcher->readEacoinOptions(span); },
                                [&](Ea3Eacoin::Part part) {
                                    switch (part) {
                                    case Ea3Eacoin::Part::module: enter(Stage::ea3CoinModule); break;
                                    case Ea3Eacoin::Part::configuration: enter(Stage::ea3CoinConfiguration); break;
                                    case Ea3Eacoin::Part::slots: enter(Stage::ea3CoinSlots); break;
                                    case Ea3Eacoin::Part::options: enter(Stage::ea3CoinOptions); break;
                                    case Ea3Eacoin::Part::rules: enter(Stage::ea3CoinRules); break;
                                    case Ea3Eacoin::Part::task: enter(Stage::ea3CoinTask); break;
                                    }
                                });
                            const auto payment = coin.state();
                            handles.eacoinMutex = payment.mutex;
                            handles.eacoinEvent = payment.event;
                            handles.eacoinTask = payment.task;
                            report.eacoinEnabled = payment.enabled;
                            report.eacoinOptions = payment.optionsLoaded;
                            report.eacoinWaiting = payment.waiting;
                            report.eacoinTracking = client.eacoinTrackingRequested();
                            report.eacoinConfigBytes = payment.configurationBytes;
                            report.eacoinSlots = payment.slotCount;
                            report.eacoinRules = uint32_t(coin.rules().size());
                            report.eacoinNames = uint32_t(client.eventNameCount()) - report.posNames;
                            report.ea3Finalizers = uint32_t(ea3->finalizerCount());
                            for (size_t i = report.ea3Modules; i < xrpc.moduleCount(); ++i)
                                report.ea3Methods += uint32_t(xrpc.module(i).count);
                            report.ea3Modules = uint32_t(xrpc.moduleCount());
                            report.privateUsedBytes = heap.usage().usedBytes;
                            if (payment.enabled) {
                                report.trace.push_back("EA3 eacoin: " + std::to_string(report.eacoinConfigBytes) +
                                    " bytes, " + std::to_string(report.eacoinSlots) + " virtual slot records, " +
                                    std::to_string(report.eacoinRules) + " rules, " + std::to_string(report.eacoinNames) +
                                    " additional event names");
                                if (!payment.optionsLoaded) report.trace.push_back("EA3 eacoin options unavailable; no rules loaded");
                                if (payment.registrationFailures) report.trace.push_back("An EA3 eacoin event name was not registered");
                                if (payment.waiting) report.trace.push_back("EA3 eacoin waiting for service; no transaction submitted");
                            } else report.trace.push_back("EA3 eacoin disabled by configuration");
                            enter(Stage::ea3Traceroute);
                            const auto diagnostics = ea3->startDiagnostics(descriptors,mutexes,network,*systemNetwork,tasks,
                                [&clock]{return clock.milliseconds(1);},[&](Ea3Diagnostics::Part part) {
                                    switch (part) {
                                    case Ea3Diagnostics::Part::icmp: enter(Stage::ea3Icmp); break;
                                    case Ea3Diagnostics::Part::udp: enter(Stage::ea3Udp); break;
                                    case Ea3Diagnostics::Part::task: enter(Stage::ea3DiagnosticTask); break;
                                    }
                                }).state();
                            handles.diagnosticsIcmp = diagnostics.icmp;
                            handles.diagnosticsUdp = diagnostics.udp;
                            handles.diagnosticsMutex = diagnostics.mutex;
                            handles.diagnosticsTask = diagnostics.task;
                            report.diagnosticsWaiting = diagnostics.entered && !diagnostics.servicePresent;
                            for (size_t i = report.ea3Modules; i < xrpc.moduleCount(); ++i)
                                report.ea3Methods += uint32_t(xrpc.module(i).count);
                            report.ea3Modules = uint32_t(xrpc.moduleCount());
                            report.trace.push_back(report.diagnosticsWaiting ?
                                "EA3 diagnostics waiting for service; no probe traffic" :
                                "EA3 diagnostic service present; active probes unavailable offline");
                            enter(Stage::ea3Status);
                            const auto status = ea3->startStatus(descriptors,mutexes,tasks).state();
                            handles.statusMutex = status.mutex;
                            handles.statusTask = status.task;
                            handles.statusServer = status.server;
                            report.statusPending = status.pending;
                            report.serviceBootPhase = status.boot.phase;
                            report.serviceBootCode = status.boot.code;
                            report.ea3Finalizers = uint32_t(ea3->finalizerCount());
                            report.privateUsedBytes = heap.usage().usedBytes;
                            report.trace.push_back(status.pending>=0 ?
                                "EA3 status waiting for machine selector " + std::to_string(status.pending) :
                                "EA3 status initialized from primary machine notices");
                            enter(Stage::ea3Clients);
                            auto &clients = ea3->startClients(descriptors,mutexes,[&](Ea3SecondaryClients::Part part) {
                                enter(part==Ea3SecondaryClients::Part::pos ? Stage::ea3SecondaryPos : Stage::ea3SecondaryPackages);
                            });
                            report.secondaryClients = clients.count();
                            report.ea3Finalizers = uint32_t(ea3->finalizerCount());
                            report.privateUsedBytes = heap.usage().usedBytes;
                            report.trace.push_back("EA3 secondary client workspaces: " +
                                std::to_string(report.secondaryClients) + "; primary owner retained");
                            enter(Stage::ea3Start);
                            auto &eventLoop = ea3->startDispatch(tasks,[&clock]{return clock.milliseconds(0);},
                                [&]{enter(Stage::ea3RegisterPrimary);});
                            const auto active = eventLoop.state();
                            handles.primaryEventTask = active.task;
                            report.primaryDispatches = active.dispatches;
                            report.primaryGroup = active.group;
                            report.serviceAdmission = active.admission;
                            report.trace.push_back("Primary EA3 event task admitted; first services.get attempted");
                            if (context.discovery) {
                                checkCancellation();
                                report.discoverySummary = active.discoverySummary;
                                report.trackerSubmissionUnavailable = active.trackerSubmissionUnavailable;
                                report.trackerSummary = active.trackerSummary();
                                if (!active.discoverySummary.empty())
                                    report.trace.push_back("Configured services.get: " + active.discoverySummary);
                                if (active.discovered) {
                                    report.serviceListCount = uint32_t(services.state().records.size());
                                    report.trace.push_back("EA3 service table entries including bootstrap: " +
                                        std::to_string(report.serviceListCount));
                                }
                                if (active.trackerSubmissionUnavailable)
                                    report.trace.push_back("EA3 pcbtracker.alive: " + report.trackerSummary +
                                                           " No cabinet registration sent.");
                                else if (!report.trackerSummary.empty())
                                    report.trace.push_back("EA3 cabinet session: "+report.trackerSummary);
                            }
                            if (active.boundary != Ea3EventLoop::Boundary::none) {
                                enter(Stage::ea3ServiceRequest);
                                report.message = "EA3 request encoding is unavailable for a resolved endpoint. No request was sent.";
                            } else {
                                if (active.admission && *active.admission < 0)
                                    report.trace.push_back("services.get rejected before submission: " +
                                        std::to_string(*active.admission) + "; no network response");
                                enter(Stage::ea3Watchers);
                                ea3->registerWatchers(*sntp);
                                report.ea3Watchers = services.state().watchers;
                                report.trace.push_back("EA3 service notifiers registered: " + std::to_string(report.ea3Watchers));
                                enter(Stage::ea3Fix);
                                ea3->finishBoot();
                                report.ea3BootReturned = ea3->bootReturned();
                                report.ea3Finalizers = uint32_t(ea3->finalizerCount());
                                report.privateUsedBytes = heap.usage().usedBytes;
                                report.trace.push_back(active.discovered
                                    ? "EA3 boot returned with a service list; no authenticated cabinet session"
                                    : "Offline EA3 boot returned; no service connection established");
                                launcher->releaseBootDocuments();
                                enter(Stage::gameMain);
                                if (!context.game.delay) context.game.delay = [this](uint32_t ms) {
                                    std::unique_lock<std::mutex> guard(mutex);
                                    return !wake.wait_for(guard,std::chrono::milliseconds(ms),[&]{return stopping;});
                                };
                                const auto outcome = game->enter(launcher->identity(),std::move(context.game),
                                    [&](OriginalGameMain::Part part) {
                                        switch (part) {
                                        case OriginalGameMain::Part::wrapper: enter(Stage::gameWrapper); break;
                                        case OriginalGameMain::Part::construct: enter(Stage::gameConstruct); break;
                                        case OriginalGameMain::Part::initialize: enter(Stage::gameInitialize); break;
                                        case OriginalGameMain::Part::seed: enter(Stage::gameSeed); break;
                                        case OriginalGameMain::Part::delay: enter(Stage::gameDelay); break;
                                        case OriginalGameMain::Part::window: enter(Stage::gameWindow); break;
                                        case OriginalGameMain::Part::device: enter(Stage::gameDevice); break;
                                        case OriginalGameMain::Part::present: enter(Stage::gamePresent); break;
                                        case OriginalGameMain::Part::targets: enter(Stage::gameTargets); break;
                                        case OriginalGameMain::Part::bind: enter(Stage::gameBind); break;
                                        case OriginalGameMain::Part::paths: enter(Stage::gamePaths); break;
                                        case OriginalGameMain::Part::gameBoot: enter(Stage::gameBoot); break;
                                        case OriginalGameMain::Part::data: enter(Stage::gameData); break;
                                        }
                                    });
                                report.game = game->state();
                                const auto service = ea3->statusSnapshot();
                                report.statusPending = service.pending;
                                report.serviceBootPhase = service.boot.phase;
                                report.serviceBootCode = service.boot.code;
                                report.trace.push_back("Game main constructed CApp; region " + std::to_string(report.game.region) +
                                                       "; two random streams initialized");
                                if (report.serviceBootCode)
                                    report.trace.push_back("EA3 service status: " + std::to_string(report.serviceBootCode));
                                if (outcome == OriginalGameMain::Outcome::returned) {
                                    throw Error("Game window or device initialization failed; original return " +
                                                std::to_string(*report.game.returnCode));
                                } else if (outcome == OriginalGameMain::Outcome::missingDisplay) {
                                    report.message = "Game main needs a native window adapter.";
                                } else {
                                    report.trace.push_back("Game display initialized: 768 x 1360, two render targets and first clear");
                                    report.trace.push_back("Application window, module search path and default allocator bound");
                                    if (!context.gameTables) throw Error("Game data tables are missing");
                                    auto tables = context.gameTables();
                                    context.gameTables = {};
                                    OriginalCabinet::Services cabinet;
                                    cabinet.read = [&](auto key) {
                                        checkCancellation();
                                        return launcher->readGameRecord(key);
                                    };
                                    cabinet.book = [&](auto cmd,uint32_t a,uint32_t b){books.command(cmd,a,b);};
                                    cabinet.clock = [&clock]{return clock.milliseconds(1);};
                                    cabinet.gmtOffset = clock.current().gmt;
                                    cabinet.calendar = [&]{return ea3->clientSetup().facilityCalendar();};
                                    cabinet.writeOptions = [&](auto prices){
                                        checkCancellation();
                                        return launcher->writeGameOptions(prices);
                                    };
                                    cabinet.reloadOptions = [&]{
                                        return coin.reloadOptions(client,[&](AvsArenaSpan span){
                                            return launcher->readEacoinOptions(span);
                                        });
                                    };
                                    game->prepareGameData(tables, cabinet.clock,
                                        [&]{return ea3->clientSetup().facilityString("location/id",9);},
                                        [&](OriginalGameData::Kind k) {
                                            static constexpr Stage stages[] = {
                                                Stage::gameCommon, Stage::gamePhase, Stage::gameStageResult,
                                                Stage::gameAccount, Stage::gameItems, Stage::gameAnnouncements,
                                                Stage::gamePlayerInfo, Stage::gamePlayerConfig, Stage::gameMusicInfo,
                                                Stage::gameMusicRecord, Stage::gameCabinetSettings,
                                                Stage::gameCabinetLog,
                                                Stage::gameHitChart, Stage::gameShopScores, Stage::gameShopDaily,
                                                Stage::gameItemShop, Stage::gameClassCheck, Stage::gamePlayerParam,
                                                Stage::gameEpisode, Stage::gameContinue, Stage::gameTopRanker,
                                                Stage::gameRivalScore, Stage::gameLoginBonus, Stage::gameMyList,
                                                Stage::gameShareBox, Stage::gameRivalRanking, Stage::gameRankPoints,
                                                Stage::gameJustCollection, Stage::gameCharaCard, Stage::gameQuest,
                                                Stage::gamePickUpFriend, Stage::gameGhost, Stage::gameGeneralEvent};
                                            static_assert(std::size(stages)==OriginalGameData::count);
                                            enter(stages[size_t(k)]);
                                        },&cabinet,[&](OriginalGameData::Auxiliary k){
                                            static constexpr Stage stages[]={Stage::gameAuxFirst,Stage::gameAuxTree,
                                                Stage::gameAuxThird,Stage::gameAuxFourth};
                                            static_assert(std::size(stages)==size_t(OriginalGameData::Auxiliary::count));
                                            enter(stages[size_t(k)]);
                                        });
                                    report.game = game->state();
                                    const auto &data = report.game.data;
                                    report.trace.push_back("Game data: " + std::to_string(data.owners) +
                                        " owners, " + std::to_string(data.initialized) + " initialized, " +
                                        std::to_string(data.bytes) + " bytes");
                                    report.trace.push_back("Items: " + std::to_string(data.itemCount) +
                                        "; initial chart state 2: " + std::to_string(data.availableCharts));
                                    const auto &settings=data.cabinet;
                                    report.trace.push_back("Cabinet settings: loaded mask " + std::to_string(settings.loaded) +
                                        "; invalid mask " + std::to_string(settings.invalid));
                                    report.trace.push_back(settings.written ? "Cabinet eacoin options replaced" :
                                        (settings.writeAttempted ? "Cabinet eacoin write declined (read-only)" :
                                         "Cabinet option document creation failed"));
                                    report.eacoinOptions=coin.state().optionsLoaded;
                                    report.eacoinRules=uint32_t(coin.rules().size());
                                    report.eacoinNames=uint32_t(client.eventNameCount())-report.posNames;
                                    report.trace.push_back(!report.eacoinEnabled ? "EA3 option reload unavailable (disabled)" :
                                        (report.eacoinOptions ? "EA3 eacoin options reloaded from mounted file" :
                                         "EA3 eacoin options unavailable after reload"));
                                    report.trace.push_back(settings.playLogLoaded ? "Cabinet play log loaded in memory" :
                                        "Cabinet play log unavailable; history write declined");
                                    report.trace.push_back("Hit chart rows: " + std::to_string(data.hitChartRows) +
                                        "; auxiliary owners: " + std::to_string(data.auxiliaries));
                                    // 10065320 attempts a diagnostic write. Operational log
                                    // files in the cabinet are never created or replaced.
                                    report.trace.push_back("Cabinet memory log writes declined; milestones kept in memory");
                                    const auto storage = game->startStorage(*backend,[&](OriginalGameMain::StorageStep step){
                                        switch(step){
                                        case OriginalGameMain::StorageStep::fileCache:
                                            report.trace.push_back("[00]Boot/GameData");enter(Stage::gameFileCache);break;
                                        case OriginalGameMain::StorageStep::mount:
                                            report.trace.push_back("[01]Boot/FileCache");enter(Stage::gameMount);break;
                                        case OriginalGameMain::StorageStep::network:
                                            report.trace.push_back("[02]Boot/mount");enter(Stage::gameNetwork);break;
                                        }
                                    });
                                    report.game=game->state();
                                    if(storage==OriginalGameMain::Outcome::returned)
                                        throw Error("Game drive mount failed; original return " + std::to_string(*report.game.returnCode));
                                    report.registeredFilesystems=uint32_t(backend->registeredCount());
                                    report.mountedFilesystems=uint32_t(filesystem.registry().mountedCount());
                                    handles.gameRamfs=backend->descriptor("ramfs");
                                    handles.gameDrive=uint32_t(report.game.driveResult);
                                    if(report.game.fileCacheResult<=0)
                                        report.trace.push_back("Game ramfs registration failed: " + std::to_string(report.game.fileCacheResult));
                                    report.trace.push_back("Game drive mounted at /e_drive");
                                    OriginalGameNetwork::Inputs gameInputs;
                                    gameInputs.driver=OriginalGameNetwork::loopback(descriptors,network,*systemNetwork,heap);
                                    if (context.readGameInterface)
                                        context.gameInterfaces = context.readGameInterface();
                                    gameInputs.interfaces=[&](unsigned selector,AvsArenaSpan span){
                                        if (selector == 10) {
                                            if (context.readGameInterface)
                                                context.gameInterfaces = context.readGameInterface();
                                            return int32_t(context.gameInterfaces.count);
                                        }
                                        return context.gameInterfaces.read(selector,span);
                                    };
                                    gameInputs.facility=[&](unsigned selector,const char *path){
                                        return ea3->clientSetup().facilityNumber(selector,path);
                                    };
                                    // Do not set the game service enable or start flags from
                                    // the HTTP result. Those belong to 1005C390 and 100A2270.
                                    gameInputs.createRpc=[&] {
                                        return std::make_unique<OriginalGameXrpc>(OriginalGameXrpc::Context{
                                            descriptors,mutexes,synchronization.event(),tasks,heap,xrpc});
                                    };
                                    gameInputs.service.read=[&](unsigned ordinal) {
                                        const auto snapshot=ea3->statusSnapshot();
                                        uint32_t peerStatus=0;
                                        if (ordinal==12 && snapshot.boot.phase>1 && !snapshot.boot.code) {
                                            for (const auto &peer : keepalive.state().peers)
                                                if (peer.token && peer.token==snapshot.server)
                                                    peerStatus=peer.status;
                                        }
                                        const auto reply=Ea3ServiceStatus::gamePoll(ordinal,snapshot,peerStatus);
                                        return OriginalGameNetwork::ServiceReply{reply.phase,reply.code,reply.detail};
                                    };
                                    const auto networkResult=game->startNetwork(std::move(gameInputs),[&](OriginalGameNetwork::Part part){
                                        static constexpr Stage stages[]={Stage::gameNetworkConstruct,Stage::gameNetworkReset,
                                            Stage::gameReceive,Stage::gameDatagram,Stage::gameStream,Stage::gameLocalAddress,
                                            Stage::gameStreamTable,Stage::gameDatagramTable,Stage::gamePublish,
                                            Stage::gameEndpoint,Stage::gameForward};
                                        static_assert(std::size(stages)==size_t(OriginalGameNetwork::Part::forwarding)+1);
                                        enter(stages[size_t(part)]);
                                    });
                                    report.game=game->state();
                                    if(networkResult==OriginalGameMain::Outcome::returned)
                                        throw Error("Game network owner allocation failed; original return 1104");
                                    const auto &gameNet=report.game.network;
                                    report.trace.push_back("Game network: " + std::to_string(gameNet.receiveLists) +
                                        " receive lists, " + std::to_string(gameNet.streamBindings) + " stream and " +
                                        std::to_string(gameNet.datagramBindings) + " datagram bindings");
                                    if(!gameNet.pairReady){
                                        static constexpr const char *failures[]={"none","UDP creation","UDP bind",
                                            "UDP option","TCP creation","TCP option","TCP bind","TCP listen",
                                            "local interface query","subnet mask query"};
                                        static_assert(std::size(failures)==size_t(OriginalGameNetwork::Failure::subnetMask)+1);
                                        report.trace.push_back(std::string("Game socket pair stopped at ")+
                                            failures[size_t(gameNet.pairFailure)]+"; sockets released");
                                    }
                                    if (gameNet.pairReady)
                                        report.trace.push_back("Game IPv4 address and subnet mask available; local socket pair retained");
                                    report.trace.push_back(gameNet.initialized ? "Game interface selected; no session established" :
                                        "No game interface available; network initializer returned false");
                                    report.trace.push_back("[03]Boot/NetworkSystem");
                                    game->startBm2d(descriptors,mutexes,[&](std::string_view line){logger->write(3,line);},
                                        [&](OriginalBm2d::Part part){
                                            static constexpr Stage stages[]={
                                                Stage::gameBmAllocator, Stage::gameBmBoot, Stage::gameAfpMemory,
                                                Stage::gameAfpBoot, Stage::gameAfpStreams, Stage::gameAfpuMemory,
                                                Stage::gameAfpuBoot, Stage::gameRenderBinding, Stage::gameViewport,
                                                Stage::gameEffects, Stage::gameRenderCapacity, Stage::gameBmResources,
                                                Stage::gameBmSlots, Stage::gameBmCapabilities, Stage::gameBmReset,
                                                Stage::gameBmSprites, Stage::gameBmLayers, Stage::gameBmNames,
                                                Stage::gameBmDraw};
                                            static_assert(std::size(stages)==size_t(OriginalBm2d::Part::drawBuffers)+1);
                                            enter(stages[size_t(part)]);
                                        });
                                    report.game=game->state();
                                    const auto &graphics=report.game.graphics;
                                    report.trace.push_back("AFP streams: "+std::to_string(graphics.streams)+
                                        "; AFPU render capacity: "+std::to_string(graphics.renderCapacity));
                                    report.trace.push_back("BM2D effects: "+std::to_string(graphics.effects)+
                                        "; sprites: "+std::to_string(graphics.sprites)+"; layers: "+std::to_string(graphics.layers));
                                    report.trace.push_back("[04]Boot/BM2D");
                                    report.trace.push_back("[05]Boot/");
                                    game->startResidents(tables,*backend,tasks,[&](OriginalResident::Part part){
                                        switch(part){
                                        case OriginalResident::Part::list: enter(Stage::gamePostBm); break;
                                        case OriginalResident::Part::firstGroup:
                                            report.trace.push_back("[06]Boot");
                                            enter(Stage::gameResidentFirst); break;
                                        case OriginalResident::Part::secondGroup: enter(Stage::gameResidentSecond); break;
                                        }
                                    },checkCancellation);
                                    report.game=game->state();
                                    report.mountedFilesystems=uint32_t(filesystem.registry().mountedCount());
                                    const auto &res=report.game.resident;
                                    report.trace.push_back("Resident packages: "+std::to_string(res.packages)+
                                        "; sheets: "+std::to_string(res.sheets)+"; images: "+std::to_string(res.images));
                                    report.trace.push_back("Resident streams: "+std::to_string(res.streams)+
                                        "; geometry: "+std::to_string(res.geometry)+"; root frames: "+std::to_string(res.rootFrames));
                                    if(res.error) report.trace.push_back("Resident file error at table row "+
                                        std::to_string(res.firstFailedIndex)+"; status: "+std::to_string(res.status));
                                    report.trace.push_back("[07]Boot/ResidentFile");
                                    game->startSound(tables.sounds,filesystem.registry(),tasks,std::move(context.sound),
                                        [&](OriginalSystemSound::Part part){
                                            static constexpr Stage stages[]={Stage::gameSound, Stage::gameSoundConstruct,
                                                Stage::gameSoundDevice, Stage::gameSoundMixer, Stage::gameSoundMaster,
                                                Stage::gameSoundTask, Stage::gameSoundSelection, Stage::gameSoundPath,
                                                Stage::gameSoundTable, Stage::gameSoundFirst, Stage::gameSoundBank,
                                                Stage::gameSoundReset};
                                            static_assert(std::size(stages)==size_t(OriginalSystemSound::Part::reset)+1);
                                            enter(stages[size_t(part)]);
                                        },checkCancellation);
                                    report.game=game->state();
                                    const auto &audio=report.game.sound;
                                    report.trace.push_back("System sound: "+std::to_string(audio.loaded)+" SD9 clips, "+
                                        std::to_string(audio.voicePairs)+" voice pairs, "+std::to_string(audio.decodedFrames)+" frames");
                                    report.trace.push_back("Cabinet hardware mixer unavailable; device volume unchanged");
                                    if(!audio.returned) report.trace.push_back("System sound task admission failed");
                                    else if(audio.tableResult) report.trace.push_back("System sound table unavailable");
                                    else if(audio.firstResult || audio.bankResult) report.trace.push_back(
                                        "System sound load failed at slot "+std::to_string(audio.firstFailed));
                                    // 1016A3FF does not branch on AL. Record a failed inner operation
                                    // separately from reaching the caller's next boot milestone.
                                    report.trace.push_back("[08]Boot/SystemSound");
                                    const bool filtered=game->loadWordFilter(filesystem.registry(),tables.wordRemovals,
                                        [&](OriginalWordFilter::Part part){
                                            switch(part){
                                            case OriginalWordFilter::Part::open: enter(Stage::gameTaboo); break;
                                            case OriginalWordFilter::Part::parse: enter(Stage::gameWordParse); break;
                                            case OriginalWordFilter::Part::append: enter(Stage::gameWordAppend); break;
                                            }
                                        });
                                    report.game=game->state();
                                    const auto &filter=report.game.filter;
                                    uint32_t words=0;
                                    for(size_t i=0;i<6;++i) words+=filter.counts[i];
                                    if(filtered) report.trace.push_back("Word filter: "+std::to_string(words)+
                                        " entries, "+std::to_string(filter.counts[6])+" removal strings");
                                    else report.trace.push_back("Word filter load failed; result: "+
                                        std::to_string(unsigned(filter.result)));
                                    // 1016A427 reports the caller milestone even when AL was zero.
                                    report.trace.push_back("[09]Boot/Taboo");
                                    game->startFonts(tables.fonts,filesystem.registry(),std::move(context.fonts),
                                        [&](OriginalFonts::Part part){
                                            static constexpr Stage stages[]={Stage::gameFonts,Stage::gameFontFiles,
                                                Stage::gameFontWorkspace,Stage::gameFontAtlas,Stage::gameFontInitial,
                                                Stage::gameFontStyles,Stage::gameFontRegional};
                                            static_assert(std::size(stages)==size_t(OriginalFonts::Part::regional)+1);
                                            enter(stages[size_t(part)]);
                                        },checkCancellation);
                                    report.game=game->state();
                                    const auto &font=report.game.fonts;
                                    report.trace.push_back("Game fonts: "+std::to_string(font.fileCount)+" files, "+
                                        std::to_string(font.faceCount)+" faces, "+std::to_string(font.glyphs)+" cached glyphs");
                                    if(font.missing) report.trace.push_back("Unavailable glyph requests: "+std::to_string(font.missing));
                                    if(!font.loaded || font.regionalFailures) report.trace.push_back(
                                        "Font load result: "+std::to_string(unsigned(font.failure))+"; failed phrases: "+
                                        std::to_string(font.regionalFailures));
                                    report.trace.push_back("[10]Boot/Font");
                                    game->finishBoot(tables.processes,
                                        [&](uint32_t level,std::string_view line){logger->write(level,line);},
                                        [&](OriginalProcesses::Part part){
                                            static constexpr Stage stages[]={Stage::gameErrorStatus,Stage::gameErrorShow,
                                                Stage::gameDispatcher,Stage::gameProcessAccess,Stage::gameProcessMail,
                                                Stage::gameProcessTable,Stage::gameProcessAdmit,Stage::gameBootScene,
                                                Stage::gameProcessBind};
                                            static_assert(std::size(stages)==size_t(OriginalProcesses::Part::bind)+1);
                                            if(part==OriginalProcesses::Part::dispatcher)report.trace.push_back("[11]Boot/ErrorStatus");
                                            enter(stages[size_t(part)]);
                                        },[&](OriginalGameMain::FinalStep step){
                                            using Step=OriginalGameMain::FinalStep;
                                            static constexpr Stage stages[]={Stage::gameFlags,Stage::gameLogProbes,
                                                Stage::gameFrequency,Stage::gameCabinetIo,Stage::gameInitialized,
                                                Stage::gameLoop,Stage::gameFrameCounter};
                                            static_assert(std::size(stages)==size_t(Step::counter)+1);
                                            if(step==Step::flags){
                                                const auto &dispatch=game->state().processes;
                                                if(!dispatch.tableValid)report.trace.push_back("Process table rejected");
                                                else if(!dispatch.admitted)report.trace.push_back("Boot process admission failed");
                                                else report.trace.push_back("Process table: "+std::to_string(dispatch.registrations)+
                                                    " registrations; boot scene bound to layer "+std::to_string(dispatch.bootLayer));
                                                report.trace.push_back("[12]Boot/Process");
                                            }
                                            if(step==Step::log)report.trace.push_back("[13]Boot");
                                            if(step==Step::hardware)report.trace.push_back("[14]Boot");
                                            if(step==Step::initialized)report.trace.push_back("Physical cabinet I/O unavailable");
                                            enter(stages[size_t(step)]);
                                        });
                                    report.game=game->state();
                                    report.trace.push_back("CApp initialized; main loop entered and first performance counter sampled");
                                    report.bootLog=logger->flush();
                                    enter(Stage::gamePump);
                                    OriginalPhotoService::Context photoService{
                                        descriptors,mutexes,synchronization.event(),tasks,heap,standard,
                                        [&] { return launcher->readUploader(); },
                                        [&] { xrpc.registerUploader(); },
                                        [&] { return services.lookup("uploader").has_value(); }
                                    };
                                    Ea3ServiceStatus::NoticeLog noticeLog;
                                    game->runBootFrames(tables,*backend,tasks,packages,clock,books,coin,pos,ea3->clientSetup(),*launcher,
                                        photoService,cabinet,eventLoop,keepalive,
                                        [&]{ return ea3->gameStatus(); },
                                        [&](unsigned n){ea3->clearGameDeadline(n);},[&](OriginalGameMain::FramePart part){
                                            static constexpr Stage stages[]={Stage::gameFrameErrors,Stage::gameFrameNetwork,
                                                Stage::gameFrameGraphics,Stage::gameFrameProcesses,Stage::gameSceneEnter,
                                                Stage::gameUpdate,Stage::gameProgress,Stage::gameFrameDisplay,Stage::gameBootLabels,
                                                Stage::gameFramePresent,Stage::gameFrameSound,Stage::gameDeviceTask,
                                                Stage::gameDeviceCollect,Stage::gameDeviceError,Stage::gameDevicePanel,
                                                Stage::gameDeviceWait,Stage::gameDeviceReady};
                                            static_assert(std::size(stages)==size_t(OriginalGameMain::FramePart::deviceReady)+1);
                                            enter(stages[size_t(part)]);
                                        },checkCancellation,[&](const OriginalGameMain::State &running) {
                                            // Publish the boot handoff or error wait without parking the game thread.
                                            // The original callback, mailbox and Metal passes continue on the owner.
                                            const auto status=ea3->statusSnapshot();
                                            if (context.onServiceNotice) {
                                                const auto line=noticeLog.update(running.processes.currentScene==20,
                                                    running.network.serviceState,status);
                                                if (!line.empty()) {
                                                    try { context.onServiceNotice(line); }
                                                    catch (...) { /* Logging cannot stop game frames. */ }
                                                }
                                            }
                                            if(!published){
                                                report.game=running;
                                                const auto &frames=running.frames;
                                                const auto &device=running.processes.device;
                                                if(running.mainTestBound)report.trace.push_back("Main TEST factory bound; no TEST entry requested");
                                                if(frames.update.removalDeclined)
                                                    report.trace.push_back("Update directory opened at /e_drive/up with existing contents preserved");
                                                if(device.factoryChecked)report.trace.push_back(device.factoryMount>0?
                                                    "Factory mount checked and released":"Optional factory mount unavailable");
                                                if (device.nativeInput) {
                                                    report.trace.push_back("iPad input samples " + std::to_string(device.inputSamples) +
                                                        ", status " + std::to_string(device.status) + ", physical P4IO unavailable");
                                                    if (device.securityStatus == 1)
                                                        report.trace.push_back("Offline MBR Security Plug: both slots detected");
                                                    else if (device.securityStatus == 3) report.trace.push_back("Security service unavailable, result " +
                                                        std::to_string(device.securityResult));
                                                } else if(device.joined)report.trace.push_back("Device task joined; USB I/O status "+
                                                    std::to_string(device.status)+", detail "+std::to_string(device.detail));
                                                if (device.gameDataStatus==1) {
                                                    report.trace.push_back("Game data checked " + std::to_string(device.charts.eligible) +
                                                        " eligible charts, repaired " + std::to_string(device.charts.repaired));
                                                    report.trace.push_back("Small packages loaded: " +
                                                        std::to_string(running.graphics.smallJacketPackages) + " jackets, " +
                                                        std::to_string(running.graphics.smallPortraitPackages) + " portraits");
                                                    if (device.cardPanel && device.lampPreview)
                                                        report.trace.push_back("Session card input and lamp preview bound. Physical reader and tower unavailable.");
                                                    if (device.backupResetUnavailable)
                                                        report.trace.push_back("Backup reset unavailable. No data changed.");
                                                }
                                                if (running.network.rpcTask)
                                                    report.trace.push_back("Game XRPC: " + std::to_string(running.network.rpcModules) +
                                                        " modules, " + std::to_string(running.network.rpcMethods) + " methods, " +
                                                        std::to_string(running.network.rpcPublished) + " locally registered. No game requests sent.");
                                                if (device.networkStatus)
                                                    report.trace.push_back("Cabinet network check: game state " + std::to_string(device.networkState) +
                                                        ", code " + std::to_string(device.networkCode) + ", detail " + std::to_string(device.networkDetail));
                                                report.trace.push_back("Boot scene: "+std::to_string(frames.presented)+" frames presented, "+
                                                    std::to_string(frames.labels)+" labels and "+std::to_string(frames.vertices)+" glyph vertices on last frame");
                                                report.message=report.stage == Stage::gameDeviceReady ?
                                                    "Native input and simulated MBR Security Plug ready. Boot handed off to scene 2." :
                                                    device.securityStatus == 3 ? "Security device service unavailable. Native input is active." :
                                                    device.networkStatus == 3 ? "Cabinet network check failed. See the game panel and Service URL diagnostics." :
                                                    device.lampStatus == 3 ? "Lamp preview unavailable. No physical tower is attached." :
                                                    device.cardStatus == 3 ? "Session card input unavailable. No physical reader is attached." :
                                                    device.nativeInput ? "Native cabinet input is unavailable." :
                                                    device.joined?"Original USB I/O error: cabinet hardware unavailable. The scene is waiting for input.":
                                                    "Device task admission failed. The boot error handler is waiting for input.";
                                                report.statusPending=status.pending;
                                                report.serviceBootPhase=status.boot.phase;
                                                report.serviceBootCode=status.boot.code;
                                                { std::lock_guard<std::mutex> lock(mutex); state=report; }
                                                ready.set_value(report);published=true;
                                                before={};
                                            }
                                            std::lock_guard<std::mutex> lock(mutex);
                                            state.game.frames=running.frames;
                                            state.game.frameClock=running.frameClock;
                                            state.game.graphics=running.graphics;
                                            state.game.network=running.network;
                                            state.game.processes=running.processes;
                                            state.statusPending=status.pending;
                                            state.serviceBootPhase=status.boot.phase;
                                            state.serviceBootCode=status.boot.code;
                                            return !stopping;
                                        });
                                }
                            }
                        }
                    }
                }
            }
            if (report.status == Status::starting) report.status = Status::blocked;
            if(!published){
                { std::lock_guard<std::mutex> lock(mutex); state = report; }
                ready.set_value(report); published = true;
            }
            // Observe the asynchronous service status on the registered AVS
            // owner. Never call an AVS service mutex from the UI thread.
            {
                std::unique_lock<std::mutex> lock(mutex);
                if (!report.ea3BootReturned) wake.wait(lock,[&]{return stopping;});
                while (!stopping && !wake.wait_for(lock,std::chrono::milliseconds(100),[&]{return stopping;})) {
                    lock.unlock();
                    const auto snapshot = ea3->statusSnapshot();
                    const auto update = game ? game->updateState() : OriginalUpdate::State{};
                    lock.lock();
                    state.game.frames.update = update;
                    state.statusPending = snapshot.pending;
                    state.serviceBootPhase = snapshot.boot.phase;
                    state.serviceBootCode = snapshot.boot.code;
                }
            }
            // Native cancellation at an unrecovered boundary. Do not call main
            // complete(0): the original main/game lifecycle has not completed.
            game.reset();
            ea3.reset();
            launcher.reset();
            logger.reset();
            sntp.reset();
            alarmTask.stop();
            workers.stop();
            systemNetwork.reset();
            backend.reset();
            mutexes.stopDescriptorService();
        } catch (const std::exception &error) {
            std::lock_guard<std::mutex> lock(mutex);
            report.failed = !published || !stopping; report.threadPrefixReady = false; report.message = error.what();
        } catch (...) {
            report.failed = true; report.threadPrefixReady = false; report.message = "Unknown native startup failure";
        }
        // The trace/arena extent are historical evidence; live readiness and
        // descriptor handles must not survive their native owners.
        report.status = report.failed ? Status::failed : Status::stopped;
        report.originalArenaBytes = arena.used();
        report.handles = {};
        report.sntpWaiting = false;
        report.tlsRegistered = false;
        report.ea3ConfigReady = report.ea3TimeReady = false;
        report.ea3Finalizers = report.ea3FilterCount = 0;
        report.ea3Modules = report.ea3Methods = 0;
        report.serviceListCount = report.serviceRetryMs = report.ea3Routes = 0;
        report.clientMachines = report.clientOperationMask = report.clientBufferBytes = 0;
        report.posConfigBytes = report.posRules = report.posNames = 0;
        report.bookkeepingWriteFailures = bookkeepingWriteFailures.load();
        if (report.bookkeepingWriteFailures)
            report.trace.push_back("Bookkeeping closed with unsaved accounting requests (read-only)");
        report.shareFinalizers = report.shareEntryCapacity = report.shareCommandCapacity = 0;
        report.shareListening = false;
        report.packageWaiting = false;
        report.secondaryClients = 0;
        report.game.data = {};
        report.game.networkAllocated = false;
        report.game.network = {};
        report.game.graphics = {};
        report.game.resident = {};
        report.game.sound = {};
        report.game.filter = {};
        report.game.fonts = {};
        report.game.processes = {};
        report.game.frameClock = {};
        report.game.mainTestBound=false;
        report.game.frames = {};
        report.game.cabinetIo = OriginalGameMain::CabinetIo::notRequested;
        report.game.loopEntered = report.game.initializationComplete = false;
        if(report.game.driveResult>0)report.game.driveResult=0;
        if(report.game.fileCacheResult>0)report.game.fileCacheResult=0;
        report.game.timerActive = report.game.allocatorPublished = report.game.allocatorBound = false;
        report.game.windowOpen = report.game.deviceReady = report.game.targetsReady = report.game.applicationBound = false;
        report.ea3BootReturned = false;
        report.primaryDispatches = report.primaryGroup = report.ea3Watchers = 0;
        report.serviceAdmission.reset();
        report.diagnosticsWaiting = false;
        report.statusPending = -1;
        report.serviceBootPhase = report.serviceBootCode = 0;
        report.eacoinConfigBytes = report.eacoinSlots = report.eacoinRules = report.eacoinNames = 0;
        report.eacoinEnabled = report.eacoinOptions = report.eacoinTracking = report.eacoinWaiting = false;
        report.shareWriteFailures = shareWriteFailures.load();
        report.keepalivePeers = 0;
        report.keepaliveRestored = false;
        report.descriptorGroup = 0;
        report.threadPrefixReady = false;
        report.mainDescriptor = report.descriptorMutex = report.initialWorkers = 0;
        report.alarmEntered = report.alarmPriorityApplied = false;
        if (!report.failed) report.message = "Native AVS runtime stopped.";
        { std::lock_guard<std::mutex> lock(mutex); state = report; }
        if (!published) ready.set_value(report);
        else if (report.failed && context.onRuntimeFailure) {
            // The initial promise was already consumed. A faulty observer must
            // not turn a reported runtime failure into an uncaught exception.
            try { context.onRuntimeFailure(report.stage, report.message); }
            catch (...) {}
        }
    }
};
AvsNativeRuntime::AvsNativeRuntime() : impl_(new Impl) {}
AvsNativeRuntime::~AvsNativeRuntime() { stop(); }
AvsNativeRuntime::Report AvsNativeRuntime::start(const AvsBootConfigImage &image,
        uint32_t mask, uint64_t bytes, BeforeStage before) {
    return start(image, mask, Context{AvsArena(0x1000000), AvsArena(bytes), 0}, std::move(before));
}
AvsNativeRuntime::Report AvsNativeRuntime::start(const AvsBootConfigImage &image,
        uint32_t mask, Context context, BeforeStage before) {
    std::promise<Report> ready; auto result = ready.get_future();
    {
        std::lock_guard<std::mutex> lifecycle(impl_->lifecycle);
        if (impl_->owner.joinable()) throw std::logic_error("Stop the existing AVS runtime before starting another");
        { std::lock_guard<std::mutex> lock(impl_->mutex);
          impl_->stopping = false; impl_->state = {}; impl_->state.status = Status::starting;
          impl_->bookkeepingWriteFailures = 0; impl_->shareWriteFailures = 0; }
        impl_->owner = std::thread(&Impl::execute,impl_.get(),image,mask,std::move(context),std::move(before),std::move(ready));
    }
    return result.get();
}
void AvsNativeRuntime::requestStop() {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->stopping = true; impl_->wake.notify_all();
}
void AvsNativeRuntime::stop() {
    if (activeRuntimeOwner == impl_.get())
        throw std::logic_error("AVS runtime cannot join its own thread");
    std::lock_guard<std::mutex> lifecycle(impl_->lifecycle);
    if (!impl_->owner.joinable()) return;
    requestStop();
    impl_->owner.join();
}
AvsNativeRuntime::Report AvsNativeRuntime::report() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    auto report = impl_->state;
    report.bookkeepingWriteFailures = impl_->bookkeepingWriteFailures.load();
    report.shareWriteFailures = impl_->shareWriteFailures.load();
    return report;
}
uint32_t AvsNativeRuntime::nativeProcessAffinityMask() {
#if defined(_WIN32)
    DWORD_PTR process = 0, system = 0;
    if (!GetProcessAffinityMask(GetCurrentProcess(),&process,&system))
        throw std::runtime_error("Cannot query process affinity");
    return uint32_t(process);
#else
    const auto count = std::min(32u,std::thread::hardware_concurrency());
    if (!count) throw std::runtime_error("Cannot query native processor count");
    return count == 32 ? UINT32_MAX : (uint32_t(1) << count) - 1;
#endif
}
const char *AvsNativeRuntime::address(Stage stage) noexcept {
    switch(stage) {
    case Stage::earlyLog: return "libavs-win32.dll:0x1000AC00";
    case Stage::descriptors: return "libavs-win32.dll:export103";
    case Stage::platform: return "libavs-win32.dll:0x10039530";
    case Stage::tasks: case Stage::workers: return "libavs-win32.dll:0x1001ABC0";
    case Stage::mutexes: return "libavs-win32.dll:0x10022B80";
    case Stage::synchronization: return "libavs-win32.dll:0x1000EC00-0x1001BF70";
    case Stage::alarms: return "libavs-win32.dll:0x10040700";
    case Stage::descriptorService: return "libavs-win32.dll:export013";
    case Stage::mainThread: return "libavs-win32.dll:0x1001AA40";
    case Stage::filesystem: return "libavs-win32.dll:0x10022CD0";
    case Stage::privateNetwork: return "libavs-win32.dll:0x10011FB0";
    case Stage::privateHeap: return "libavs-win32.dll:0x1002B080";
    case Stage::standardStreams: return "libavs-win32.dll:0x100436B0";
    case Stage::standardHeap: return "libavs-win32.dll:0x10005FE0";
    case Stage::environment: return "libavs-win32.dll:0x1000B080";
    case Stage::clock: return "libavs-win32.dll:0x10013DC0";
    case Stage::mounts: return "libavs-win32.dll:0x10013E00";
    case Stage::clockFile: return "libavs-win32.dll:0x100140B0";
    case Stage::network: return "libavs-win32.dll:0x10014140";
    case Stage::sntp: return "libavs-win32.dll:0x100142D0";
    case Stage::netsci: return "libavs-win32.dll:0x10014310";
    case Stage::logger: return "libavs-win32.dll:0x100302B0";
    case Stage::finish: return "libavs-win32.dll:0x10015040";
    case Stage::launcher: return "launcher:post-AVS transport";
    case Stage::cabinetDefaults: return "launcher:copy_defaults";
    case Stage::ea3Configuration: return "launcher:EA3 configuration";
    case Stage::gameIdentity: return "reflecbeat.dll:0x10168840";
    case Stage::gameNvram: return "reflecbeat.dll:0x100B2BD0";
    case Stage::gameAps: return "reflecbeat.dll:0x101686D0";
    case Stage::ea3Policy: return "launcher:EA3 service configuration";
    case Stage::ea3Boot: return "libavs-win32-ea3.dll:0x1000AD20";
    case Stage::ea3Import: return "libavs-win32-ea3.dll:0x1000B2A0";
    case Stage::ea3Debug: return "libavs-win32-ea3.dll:0x1000B880";
    case Stage::ea3Profile: return "libavs-win32-ea3.dll:0x1000BB40";
    case Stage::ea3Time: return "libavs-win32.dll:0x10012D70";
    case Stage::ea3Services: return "libavs-win32-ea3.dll:0x1000CCD0";
    case Stage::ea3Xrpc: return "libavs-win32-ea3.dll:0x10010FE0";
    case Stage::ea3Protocol: return "libavs-win32-ea3.dll:0x1000DA80";
    case Stage::ea3Modules: return "libavs-win32-ea3.dll:0x10029820";
    case Stage::ea3ServiceList: return "libavs-win32-ea3.dll:0x100120F0";
    case Stage::ea3Messages: return "libavs-win32-ea3.dll:0x10027070";
    case Stage::ea3Routes: return "libavs-win32-ea3.dll:0x1000CE7D";
    case Stage::ea3Keepalive: return "libavs-win32-ea3.dll:0x10013680";
    case Stage::ea3Session: return "libavs-win32-ea3.dll:0x1001CD90";
    case Stage::ea3Options: return "libavs-win32-ea3.dll:0x1000AE9D";
    case Stage::ea3Metadata: return "libavs-win32-ea3.dll:0x10016BF0";
    case Stage::ea3Facility: return "libavs-win32-ea3.dll:0x10026A80";
    case Stage::ea3ClientInput: return "libavs-win32-ea3.dll:0x1000BCBC";
    case Stage::ea3Client: return "libavs-win32-ea3.dll:0x1000BE98";
    case Stage::ea3ClientWorker: return "libavs-win32-ea3.dll:0x1000E470";
    case Stage::ea3CoreMachines: return "libavs-win32-ea3.dll:0x10025D40";
    case Stage::ea3OptionalModules: return "libavs-win32-ea3.dll:0x1000AFFF";
    case Stage::ea3Pos: return "libavs-win32-ea3.dll:0x10025330";
    case Stage::ea3PosConfiguration: return "libavs-win32.dll:0x1000B840";
    case Stage::ea3PosOptions: return "libavs-win32-ea3.dll:0x100239B0";
    case Stage::ea3PosRules: return "libavs-win32-ea3.dll:0x10023A6C";
    case Stage::ea3Bookkeeping: return "libavs-win32-ea3.dll:0x100199C0";
    case Stage::ea3Share: return "libavs-win32-ea3.dll:0x10028B40";
    case Stage::ea3ShareConfiguration: return "libavs-win32-ea3.dll:0x10028CF0";
    case Stage::ea3ShareDirectory: return "libavs-win32-ea3.dll:0x10029720";
    case Stage::ea3ShareEntries: return "libavs-win32-ea3.dll:0x1002FDC0";
    case Stage::ea3ShareFiles: return "libavs-win32-ea3.dll:0x10034270";
    case Stage::ea3ShareControl: return "libavs-win32-ea3.dll:0x10020310";
    case Stage::ea3ShareCommands: return "libavs-win32-ea3.dll:0x10030A30";
    case Stage::ea3ShareServer: return "libavs-win32-ea3.dll:0x10035BC0";
    case Stage::ea3ShareListener: return "libavs-win32-ea3.dll:0x10035A30";
    case Stage::ea3ShareCircle: return "libavs-win32-ea3.dll:0x10034EF0";
    case Stage::ea3ShareCircleConfig: return "libavs-win32-ea3.dll:0x10034F60";
    case Stage::ea3ShareInterface: return "libavs-win32-ea3.dll:0x100366A0";
    case Stage::ea3SharePackages: return "libavs-win32-ea3.dll:0x10019500";
    case Stage::ea3PackageBuffers: return "libavs-win32-ea3.dll:0x100196C0";
    case Stage::ea3PackageMachine: return "libavs-win32-ea3.dll:0x1001974C";
    case Stage::ea3PackageListTask: return "libavs-win32-ea3.dll:0x10018E70";
    case Stage::ea3PackageDownloadTask: return "libavs-win32-ea3.dll:0x10016E20";
    case Stage::ea3ShareFix: return "libavs-win32-ea3.dll:0x10028C99";
    case Stage::ea3Coin: return "libavs-win32-ea3.dll:0x10006930";
    case Stage::ea3CoinModule: return "libavs-win32-ea3.dll:0x10020A40";
    case Stage::ea3CoinConfiguration: return "libavs-win32.dll:0x1000B840";
    case Stage::ea3CoinSlots: return "libavs-win32-ea3.dll:0x10006CD0";
    case Stage::ea3CoinOptions: return "libavs-win32-ea3.dll:0x10006D30";
    case Stage::ea3CoinRules: return "libavs-win32-ea3.dll:0x10006D90";
    case Stage::ea3CoinTask: return "libavs-win32-ea3.dll:0x10006250";
    case Stage::ea3Traceroute: return "libavs-win32-ea3.dll:0x1001FD80";
    case Stage::ea3Icmp: return "libavs-win32.dll:0x10027E30";
    case Stage::ea3Udp: return "libavs-win32.dll:0x10027C60";
    case Stage::ea3DiagnosticTask: return "libavs-win32-ea3.dll:0x1001EAE0";
    case Stage::ea3Status: return "libavs-win32-ea3.dll:0x1000CFF0";
    case Stage::ea3Clients: return "libavs-win32-ea3.dll:0x10015D40";
    case Stage::ea3SecondaryPos: return "libavs-win32-ea3.dll:0x1001DDC0";
    case Stage::ea3SecondaryPackages: return "libavs-win32-ea3.dll:0x1001B910";
    case Stage::ea3Start: return "libavs-win32-ea3.dll:0x1000C0E4";
    case Stage::ea3RegisterPrimary: return "libavs-win32-ea3.dll:0x100256E0";
    case Stage::ea3ServiceRequest: return "libavs-win32-ea3.dll:0x1000D56D";
    case Stage::ea3Watchers: return "libavs-win32-ea3.dll:0x1000C150";
    case Stage::ea3Fix: return "libavs-win32-ea3.dll:0x1000B185";
    case Stage::gameMain: return "reflecbeat.dll:0x10168AA0";
    case Stage::gameWrapper: return "reflecbeat.dll:0x101689E0";
    case Stage::gameConstruct: return "reflecbeat.dll:0x10169040";
    case Stage::gameInitialize: return "reflecbeat.dll:0x1016A600";
    case Stage::gameSeed: return "reflecbeat.dll:0x10065790";
    case Stage::gameDelay: return "reflecbeat.dll:0x1016A621";
    case Stage::gameWindow: return "reflecbeat.dll:0x10168F20";
    case Stage::gameDevice: return "reflecbeat.dll:0x101690F0";
    case Stage::gamePresent: return "reflecbeat.dll:0x10169374";
    case Stage::gameTargets: return "reflecbeat.dll:0x10078200";
    case Stage::gameBind: return "reflecbeat.dll:0x1016A677";
    case Stage::gamePaths: return "reflecbeat.dll:0x10063380";
    case Stage::gameBoot: return "reflecbeat.dll:0x1016A190";
    case Stage::gameData: return "reflecbeat.dll:0x100907A0";
    case Stage::gameCommon: return "reflecbeat.dll:0x100912E0";
    case Stage::gamePhase: return "reflecbeat.dll:0x10090EC0";
    case Stage::gameStageResult: return "reflecbeat.dll:0x1007ECC0";
    case Stage::gameAccount: return "reflecbeat.dll:0x1008A2D0";
    case Stage::gameItems: return "reflecbeat.dll:0x10085D10";
    case Stage::gameAnnouncements: return "reflecbeat.dll:0x10086490";
    case Stage::gamePlayerInfo: return "reflecbeat.dll:0x10087360";
    case Stage::gamePlayerConfig: return "reflecbeat.dll:0x10089250";
    case Stage::gameMusicInfo: return "reflecbeat.dll:0x1008D4C0";
    case Stage::gameMusicRecord: return "reflecbeat.dll:0x1008BB60";
    case Stage::gameCabinetSettings: return "reflecbeat.dll:0x10095240";
    case Stage::gameCabinetLog: return "reflecbeat.dll:0x10095B50";
    case Stage::gameHitChart: return "reflecbeat.dll:0x1008F520";
    case Stage::gameShopScores: return "reflecbeat.dll:0x10080F50";
    case Stage::gameShopDaily: return "reflecbeat.dll:0x100817F0";
    case Stage::gameItemShop: return "reflecbeat.dll:0x1008EA40";
    case Stage::gameClassCheck: return "reflecbeat.dll:0x100917C0";
    case Stage::gamePlayerParam: return "reflecbeat.dll:0x10084B30";
    case Stage::gameEpisode: return "reflecbeat.dll:0x10088D60";
    case Stage::gameContinue: return "reflecbeat.dll:0x100911D0";
    case Stage::gameTopRanker: return "reflecbeat.dll:0x1007EA10";
    case Stage::gameRivalScore: return "reflecbeat.dll:0x10082130";
    case Stage::gameLoginBonus: return "reflecbeat.dll:0x1008E2A0";
    case Stage::gameMyList: return "reflecbeat.dll:0x10085470";
    case Stage::gameShareBox: return "reflecbeat.dll:0x10081D80";
    case Stage::gameRivalRanking: return "reflecbeat.dll:0x10082490";
    case Stage::gameRankPoints: return "reflecbeat.dll:0x10085570";
    case Stage::gameJustCollection: return "reflecbeat.dll:0x1008E950";
    case Stage::gameCharaCard: return "reflecbeat.dll:0x10089D80";
    case Stage::gameQuest: return "reflecbeat.dll:0x10084090";
    case Stage::gamePickUpFriend: return "reflecbeat.dll:0x100845C0";
    case Stage::gameGhost: return "reflecbeat.dll:0x10087E80";
    case Stage::gameGeneralEvent: return "reflecbeat.dll:0x100888E0";
    case Stage::gameAuxFirst: return "reflecbeat.dll:0x1008BA70";
    case Stage::gameAuxTree: return "reflecbeat.dll:0x1008AF80";
    case Stage::gameAuxThird: return "reflecbeat.dll:0x1008A880";
    case Stage::gameAuxFourth: return "reflecbeat.dll:0x1008B3C0";
    case Stage::gameFileCache: return "libavs-win32.dll:0x10027FF0";
    case Stage::gameMount: return "libavs-win32.dll:0x1001B2D0";
    case Stage::gameNetwork: return "reflecbeat.dll:0x1007DC80";
    case Stage::gameNetworkConstruct: return "reflecbeat.dll:0x1001AF40";
    case Stage::gameNetworkReset: return "reflecbeat.dll:0x1007B1E0";
    case Stage::gameReceive: return "reflecbeat.dll:0x10079D70";
    case Stage::gameDatagram: return "reflecbeat.dll:0x10058FF0";
    case Stage::gameStream: return "reflecbeat.dll:0x10059C00";
    case Stage::gameLocalAddress: return "reflecbeat.dll:0x1005A9A9";
    case Stage::gameStreamTable: return "reflecbeat.dll:0x100598F0";
    case Stage::gameDatagramTable: return "reflecbeat.dll:0x10059300";
    case Stage::gamePublish: return "reflecbeat.dll:0x1007DD37";
    case Stage::gameEndpoint: return "reflecbeat.dll:0x1007A8A0";
    case Stage::gameForward: return "reflecbeat.dll:0x1007A1D0";
    case Stage::gameBmAllocator: return "reflecbeat.dll:0x10024490";
    case Stage::gameBmBoot: return "reflecbeat.dll:0x10024560";
    case Stage::gameAfpMemory: return "reflecbeat.dll:0x1002D0E0";
    case Stage::gameAfpBoot: return "libafp-win32.dll:0x10008D40";
    case Stage::gameAfpStreams: return "libafp-win32.dll:0x10001960";
    case Stage::gameAfpuMemory: return "reflecbeat.dll:0x1002D142";
    case Stage::gameAfpuBoot: return "libafputils-win32.dll:0x10001020";
    case Stage::gameRenderBinding: return "libafputils-win32.dll:0x10015360";
    case Stage::gameViewport: return "reflecbeat.dll:0x1002D188";
    case Stage::gameEffects: return "reflecbeat.dll:0x1002BAF0";
    case Stage::gameRenderCapacity: return "libafputils-win32.dll:0x100012A0";
    case Stage::gameBmResources: return "reflecbeat.dll:0x1002A820";
    case Stage::gameBmSlots: return "reflecbeat.dll:0x100258F0";
    case Stage::gameBmCapabilities: return "reflecbeat.dll:0x10024970";
    case Stage::gameBmReset: return "reflecbeat.dll:0x100245D0";
    case Stage::gameBmSprites: return "reflecbeat.dll:0x1002ADF0";
    case Stage::gameBmLayers: return "reflecbeat.dll:0x1002B710";
    case Stage::gameBmNames: return "reflecbeat.dll:0x1002D2F0";
    case Stage::gameBmDraw: return "reflecbeat.dll:0x1002D260";
    case Stage::gamePostBm: return "reflecbeat.dll:0x1005FB50";
    case Stage::gameResidentFirst: return "reflecbeat.dll:0x1016A3C6";
    case Stage::gameResidentSecond: return "reflecbeat.dll:0x1016A3CD";
    case Stage::gameSound: return "reflecbeat.dll:0x1006BFE0";
    case Stage::gameSoundConstruct: return "reflecbeat.dll:0x10052750";
    case Stage::gameSoundDevice: return "reflecbeat.dll:0x100524E0";
    case Stage::gameSoundMixer: return "reflecbeat.dll:0x10051450";
    case Stage::gameSoundMaster: return "reflecbeat.dll:0x100523C0";
    case Stage::gameSoundTask: return "reflecbeat.dll:0x1006C091";
    case Stage::gameSoundSelection: return "reflecbeat.dll:0x1006AF80";
    case Stage::gameSoundPath: return "reflecbeat.dll:0x10051D80";
    case Stage::gameSoundTable: return "reflecbeat.dll:0x10053100";
    case Stage::gameSoundFirst: return "reflecbeat.dll:0x10053560";
    case Stage::gameSoundBank: return "reflecbeat.dll:0x100534C0";
    case Stage::gameSoundReset: return "reflecbeat.dll:0x1006C0C8";
    case Stage::gameTaboo: return "reflecbeat.dll:0x10169980";
    case Stage::gameWordParse: return "reflecbeat.dll:0x100589F0";
    case Stage::gameWordAppend: return "reflecbeat.dll:0x10058740";
    case Stage::gameFonts: return "reflecbeat.dll:0x100769B0";
    case Stage::gameFontFiles: return "reflecbeat.dll:0x10075E10";
    case Stage::gameFontWorkspace: return "reflecbeat.dll:0x100286E0";
    case Stage::gameFontAtlas: return "reflecbeat.dll:0x10026060";
    case Stage::gameFontInitial: return "reflecbeat.dll:0x10027C70";
    case Stage::gameFontStyles: return "reflecbeat.dll:0x10076420";
    case Stage::gameFontRegional: return "reflecbeat.dll:0x100B0530";
    case Stage::gameErrorStatus: return "reflecbeat.dll:0x1016A46F";
    case Stage::gameErrorShow: return "reflecbeat.dll:0x100F50B0";
    case Stage::gameDispatcher: return "reflecbeat.dll:0x1006A670";
    case Stage::gameProcessAccess: return "reflecbeat.dll:0x1006A5E0";
    case Stage::gameProcessMail: return "reflecbeat.dll:0x10068E10";
    case Stage::gameProcessTable: return "reflecbeat.dll:0x10069010";
    case Stage::gameProcessAdmit: return "reflecbeat.dll:0x1006A1A0";
    case Stage::gameBootScene: return "reflecbeat.dll:0x100EAEC0";
    case Stage::gameProcessBind: return "reflecbeat.dll:0x100697E0";
    case Stage::gameFlags: return "reflecbeat.dll:0x1016A544";
    case Stage::gameLogProbes: return "reflecbeat.dll:0x1016A56C";
    case Stage::gameFrequency: return "reflecbeat.dll:0x1016A58A";
    case Stage::gameCabinetIo: return "reflecbeat.dll:0x1016A5C6";
    case Stage::gameInitialized: return "reflecbeat.dll:0x1016A6AF";
    case Stage::gameLoop: return "reflecbeat.dll:0x10169D00";
    case Stage::gameFrameCounter: return "reflecbeat.dll:0x10067CB0";
    case Stage::gamePump: return "reflecbeat.dll:0x10169D53";
    case Stage::gameFrameErrors: return "reflecbeat.dll:0x100B3B70";
    case Stage::gameFrameNetwork: return "reflecbeat.dll:0x100A1FA0";
    case Stage::gameFrameGraphics: return "reflecbeat.dll:0x10024600";
    case Stage::gameFrameProcesses: return "reflecbeat.dll:0x10069CB0";
    case Stage::gameSceneEnter: return "reflecbeat.dll:0x100EB400";
    case Stage::gameUpdate: return "reflecbeat.dll:0x100A0250";
    case Stage::gameProgress: return "reflecbeat.dll:0x10136E40";
    case Stage::gameFrameDisplay: return "reflecbeat.dll:0x10169670";
    case Stage::gameBootLabels: return "reflecbeat.dll:0x100EAA80";
    case Stage::gameFramePresent: return "reflecbeat.dll:0x10169891";
    case Stage::gameFrameSound: return "reflecbeat.dll:0x1006BCE0";
    case Stage::gameDeviceTask: return "reflecbeat.dll:0x1005CD40";
    case Stage::gameDeviceCollect: return "reflecbeat.dll:0x1005C230";
    case Stage::gameDeviceError: return "reflecbeat.dll:0x100EAC50";
    case Stage::gameDevicePanel: return "reflecbeat.dll:0x100F5300";
    case Stage::gameDeviceWait: return "reflecbeat.dll:0x100EAC8B";
    case Stage::gameDeviceReady: return "reflecbeat.dll:0x100EB399";
    }
    return "Unknown AVS stage";
}
} // namespace rb
