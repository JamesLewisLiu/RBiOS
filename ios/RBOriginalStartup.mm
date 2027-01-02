#include <cstring>
#include "RBServiceTransport.hpp"
#include "RBGameInterface.hpp"
#include "RBServiceReply.hpp"
#include "rb/Ea3Discovery.hpp"
#import "RBBridge.h"
#import <CommonCrypto/CommonDigest.h>
#import <Network/Network.h>
#include "RBLauncherPlatform.hpp"
#include "RBSystemSound.hpp"
#include "RBGameFonts.hpp"
#include "rb/AvsXmlProperty.hpp"
#include "rb/AvsConfigImport.hpp"
#include "rb/AvsDefaultFile.hpp"
#include "rb/AvsNativeRuntime.hpp"
#include "rb/BuildIdentity.hpp"
#include "rb/MbrSecurityPlug.hpp"
#include <memory>
#include <string_view>

namespace {
rb::Bytes encoded(NSString *text, NSStringEncoding encoding) {
    NSData *data = [text dataUsingEncoding:encoding allowLossyConversion:NO];
    if (!data) throw rb::Error("XML text cannot be represented in its original encoding");
    const auto *p = static_cast<const uint8_t *>(data.bytes);
    return data.length ? rb::Bytes(p, p + data.length) : rb::Bytes{};
}
rb::Bytes readHostFile(NSURL *url) {
    rb::AvsDefaultFile file;
    const auto status = file.open(url.fileSystemRepresentation, 1, 0444, false);
    if (status < 0) throw rb::Error("Cannot open original file: " + std::string(url.fileSystemRepresentation));
    rb::Bytes bytes; uint8_t block[65536];
    while (true) {
        const auto count = file.read(block, sizeof(block));
        if (count < 0) throw rb::Error("Cannot read original file");
        if (!count) break;
        bytes.insert(bytes.end(), block, block + count);
    }
    return bytes;
}
void reportError(NSError **error, const std::exception &e) {
    if (error) *error = [NSError errorWithDomain:@"RBiOS.OriginalStartup" code:1
        userInfo:@{NSLocalizedDescriptionKey: @(e.what())}];
}
}

@interface RBOriginalXmlDelegate : NSObject <NSXMLParserDelegate> {
@public
    std::unique_ptr<rb::AvsXmlPropertyBuilder> builder;
    NSStringEncoding encoding;
    std::string failure;
}
@end
@implementation RBOriginalXmlDelegate
- (void)parser:(NSXMLParser *)parser didStartElement:(NSString *)name namespaceURI:(NSString *)uri qualifiedName:(NSString *)qualified attributes:(NSDictionary<NSString *, NSString *> *)attributes {
    try {
        std::vector<std::pair<std::string, rb::Bytes>> values;
        for (NSString *key in attributes) values.emplace_back(key.UTF8String, encoded(attributes[key], encoding));
        builder->begin(name.UTF8String, values);
    } catch (const std::exception &e) { failure = e.what(); [parser abortParsing]; }
}
- (void)parser:(NSXMLParser *)parser foundCharacters:(NSString *)text {
    try { builder->text(encoded(text, encoding)); }
    catch (const std::exception &e) { failure = e.what(); [parser abortParsing]; }
}
- (void)parser:(NSXMLParser *)parser foundCDATA:(NSData *)data {
    NSString *text = [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
    if (!text) { failure = "Invalid XML CDATA encoding"; [parser abortParsing]; return; }
    [self parser:parser foundCharacters:text];
}
- (void)parser:(NSXMLParser *)parser didEndElement:(NSString *)name namespaceURI:(NSString *)uri qualifiedName:(NSString *)qualified {
    try { builder->end(name.UTF8String); }
    catch (const std::exception &e) { failure = e.what(); [parser abortParsing]; }
}
- (void)parser:(NSXMLParser *)parser foundInternalEntityDeclarationWithName:(NSString *)name value:(NSString *)value {
    failure = "Custom XML entities are not recovered"; [parser abortParsing];
}
- (void)parser:(NSXMLParser *)parser foundExternalEntityDeclarationWithName:(NSString *)name publicID:(NSString *)publicID systemID:(NSString *)systemID {
    failure = "External XML entities are not supported"; [parser abortParsing];
}
@end

namespace {
bool xmlSpace(unsigned char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }
NSString *declaredXmlEncoding(NSData *data, bool &utf8BOM) {
    const std::string_view bytes(static_cast<const char *>(data.bytes), data.length);
    if (bytes.find('\0') != std::string_view::npos || bytes.substr(0, 2) == "\xff\xfe" || bytes.substr(0, 2) == "\xfe\xff")
        throw rb::Error("Unrecovered XML encoding");
    utf8BOM = bytes.substr(0, 3) == "\xef\xbb\xbf";
    size_t begin = utf8BOM ? 3 : 0;
    while (begin < bytes.size() && xmlSpace(uint8_t(bytes[begin]))) ++begin;
    if (bytes.substr(begin, 5) != "<?xml" || begin + 5 >= bytes.size() || !xmlSpace(uint8_t(bytes[begin + 5]))) return @"utf-8";
    const auto end = bytes.find("?>", begin + 5);
    if (end == std::string_view::npos) throw rb::Error("Incomplete XML declaration");
    NSString *declaration = [[NSString alloc] initWithBytes:bytes.data() + begin length:end + 2 - begin encoding:NSISOLatin1StringEncoding];
    NSRegularExpression *expression = [NSRegularExpression regularExpressionWithPattern:
        @"\\sencoding\\s*=\\s*['\"]([^'\"]+)['\"]" options:0 error:nil];
    NSTextCheckingResult *match = [expression firstMatchInString:declaration options:0 range:NSMakeRange(0, declaration.length)];
    return match ? [[declaration substringWithRange:[match rangeAtIndex:1]] lowercaseString] : @"utf-8";
}
// The original AVS reader preserves literal CR/CRLF in text and whitespace in
// attributes. XML 1.0 tokenizers normalize those bytes. Protect them with numeric
// references in this in-memory tokenization input; original files stay untouched.
NSData *xmlTokenizationInput(NSData *data, bool cp932) {
    const std::string_view bytes(static_cast<const char *>(data.bytes), data.length);
    std::string output; output.reserve(bytes.size());
    size_t pos = 0; size_t depth = 0;
    auto starts = [&](std::string_view prefix) { return bytes.substr(pos, prefix.size()) == prefix; };
    auto copyThrough = [&](std::string_view ending, size_t offset) {
        const auto end = bytes.find(ending, pos + offset);
        if (end == std::string_view::npos) throw rb::Error("Incomplete XML markup");
        output.append(bytes.substr(pos, end + ending.size() - pos)); pos = end + ending.size();
    };
    while (pos < bytes.size()) {
        if (starts("<!--")) { copyThrough("-->", 4); continue; }
        if (starts("<?")) { copyThrough("?>", 2); continue; }
        if (starts("<!DOCTYPE")) throw rb::Error("XML document type declarations are not recovered");
        if (starts("<![CDATA[")) {
            size_t end = pos + 9;
            // ']' can be a CP932 trail byte. Match the CDATA terminator only
            // at character boundaries, never inside a multibyte character.
            while (end < bytes.size() && bytes.substr(end, 3) != "]]>") {
                const auto c = uint8_t(bytes[end]);
                const bool lead = cp932 && ((c >= 0x81 && c <= 0x9f) || (c >= 0xe0 && c <= 0xfc));
                if (lead && bytes.substr(end + 1, 3) == "]]>")
                    throw rb::Error("CP932 CDATA delimiter overlap is not recovered");
                end += lead ? 2 : 1;
            }
            if (end >= bytes.size()) throw rb::Error("Incomplete XML CDATA");
            output += "<![CDATA["; pos += 9;
            while (pos < end) {
                if (bytes[pos] == '\r') output += "]]>&#13;<![CDATA[";
                else output += bytes[pos];
                ++pos;
            }
            output += "]]>"; pos += 3; continue;
        }
        if (bytes[pos] == '<') {
            const bool closing = starts("</");
            const bool declaration = starts("<!");
            char quote = 0;
            do {
                const char c = bytes[pos++];
                if (quote && (c == '\t' || c == '\n' || c == '\r')) {
                    output += c == '\t' ? "&#9;" : c == '\n' ? "&#10;" : "&#13;";
                } else {
                    output += c;
                    if (quote) { if (c == quote) quote = 0; }
                    else if (c == '\'' || c == '"') quote = c;
                    else if (c == '>') break;
                }
            } while (pos < bytes.size());
            if (closing) { if (depth) --depth; }
            else if (!declaration && pos >= 2 && bytes[pos - 2] != '/') ++depth;
            continue;
        }
        if (depth && bytes[pos] == '\r') output += "&#13;";
        else output += bytes[pos];
        ++pos;
    }
    return [NSData dataWithBytes:output.data() length:output.size()];
}
rb::PropertyDocument decodeOriginalXml(NSData *data) {
    // Foundation supplies XML tokenization only. Typed values and node behavior
    // are restored by AvsXmlPropertyBuilder, not inferred from Foundation types.
    bool utf8BOM = false;
    NSString *name = declaredXmlEncoding(data, utf8BOM);
    NSStringEncoding encoding; uint8_t propertyEncoding;
    if ([name isEqualToString:@"shift-jis"] || [name isEqualToString:@"shift_jis"] || [name isEqualToString:@"cp932"]) {
        if (utf8BOM) throw rb::Error("XML byte order mark conflicts with its encoding");
        encoding = CFStringConvertEncodingToNSStringEncoding(kCFStringEncodingDOSJapanese); propertyEncoding = 0x80;
    } else if ([name isEqualToString:@"utf-8"] || [name isEqualToString:@"utf8"]) {
        encoding = NSUTF8StringEncoding; propertyEncoding = 0xA0;
    } else throw rb::Error("Unrecovered XML encoding");
    RBOriginalXmlDelegate *delegate = [RBOriginalXmlDelegate new];
    delegate->encoding = encoding;
    // The launcher uses property_create(23): the duplicate-node flag is set.
    delegate->builder = std::make_unique<rb::AvsXmlPropertyBuilder>(propertyEncoding, true);
    NSXMLParser *parser = [[NSXMLParser alloc] initWithData:xmlTokenizationInput(data, propertyEncoding == 0x80)];
    parser.delegate = delegate; parser.shouldResolveExternalEntities = NO;
    parser.externalEntityResolvingPolicy = NSXMLParserResolveExternalEntitiesNever;
    if (![parser parse]) throw rb::Error(delegate->failure.empty() ?
        std::string(parser.parserError.localizedDescription.UTF8String ?: "Malformed XML") : delegate->failure);
    return delegate->builder->finish();
}
}

namespace {
class AppleTlsPeer final : public rb::AvsTlsPeer {
public:
    explicit AppleTlsPeer(nw_connection_t connection) : connection_(connection) {}
    ~AppleTlsPeer() override { cancel(); }
    void cancel() noexcept override {
        if (connection_) nw_connection_cancel(connection_);
        connection_ = nullptr;
    }
private:
    nw_connection_t connection_;
};

class AppleTlsProvider final : public rb::AvsTlsProvider {
public:
    AppleTlsProvider()
        : parameters_(nw_parameters_create_secure_tcp(NW_PARAMETERS_DEFAULT_CONFIGURATION,
                                                      NW_PARAMETERS_DEFAULT_CONFIGURATION)) {
        if (!parameters_) throw rb::Error("Cannot initialize Apple TLS parameters");
    }
    std::unique_ptr<rb::AvsTlsPeer> prepare(const std::string &host, uint16_t port) const override {
        if (host.empty() || host.find('\0') != std::string::npos || !port)
            throw rb::Error("TLS peer requires a hostname and port");
        auto service = std::to_string(port);
        nw_endpoint_t endpoint = nw_endpoint_create_host(host.c_str(),service.c_str());
        if (!endpoint) throw rb::Error("Invalid TLS peer");
        nw_connection_t connection = nw_connection_create(endpoint,parameters_);
        if (!connection) throw rb::Error("Cannot prepare TLS connection");
        // The launcher installs the protocol, not a live peer. Starting a
        // connection is reserved for the separate opt-in EA3 network owner.
        return std::make_unique<AppleTlsPeer>(connection);
    }
private:
    nw_parameters_t parameters_;
};
} // namespace

rb::LauncherPlatform rb::appleLauncherPlatform() {
    return {[]() -> std::unique_ptr<rb::AvsTlsProvider> {
                @autoreleasepool { return std::make_unique<AppleTlsProvider>(); }
            },
            [](const rb::Bytes &bytes) -> rb::PropertyDocument {
                @autoreleasepool {
                    return decodeOriginalXml([NSData dataWithBytes:bytes.data() length:bytes.size()]);
                }
            }};
}

@implementation RBOriginalStartup {
    std::shared_ptr<rb::AvsNativeRuntime> _runtime;
    std::shared_ptr<std::atomic<bool>> _cancelled;
    rb::AvsBootConfigImage _config;
}
- (void)requestStop {
    std::shared_ptr<rb::AvsNativeRuntime> runtime;
    @synchronized (self) {
        if (_cancelled) _cancelled->store(true);
        runtime = _runtime;
    }
    if (runtime) runtime->requestStop();
}
- (void)stop {
    std::shared_ptr<rb::AvsNativeRuntime> runtime;
    @synchronized (self) {
        if (_cancelled) _cancelled->store(true);
        _cancelled.reset();
        runtime.swap(_runtime);
    }
    if (runtime) runtime->stop();
}
- (void)dealloc {
    if (_cancelled) _cancelled->store(true);
    _runtime.reset();
}
+ (NSData *)propertyDocumentDataFromXML:(NSData *)xml error:(NSError **)error {
    try {
        const auto bytes = decodeOriginalXml(xml).encode();
        return [NSData dataWithBytes:bytes.data() length:bytes.size()];
    } catch (const std::exception &e) { reportError(error, e); return nil; }
}
+ (NSData *)configurationImageFromXML:(NSData *)xml error:(NSError **)error {
    try {
        const auto document = decodeOriginalXml(xml);
        const auto image = rb::importAvsBootConfig(&document.root);
        return [NSData dataWithBytes:image.data() length:image.size()];
    } catch (const std::exception &e) { reportError(error, e); return nil; }
}
- (NSDictionary<NSString *, id> *)startAtRoot:(NSURL *)root error:(NSError **)error {
    return [self startAtRoot:root cabinetIDs:nil error:error];
}
- (NSDictionary<NSString *, id> *)startAtRoot:(NSURL *)root
                                    cabinetIDs:(NSArray<NSString *> *)cabinetIDs
                                         error:(NSError **)error {
    [self stop];
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    @synchronized (self) { _cancelled = cancel; }
    void (^checkpoint)(NSString *) = self.onStartupCheckpoint;
    try {
        if (checkpoint) checkpoint(@"Opening the selected resource directory");
        auto dll = readHostFile([root URLByAppendingPathComponent:@"modules/reflecbeat.dll"]);
        unsigned char digest[CC_SHA256_DIGEST_LENGTH]; CC_SHA256(dll.data(), CC_LONG(dll.size()), digest);
        constexpr char digits[] = "0123456789abcdef"; std::string hash;
        for (auto byte : digest) { hash += digits[byte >> 4]; hash += digits[byte & 15]; }
        if (hash != rb::sourceDLLSHA256) throw rb::Error("Original DLL version does not match recovered code");
        const auto bytes = readHostFile([root URLByAppendingPathComponent:@"prop/avs-config.xml"]);
        const auto document = decodeOriginalXml([NSData dataWithBytes:bytes.data() length:bytes.size()]);
        if (checkpoint) checkpoint(@"Module verified and AVS configuration decoded");
        // Original launcher allocates two 0x1000000 heaps for this game.
        NSTimeZone *zone = NSTimeZone.localTimeZone;
        const auto standardOffset = int32_t(zone.secondsFromGMT - zone.daylightSavingTimeOffset);
        NSURL *support = [NSFileManager.defaultManager URLsForDirectory:NSApplicationSupportDirectory
                                                               inDomains:NSUserDomainMask].firstObject;
        if (!support) throw rb::Error("Cabinet backup directory unavailable");
        const std::string path = root.fileSystemRepresentation;
        CC_SHA256(path.data(), CC_LONG(path.size()), digest);
        std::string key;
        for (auto byte : digest) { key += digits[byte >> 4]; key += digits[byte & 15]; }
        NSURL *backups = [[support URLByAppendingPathComponent:@"CabinetBackups" isDirectory:YES]
                          URLByAppendingPathComponent:@(key.c_str()) isDirectory:YES];
        rb::AvsNativeRuntime::Context context{rb::AvsArena(0x1000000), rb::AvsArena(0x1000000), standardOffset,
                                              path, backups.fileSystemRepresentation};
        context.launcher = rb::appleLauncherPlatform();
        if (checkpoint) {
            context.onServiceNotice = [checkpoint, cancel](const std::string &line) {
                @autoreleasepool {
                    if (!cancel->load()) checkpoint(@(line.c_str()));
                }
            };
        }
        if (RBOriginalDisplay *display = self.display) {
            if (NSThread.isMainThread) throw rb::Error("Game display startup requires the launcher queue");
            if (NSURL *endpoint = self.serviceURL) {
                auto discovery = std::make_shared<rb::Ea3Discovery>();
                discovery->endpoint = endpoint.absoluteString.UTF8String;
                discovery->cancelled = cancel;
                discovery->transport = rb::appleServiceTransport(nil, checkpoint);
                context.readGameInterface = [endpoint] {
                    @autoreleasepool { return rb::appleGameInterface(endpoint); }
                };
                discovery->decodeXml = rb::decodeServiceXML;
                if (cabinetIDs) {
                    std::array<std::string,4> fields;
                    if (cabinetIDs.count!=fields.size()) throw rb::Error("Incomplete cabinet session");
                    for (size_t i=0; i<fields.size(); ++i) {
                        NSString *value=cabinetIDs[i];
                        if (![value isKindOfClass:NSString.class] || !value.length || value.length>47 ||
                            !value.UTF8String || std::strlen(value.UTF8String)!=value.length)
                            throw rb::Error("Invalid cabinet test input");
                        fields[i]=value.UTF8String;
                    }
                    discovery->cabinet=rb::Ea3CabinetSession::authorize(
                        discovery->endpoint,std::move(fields),discovery->transport);
                    discovery->decodeCabinet=rb::decodeCabinetXML;
                }
                __weak RBOriginalStartup *weakSession = self;
                discovery->onRefresh = [weakSession, cancel](const std::string &summary, const std::string &tracker, bool unavailable) {
                    @autoreleasepool {
                        NSString *result = @(summary.c_str());
                        NSString *outcome = @(tracker.c_str());
                        dispatch_async(dispatch_get_main_queue(), ^{
                            RBOriginalStartup *session = weakSession;
                            if (!cancel->load() && session.onServiceRefresh)
                                session.onServiceRefresh(result,outcome,unavailable);
                        });
                    }
                };
                context.discovery = std::move(discovery);
            }
            auto audio = std::make_shared<std::atomic<rb::AppleAudioState>>(rb::AppleAudioState::ready);
            context.game.display = rb::appleGameDisplay(display,cancel,{},audio);
            context.game.display->controls()->enableNativeInput();
            context.game.readSecuritySlots = rb::MbrSecurityPlug::update;
            context.sound = rb::appleGameAudio(nil,audio);
            __weak RBOriginalStartup *weakOwner = self;
            context.onRuntimeFailure = [weakOwner,cancel](auto stage, const std::string &detail) {
                @autoreleasepool {
                    NSString *message = [NSString stringWithFormat:@"Game stopped after startup at %s\n\n%s",
                        rb::AvsNativeRuntime::address(stage), detail.c_str()];
                    dispatch_async(dispatch_get_main_queue(), ^{
                        RBOriginalStartup *owner = weakOwner;
                        if (!cancel->load() && owner.onRuntimeFailure) owner.onRuntimeFailure(message);
                    });
                }
            };
            context.fonts = rb::appleGameFonts();
            context.gameTables = [module = std::move(dll)] { return rb::OriginalGameTables::read(module); };
        }
        if (const auto *node = document.root.child("sntp")) context.sntp = *node;
        if (const auto *node = document.root.child("log")) context.log = *node;
        _config = rb::importAvsBootConfig(&document.root);
        const auto fixes = rb::applyAvsProductMode(_config, _config[0] != 0);
        auto runtime = std::make_shared<rb::AvsNativeRuntime>();
        @synchronized (self) {
            if (cancel->load()) throw rb::Error("Game startup cancelled");
            _runtime = runtime;
        }
        const auto state = runtime->start(_config,rb::AvsNativeRuntime::nativeProcessAffinityMask(),
            std::move(context),[cancel, checkpoint](auto stage) {
                if (cancel->load()) throw rb::Error("Game startup cancelled");
                if (!checkpoint) return;
                @autoreleasepool {
                    using Stage = rb::AvsNativeRuntime::Stage;
                    switch (stage) {
                    case Stage::workers: checkpoint(@"AVS worker pool starting"); break;
                    case Stage::ea3Boot: checkpoint(@"EA3 boot starting"); break;
                    case Stage::ea3Start: checkpoint(@"EA3 primary event worker starting"); break;
                    case Stage::ea3Watchers: checkpoint(@"EA3 initial service dispatch finished"); break;
                    case Stage::gameWindow: checkpoint(@"Opening the Metal display"); break;
                    case Stage::gameResidentFirst: checkpoint(@"Loading resident resources"); break;
                    case Stage::gameSound: checkpoint(@"Opening system audio"); break;
                    case Stage::gameLoop: checkpoint(@"Entering the game loop"); break;
                    default: break;
                    }
                }
            });
        NSMutableArray<NSString *> *trace = [NSMutableArray arrayWithArray:@[
            @"Original DLL identity verified", @"Original AVS XML loaded",
            @"AVS heap buffers allocated", @"AVS configuration imported",
            [NSString stringWithFormat:@"Product-mode corrections: %lu", (unsigned long)fixes.size()]]];
        for (const auto &line : state.trace) [trace addObject:@(line.c_str())];
        [trace addObject:[NSString stringWithFormat:@"Original arena extent: %llu bytes",
            (unsigned long long)state.originalArenaBytes]];
        if (state.failed) [self stop];
        return @{ @"bootComplete": @(state.bootComplete()), @"threadPrefixReady": @(state.threadPrefixReady),
            @"tlsRegistered": @(state.tlsRegistered), @"gameInitRan": @(state.gameInitRan),
            @"ea3ConfigReady": @(state.ea3ConfigReady), @"ea3TimeReady": @(state.ea3TimeReady),
            @"ea3Finalizers": @(state.ea3Finalizers), @"ea3FilterCount": @(state.ea3FilterCount),
            @"ea3Modules": @(state.ea3Modules), @"ea3Methods": @(state.ea3Methods),
            @"clientMachines": @(state.clientMachines), @"clientBufferBytes": @(state.clientBufferBytes),
            @"clientWorker": @(state.handles.clientWorker != 0),
            @"bookkeepingLoaded": @(state.bookkeepingLoaded), @"bookkeepingInvalid": @(state.bookkeepingInvalid),
            @"bookkeepingWriteFailures": @(state.bookkeepingWriteFailures),
            @"shareConfigLoaded": @(state.shareConfigLoaded), @"shareFinalizers": @(state.shareFinalizers),
            @"shareEntryCapacity": @(state.shareEntryCapacity), @"shareCommandCapacity": @(state.shareCommandCapacity),
            @"shareDirectoryOpened": @(state.shareDirectoryOpened), @"shareFiles": @(state.shareFiles),
            @"shareBytes": @(state.shareBytes), @"shareWriteFailures": @(state.shareWriteFailures),
            @"shareBindCalls": @(state.shareBindCalls), @"shareListening": @(state.shareListening),
            @"shareOptionFailures": @(state.shareOptionFailures), @"shareCircleWorkBytes": @(state.shareCircleWorkBytes),
            @"shareInterfaceUnavailable": @(state.shareInterfaceUnavailable),
            @"cabinetLoadedMask": @(state.game.data.cabinet.loaded), @"cabinetInvalidMask": @(state.game.data.cabinet.invalid),
            @"cabinetOptionsWritten": @(state.game.data.cabinet.written), @"cabinetLogLoaded": @(state.game.data.cabinet.playLogLoaded),
            @"hitChartRows": @(state.game.data.hitChartRows), @"gameAuxiliaries": @(state.game.data.auxiliaries),
            @"bm2dReady": @(state.game.graphics.initialized && state.game.graphics.reset),
            @"afpStreams": @(state.game.graphics.streams), @"bm2dEffects": @(state.game.graphics.effects),
            @"bm2dSprites": @(state.game.graphics.sprites), @"bm2dLayers": @(state.game.graphics.layers),
            @"gameNetworkReturned": @(state.game.network.initialized), @"gameSocketPair": @(state.game.network.pairReady),
            @"gameReceiveLists": @(state.game.network.receiveLists), @"gameEndpointReady": @(state.game.network.forwardingReady),
            @"gameRamfs": @(state.handles.gameRamfs), @"gameDrive": @(state.handles.gameDrive),
            @"gameNetworkAllocated": @(state.game.networkAllocated),
            @"gameDataOwners": @(state.game.data.owners), @"gameDataInitialized": @(state.game.data.initialized),
            @"gameDataBytes": @(state.game.data.bytes), @"gameItemCount": @(state.game.data.itemCount),
            @"gameConstructed": @(state.game.constructed), @"gameRegion": @(state.game.region),
            @"gameWindow": @(state.game.windowOpen), @"gameDevice": @(state.game.deviceReady),
            @"initialFramePresented": @(state.game.presented), @"gameTargetsReady": @(state.game.targetsReady),
            @"gameApplicationBound": @(state.game.applicationBound), @"gamePathsReady": @(state.game.pathsReady),
            @"gameAllocatorBound": @(state.game.allocatorBound), @"gameError": @(state.game.error),
            @"gameInitializationComplete": @(state.game.initializationComplete),
            @"gameLoopEntered": @(state.game.loopEntered),
            @"mainTestBound": @(state.game.mainTestBound),
            @"gameFramesPresented": @(state.game.frames.presented),
            @"updateProgressPercent": @(state.game.frames.update.progressPercent),
            @"gameFrameVertices": @(state.game.frames.vertices),
            @"gameBootStep": @(state.game.processes.step),
            @"gameBootError": @(state.game.processes.errorNumber),
            @"gameWaitingForInput": @(state.game.processes.waitingForInput),
            @"gameDeviceReady": @(state.stage == rb::AvsNativeRuntime::Stage::gameDeviceReady && !state.failed),
            @"gameDeviceTaskJoined": @(state.game.processes.device.joined),
            @"gameUsbStatus": @(state.game.processes.device.nativeInput ? 0 : state.game.processes.device.status),
            @"nativeInputReady": @(state.game.processes.device.nativeReady),
            @"securityStatus": @(state.game.processes.device.securityStatus),
            @"gameInputTicks": @(state.game.frames.input.ticks),
            @"gameProcessCount": @(state.game.processes.registrations),
            @"gameBootSceneAdmitted": @(state.game.processes.admitted),
            @"cabinetIoUnavailable": @(state.game.cabinetIo == rb::OriginalGameMain::CabinetIo::unavailable),
            @"gameReturnCode": state.game.returnCode ? (id)@(*state.game.returnCode) : [NSNull null],
            @"ea3BootReturned": @(state.ea3BootReturned), @"ea3Watchers": @(state.ea3Watchers),
            @"primaryDispatches": @(state.primaryDispatches), @"primaryGroup": @(state.primaryGroup),
            @"serviceAdmission": state.serviceAdmission ? (id)@(*state.serviceAdmission) : [NSNull null],
            @"secondaryClients": @(state.secondaryClients),
            @"diagnosticsWaiting": @(state.diagnosticsWaiting), @"statusPending": @(state.statusPending),
            @"serviceBootPhase": @(state.serviceBootPhase), @"serviceBootCode": @(state.serviceBootCode),
            @"discoverySummary": @(state.discoverySummary.c_str()),
            @"trackerSummary": @(state.trackerSummary.c_str()),
            @"trackerSubmissionUnavailable": @(state.trackerSubmissionUnavailable),
            @"gameInterfaceChecked": @(state.game.network.attempted),
            @"packageWaiting": @(state.packageWaiting), @"packageUnavailableWorkers": @(state.packageUnavailableWorkers),
            @"eacoinEnabled": @(state.eacoinEnabled), @"eacoinOptions": @(state.eacoinOptions),
            @"eacoinTracking": @(state.eacoinTracking), @"eacoinWaiting": @(state.eacoinWaiting),
            @"eacoinConfigBytes": @(state.eacoinConfigBytes), @"eacoinSlots": @(state.eacoinSlots),
            @"eacoinRules": @(state.eacoinRules), @"eacoinNames": @(state.eacoinNames),
            @"posConfigBytes": @(state.posConfigBytes), @"posRules": @(state.posRules), @"posNames": @(state.posNames),
            @"serviceListCount": @(state.serviceListCount), @"serviceRetryMs": @(state.serviceRetryMs),
            @"ea3Routes": @(state.ea3Routes), @"keepalivePeers": @(state.keepalivePeers),
            @"keepaliveRestored": @(state.keepaliveRestored), @"sessionWorker": @(state.handles.sessionTask != 0),
            @"installedDefaults": @(state.launcher.installedDefaults), @"rebuiltFiles": @(state.launcher.rebuiltFiles),
            @"registeredFilesystems": @(state.registeredFilesystems), @"mountedFilesystems": @(state.mountedFilesystems),
            @"netsciRegistration": @(state.netsciRegistration), @"avsLog": @(state.bootLog.c_str()),
            @"sntpBackup": @(state.sntpBackup), @"sntpWaiting": @(state.sntpWaiting),
            @"sntpServerAttempts": @(state.sntpServerAttempts),
            @"registeredProtocols": @(state.registeredProtocols), @"addressCacheCapacity": @(state.addressCacheCapacity),
            @"clockRestored": @(state.clockRestored), @"clockCreated": @(state.clockCreated),
            @"failed": @(state.failed), @"blockedAddress": @(rb::AvsNativeRuntime::address(state.stage)),
            @"message": @(state.message.c_str()), @"trace": trace };
    } catch (const std::exception &e) {
        [self stop];
        reportError(error, e); return nil;
    }
}
@end
