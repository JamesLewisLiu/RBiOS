#include "rb/Ea3Discovery.hpp"
#include "rb/AvsNativeWorkerPool.hpp"
#include <pthread.h>
#import "../ios/RBServiceReply.hpp"
#import "../ios/RBServiceTransport.hpp"
#import <XCTest/XCTest.h>
#import <dispatch/dispatch.h>
#include <cstring>
#include <optional>
#include <string_view>

namespace {
using namespace std::chrono_literals;
using rb::NetworkFailure;
using rb::NetworkTransport;
constexpr char xml[] = "<call><services method=\"get\"/></call>";
constexpr NSUInteger limit = 256 * 1024;
// Only the /cancel fixture and its worker share these signals.
std::atomic_bool cancelOnStart{false};
dispatch_semaphore_t cancellationStopped = dispatch_semaphore_create(0);

rb::PropertyDocument decodeReply(std::string_view text) {
    return rb::decodeServiceXML(rb::Bytes(text.begin(), text.end()));
}

bool rejectsReply(std::string_view text) {
    try {
        decodeReply(text);
        return false;
    } catch (const rb::Error &) {
        return true;
    }
}

template <size_t N> rb::Bytes terminated(const char (&value)[N]) {
    return rb::Bytes(value, value + N);
}

rb::NetworkRequest discovery(const std::string &url, std::chrono::milliseconds budget = 3s) {
    return {url, rb::Bytes(xml, xml + sizeof(xml) - 1), std::chrono::steady_clock::now() + budget};
}

std::optional<NetworkFailure> failure(NetworkTransport &transport,
                                      const rb::NetworkRequest &request,
                                      const std::atomic_bool &cancelled = std::atomic_bool{false}) {
    try {
        transport.send(request, cancelled);
        return {};
    } catch (const rb::NetworkError &error) {
        return error.kind;
    }
}

// URLSession may expose an in-memory POST body as a stream to NSURLProtocol.
NSData *postedBytes(NSURLRequest *request) {
    if (request.HTTPBody)
        return request.HTTPBody;
    NSInputStream *stream = request.HTTPBodyStream;
    if (!stream)
        return nil;
    [stream open];
    // The full startup envelope includes the XML declaration and model.
    // The tiny POST used by the low-level test is shorter than this request.
    uint8_t buffer[4096];
    NSUInteger used = 0;
    while (used < sizeof(buffer)) {
        NSInteger count = [stream read:buffer + used maxLength:sizeof(buffer) - used];
        if (count <= 0)
            break;
        used += count;
    }
    [stream close];
    return [NSData dataWithBytes:buffer length:used];
}
} // namespace

// NSURLProtocol does not supply socket metrics. Stand in for the read-only
// Foundation objects with just the getters used by the peer filter.
@interface RBServiceTransactionStub : NSObject
@property(nonatomic, copy) NSURLRequest *request;
@property(nonatomic, strong) NSURLResponse *response;
@property(nonatomic) NSURLSessionTaskMetricsResourceFetchType resourceFetchType;
@property(nonatomic, getter=isProxyConnection) BOOL proxyConnection;
@property(nonatomic, copy) NSString *remoteAddress;
@end
@implementation RBServiceTransactionStub
@end

@interface RBServiceMetricsStub : NSObject
@property(nonatomic) NSUInteger redirectCount;
@property(nonatomic, copy) NSArray<RBServiceTransactionStub *> *transactionMetrics;
@end
@implementation RBServiceMetricsStub
@end

@interface RBServiceMockProtocol : NSURLProtocol
@end

@implementation RBServiceMockProtocol
+ (BOOL)canInitWithRequest:(NSURLRequest *)request {
    // Intercept every URL, including any unexpected redirect destination.
    return YES;
}

+ (NSURLRequest *)canonicalRequestForRequest:(NSURLRequest *)request {
    return request;
}

- (void)startLoading {
    NSURLRequest *request = self.request;
    NSURL *url = request.URL;
    NSString *path = url.path;
    id<NSURLProtocolClient> client = self.client;
    if ([path isEqualToString:@"/cancel"]) {
        cancelOnStart.store(true);
        return;
    }
    if ([path isEqualToString:@"/stall"])
        return;
    if ([path isEqualToString:@"/timeout"] || [path isEqualToString:@"/offline"]) {
        NSInteger code = [path isEqualToString:@"/timeout"] ? NSURLErrorTimedOut
                                                            : NSURLErrorNotConnectedToInternet;
        [client URLProtocol:self
            didFailWithError:[NSError errorWithDomain:NSURLErrorDomain code:code userInfo:nil]];
        return;
    }
    if ([path isEqualToString:@"/redirect"]) {
        NSURL *next = [NSURL URLWithString:@"https://other.invalid/next"];
        auto *redirect =
            [[NSHTTPURLResponse alloc] initWithURL:url
                                        statusCode:307
                                       HTTPVersion:@"HTTP/1.1"
                                      headerFields:@{@"Location" : next.absoluteString}];
        [client URLProtocol:self
            wasRedirectedToRequest:[NSURLRequest requestWithURL:next]
                  redirectResponse:redirect];
        [client URLProtocolDidFinishLoading:self];
        return;
    }

    NSInteger status = 200;
    NSDictionary *headers = nil;
    if ([path isEqualToString:@"/base/discover"]) {
        NSData *expected = [NSData dataWithBytes:xml length:sizeof(xml) - 1];
        BOOL valid =
            [url.absoluteString isEqualToString:@"https://service.invalid:8443/base/discover"] &&
            [request.HTTPMethod isEqualToString:@"POST"] &&
            [[request valueForHTTPHeaderField:@"Content-Type"]
                isEqualToString:@"application/octet-stream"] &&
            !request.HTTPShouldHandleCookies && ![request valueForHTTPHeaderField:@"Cookie"] &&
            ![request valueForHTTPHeaderField:@"Authorization"] &&
            [postedBytes(request) isEqualToData:expected];
        status = valid ? 201 : 400;
    } else if ([path isEqualToString:@"/error"] || [path isEqualToString:@"/overflow"]) {
        status = 503;
    } else if ([path isEqualToString:@"/declared"]) {
        headers = @{@"Content-Length" : @"262145"};
    }
    auto *response = [[NSHTTPURLResponse alloc] initWithURL:url
                                                 statusCode:status
                                                HTTPVersion:@"HTTP/1.1"
                                               headerFields:headers];
    [client URLProtocol:self
        didReceiveResponse:response
        cacheStoragePolicy:NSURLCacheStorageNotAllowed];
    if ([path isEqualToString:@"/declared"]) {
        // NSURLProtocol can coalesce the response until the first body
        // chunk. Deliver a small prefix well below the limit, without EOF.
        [client URLProtocol:self didLoadData:[NSMutableData dataWithLength:16384]];
        return;
    }
    if ([path isEqualToString:@"/services"]) {
        NSData *body = postedBytes(request);
        NSString *xml = [[NSString alloc] initWithData:body encoding:NSUTF8StringEncoding];
        if ([xml containsString:@"<services method=\"get\"/>"] && ![xml containsString:@"srcid"]) {
            NSString *list = @"<response><services expire='600' method='get' mode='0' status='0'>"
                @"<item name='local2' url='http://10.9.0.19:18083/service/?a=1&amp;b=2'/>"
                @"<item name='ntp' url='ntp://clock.invalid/'/></services></response>";
            [client URLProtocol:self didLoadData:[list dataUsingEncoding:NSUTF8StringEncoding]];
        }
        [client URLProtocolDidFinishLoading:self];
        return;
    }
    if ([path isEqualToString:@"/limit"] || [path isEqualToString:@"/overflow"]) {
        NSData *half = [NSMutableData dataWithLength:limit / 2];
        [client URLProtocol:self didLoadData:half];
        [client URLProtocol:self didLoadData:half];
        if ([path isEqualToString:@"/overflow"]) {
            [client URLProtocol:self didLoadData:[NSData dataWithBytes:"!" length:1]];
            return; // Withhold EOF to require cancellation during streaming.
        }
    } else {
        const uint8_t tail[] = {0, 0xff};
        [client URLProtocol:self didLoadData:[NSData dataWithBytes:"ok" length:2]];
        [client URLProtocol:self didLoadData:[NSData dataWithBytes:tail length:sizeof(tail)]];
    }
    [client URLProtocolDidFinishLoading:self];
}

- (void)stopLoading {
    if ([self.request.URL.path isEqualToString:@"/cancel"])
        dispatch_semaphore_signal(cancellationStopped);
}
@end

@interface RBServiceTransportTests : XCTestCase
@end

@implementation RBServiceTransportTests
- (void)onWorker:(void (^)(NetworkTransport &))test {
    XCTestExpectation *done = [self expectationWithDescription:@"Service worker returned"];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
      @autoreleasepool {
          auto *config = NSURLSessionConfiguration.ephemeralSessionConfiguration;
          config.protocolClasses = @[ RBServiceMockProtocol.class ];
          config.HTTPAdditionalHeaders = @{@"Cookie" : @"unused", @"Authorization" : @"unused"};
          try {
              test(*rb::appleServiceTransport(config));
          } catch (const std::exception &error) {
              XCTFail(@"Unexpected service error %s", error.what());
          }
          [done fulfill];
      }
    });
    [self waitForExpectationsWithTimeout:5 handler:nil];
}

- (void)testDiscoveryOnAnAVSWorkerWithTheBuild254StackRequest {
    // Mirror the real event owner's 8 KiB checkout on a 48 KiB logical
    // worker. The mock intercepts all URLs. No server or permission is needed.
    [self onWorker:^(NetworkTransport &transport) {
        rb::AvsDescriptors descriptors(32);
        rb::AvsMutexes mutexes(descriptors,12);
        rb::AvsThreadBootstrapPlan plan;
        plan.threadCount = 2;
        plan.initialCount = 1;
        plan.workerStack = 48 * 1024;
        plan.expiryCount = 4;
        rb::AvsNativeWorkerPool pool(plan,mutexes);
        const auto slot = pool.checkout(8192,2);
        if (!slot) {
            XCTFail(@"Cannot lease EA3 worker");
            return;
        }
        XCTAssertEqual(pool.status(*slot).stackSize,48u*1024u);
        rb::Ea3Discovery discovery;
        discovery.endpoint = "http://service.invalid/services";
        discovery.cancelled = std::make_shared<std::atomic_bool>(false);
        discovery.decodeXml = rb::decodeServiceXML;
        NSMutableArray<NSString *> *messages = [NSMutableArray array];
        size_t stackBytes = 0;
        auto result = pool.assign(*slot,[&]() -> int32_t {
            stackBytes = pthread_get_stacksize_np(pthread_self());
            if (stackBytes < 1024*1024 || !pool.isCurrentWorker(*slot)) return -1;
            @autoreleasepool {
                auto *config = NSURLSessionConfiguration.ephemeralSessionConfiguration;
                config.protocolClasses = @[RBServiceMockProtocol.class];
                discovery.transport = rb::appleServiceTransport(config, ^(NSString *text) {
                    @synchronized(messages) { [messages addObject:text]; }
                });
            }
            const auto list = discovery.fetch();
            if (!list.success || list.httpStatus != 200) return -2;
            return int32_t(list.items.size());
        });
        const auto count = result.get();
        pool.waitIdle(*slot);
        XCTAssertGreaterThanOrEqual(stackBytes,size_t(1024*1024));
        XCTAssertEqual(count,2);
        @synchronized(messages) {
            NSString *trace = [messages componentsJoinedByString:@" "];
            NSString *stackText = [NSString stringWithFormat:@"%zu KiB worker stack",stackBytes/1024];
            XCTAssertTrue([trace containsString:stackText]);
            XCTAssertTrue([trace containsString:@"task started"]);
            XCTAssertTrue([trace containsString:@"HTTP 200"]);
            XCTAssertFalse([trace containsString:@"service.invalid"]);
        }
    }];
}

- (void)testDiscoveryThroughAppleTransportAndXMLDecoder {
    [self onWorker:^(NetworkTransport &transport) {
        rb::Ea3Discovery discovery;
        discovery.endpoint = "http://service.invalid/services";
        discovery.cancelled = std::make_shared<std::atomic_bool>(false);
        discovery.decodeXml = rb::decodeServiceXML;
        discovery.transport = std::shared_ptr<NetworkTransport>(&transport, [](NetworkTransport *) {});
        const auto result = discovery.fetch();
        XCTAssertTrue(result.success, @"Discovery failed: %s",result.summary.c_str());
        XCTAssertEqual(result.httpStatus,200);
        XCTAssertEqual(result.items.size(),2u);
        if (!result.items.empty())
            XCTAssertTrue(result.items.front().second=="http://10.9.0.19:18083/service/?a=1&b=2");
    }];
}

- (void)testDirectPeerRequiresAnObservedIPv4NetworkLoad {
    NSURL *endpoint = [NSURL URLWithString:@"https://service.invalid:8443/base/discover"];
    auto *metrics = [RBServiceMetricsStub new];
    auto peer = [&] {
        return rb::directServicePeerIPv4(endpoint, (NSURLSessionTaskMetrics *)metrics);
    };
    XCTAssertEqual(rb::directServicePeerIPv4(endpoint, nil), 0u);
    XCTAssertEqual(peer(), 0u);

    auto *load = [RBServiceTransactionStub new];
    load.request = [NSURLRequest requestWithURL:endpoint];
    load.response = [[NSHTTPURLResponse alloc] initWithURL:endpoint statusCode:200
        HTTPVersion:@"HTTP/1.1" headerFields:nil];
    load.resourceFetchType = NSURLSessionTaskMetricsResourceFetchTypeNetworkLoad;
    metrics.transactionMetrics = @[ load ];
    XCTAssertEqual(peer(), 0u);
    for (NSString *invalid in @[ @"", @"2001:db8::1", @"::ffff:192.0.2.17", @"192.0.2.256",
                                @"192.0.2.17:443", @"192.0.2.17\0extra" ]) {
        load.remoteAddress = invalid;
        XCTAssertEqual(peer(), 0u);
    }

    load.remoteAddress = @"192.0.2.17";
    const uint8_t octets[] = {192, 0, 2, 17};
    const uint32_t observed = peer();
    XCTAssertEqual(std::memcmp(&observed, octets, sizeof(octets)), 0);

    auto *retry = [RBServiceTransactionStub new];
    retry.request = load.request;
    retry.response = load.response;
    retry.resourceFetchType = NSURLSessionTaskMetricsResourceFetchTypeNetworkLoad;
    metrics.transactionMetrics = @[ load, retry ];
    XCTAssertEqual(peer(), 0u);
    metrics.transactionMetrics = @[ load ];

    load.proxyConnection = YES;
    XCTAssertEqual(peer(), 0u);
    load.proxyConnection = NO;
    metrics.redirectCount = 1;
    XCTAssertEqual(peer(), 0u);
    metrics.redirectCount = 0;
    load.resourceFetchType = NSURLSessionTaskMetricsResourceFetchTypeLocalCache;
    XCTAssertEqual(peer(), 0u);
    load.resourceFetchType = NSURLSessionTaskMetricsResourceFetchTypeUnknown;
    XCTAssertEqual(peer(), 0u);
    load.resourceFetchType = NSURLSessionTaskMetricsResourceFetchTypeNetworkLoad;

    NSURL *other = [NSURL URLWithString:@"https://service.invalid:8443/other"];
    load.request = [NSURLRequest requestWithURL:other];
    XCTAssertEqual(peer(), 0u);
    load.request = [NSURLRequest requestWithURL:endpoint];
    load.response = [[NSHTTPURLResponse alloc] initWithURL:other statusCode:200
        HTTPVersion:@"HTTP/1.1" headerFields:nil];
    XCTAssertEqual(peer(), 0u);
}

- (void)testRawDiscoveryPostAndReply {
    [self onWorker:^(NetworkTransport &transport) {
      auto request = discovery("https://service.invalid:8443/base/discover");
      auto response = transport.send(request, std::atomic_bool{false});
      XCTAssertEqual(response.status, 201);
      XCTAssertEqual(response.directPeerIPv4, 0u);
      const rb::Bytes expected{'o', 'k', 0, 0xff};
      XCTAssertTrue(response.body == expected);
    }];
}

- (void)testHTTPErrorPreservesStatusAndBytes {
    [self onWorker:^(NetworkTransport &transport) {
      auto response =
          transport.send(discovery("http://service.invalid/error"), std::atomic_bool{false});
      XCTAssertEqual(response.status, 503);
      const rb::Bytes expected{'o', 'k', 0, 0xff};
      XCTAssertTrue(response.body == expected);
    }];
}

- (void)testRedirectDoesNotReachSecondService {
    [self onWorker:^(NetworkTransport &transport) {
      auto response =
          transport.send(discovery("https://service.invalid/redirect"), std::atomic_bool{false});
      XCTAssertEqual(response.status, 307);
      XCTAssertEqual(response.directPeerIPv4, 0u);
    }];
}

- (void)testRejectsOversizedHeaderWithoutBody {
    id<NSURLSessionDataDelegate> receiver = [[NSClassFromString(@"RBServiceReceiver") alloc] init];
    XCTAssertNotNil(receiver);
    NSURL *url = [NSURL URLWithString:@"https://service.invalid/declared"];
    NSURLSession *session = [NSURLSession sessionWithConfiguration:NSURLSessionConfiguration.ephemeralSessionConfiguration];
    NSURLSessionDataTask *task = [session dataTaskWithURL:url]; // Never resumed.
    NSHTTPURLResponse *response = [[NSHTTPURLResponse alloc] initWithURL:url statusCode:200
        HTTPVersion:@"HTTP/1.1" headerFields:@{@"Content-Length": @"262145"}];
    __block NSUInteger callbacks = 0;
    [receiver URLSession:session dataTask:task didReceiveResponse:response
        completionHandler:^(NSURLSessionResponseDisposition disposition) {
            ++callbacks;
            XCTAssertEqual(disposition, NSURLSessionResponseCancel);
        }];
    XCTAssertEqual(callbacks,1u);
    [session invalidateAndCancel];
}

- (void)testStreamingLimitIncludesExactBoundary {
    [self onWorker:^(NetworkTransport &transport) {
      auto response =
          transport.send(discovery("https://service.invalid/limit"), std::atomic_bool{false});
      XCTAssertEqual(response.body.size(), limit);
      XCTAssertTrue(failure(transport, discovery("https://service.invalid/overflow")) ==
                    NetworkFailure::protocol);
      XCTAssertTrue(failure(transport, discovery("https://service.invalid/declared")) ==
                    NetworkFailure::protocol);
    }];
}

- (void)testCancellationBeforeAndDuringLoading {
    [self onWorker:^(NetworkTransport &transport) {
      const std::atomic_bool cancelled{true};
      XCTAssertTrue(failure(transport, discovery("https://service.invalid/error"), cancelled) ==
                    NetworkFailure::cancelled);
      cancelOnStart.store(false);
      auto request = discovery("https://service.invalid/cancel", 30s);
      XCTAssertTrue(failure(transport, request, cancelOnStart) == NetworkFailure::cancelled);
      XCTAssertTrue(cancelOnStart.load());
      const auto until = dispatch_time(DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC);
      XCTAssertEqual(dispatch_semaphore_wait(cancellationStopped, until), 0L);
    }];
}

- (void)testExpiredDeadlineStalledRequestAndURLSessionFailures {
    [self onWorker:^(NetworkTransport &transport) {
      XCTAssertTrue(failure(transport, discovery("https://service.invalid/error", 0ms)) ==
                    NetworkFailure::timeout);
      XCTAssertTrue(failure(transport, discovery("https://service.invalid/stall", 200ms)) ==
                    NetworkFailure::timeout);
      XCTAssertTrue(failure(transport, discovery("https://service.invalid/timeout")) ==
                    NetworkFailure::timeout);
      XCTAssertTrue(failure(transport, discovery("https://service.invalid/offline")) ==
                    NetworkFailure::unavailable);
    }];
}

- (void)testRejectsNonHTTPAndSecretBearingEndpoints {
    [self onWorker:^(NetworkTransport &transport) {
      for (const auto *url :
           {"ftp://service.invalid/", "https:///missing", "https://user:pass@service.invalid/",
            "https://@service.invalid/", "https://user%40service.invalid/",
            "http://service.invalid:/", "https://service.invalid/?key=unused",
            "https://service.invalid/#fragment", "http://service.invalid:0/",
            "http://service.invalid:65536/", "https://service.invalid/\n"}) {
          XCTAssertTrue(failure(transport, discovery(url)) == NetworkFailure::protocol);
      }
    }];
}

- (void)testServiceXMLPreservesVoidNodesAndAttributeBytes {
    try {
        const auto doc =
            decodeReply("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                        "<response><services status=\"0\" extra=\"\">\n"
                        "  <item name=\"first\" url=\"https://service.invalid/base%20path\"/>\n"
                        "  <item name=\"second\" url=\"http://other.invalid/\"/>\n"
                        "</services></response>");
        const auto &root = doc.root;
        XCTAssertTrue(root.name == "response");
        XCTAssertEqual(root.children.size(), 1u);
        const auto &services = root.children.at(0);
        XCTAssertTrue(services.name == "services");
        XCTAssertTrue(services.attributes.at("status") == terminated("0"));
        XCTAssertTrue(services.attributes.at("extra") == terminated(""));
        XCTAssertEqual(services.children.size(), 2u);
        const auto &first = services.children.at(0);
        const auto &second = services.children.at(1);
        for (const auto *node : {&root, &services, &first, &second})
            XCTAssertTrue(node->type == 1 && !node->array && node->value.empty());
        XCTAssertTrue(first.name == "item" && second.name == "item");
        XCTAssertTrue(first.attributes.at("name") == terminated("first"));
        XCTAssertTrue(first.attributes.at("url") ==
                      terminated("https://service.invalid/base%20path"));
        XCTAssertTrue(second.attributes.at("name") == terminated("second"));
    } catch (const std::exception &error) {
        XCTFail(@"Unexpected discovery XML error %s", error.what());
    }
}

- (void)testPluginListWithEscapedParametersAndLocalEndpoints {
    try {
        const auto doc = decodeReply(
            "<?xml version='1.0' encoding='UTF-8'?><response><services expire='600' method='get' mode='0' status='0'>"
            "<item name='local2' url='http://10.9.0.19:18083/service/?a=1&amp;b=2'/>"
            "<item name='ntp' url='ntp://clock.invalid/'/></services></response>");
        const auto &items = doc.root.children.at(0).children;
        XCTAssertEqual(items.size(),2u);
        XCTAssertTrue(items.at(0).attributes.at("url") == terminated("http://10.9.0.19:18083/service/?a=1&b=2"));
    } catch (const std::exception &e) {
        XCTFail(@"Service URL decoding: %s", e.what());
    }
}

- (void)testServiceXMLLeavesStatusToCaller {
    try {
        const auto omitted = decodeReply("<response><services/></response>");
        XCTAssertTrue(omitted.root.children.at(0).attributes.empty());
        const auto other = decodeReply("<response><services status='17'/></response>");
        XCTAssertTrue(other.root.children.at(0).attributes.at("status") == terminated("17"));
    } catch (const std::exception &error) {
        XCTFail(@"Unexpected discovery status error %s", error.what());
    }
}

- (void)testServiceXMLRejectsMalformedOrUnexpectedTree {
    for (const auto *text : {
             "",
             "<response/>",
             "<services/>",
             "<response><services></response>",
             "<response><services/></response>trailing",
             "<response><services/></response><response><services/></response>",
             "<response><services/><services/></response>",
             "<response><services>text</services></response>",
             "<response><services><other/></services></response>",
             "<response><services><item url='a'/></services></response>",
             "<response><services><item name='a'/></services></response>",
             "<response><services><item name='a' url='b'><item name='c' url='d'/>"
             "</item></services></response>",
             "<response><services status='0' status='1'/></response>",
             "<response xmlns='urn:example'><services/></response>",
         }) {
        XCTAssertTrue(rejectsReply(text), @"Expected rejection of %s", text);
    }
}

- (void)testServiceXMLRejectsDeclarationsReferencesAndNonASCII {
    for (const auto *text : {
             "<!DOCTYPE response><response><services/></response>",
             "<!DOCTYPE response SYSTEM 'urn:example'><response><services/></response>",
             "<!DOCTYPE response [<!ENTITY a 'value'>]><response><services "
             "extra='&a;'/></response>",
             "<response><services extra='&custom;'/></response>",
             "<response><services extra='&#65;'/></response>",
             "<response><services><![CDATA[value]]></services></response>",
             "<response><services extra='\xc3\xa9'/></response>",
             "<?xml version='1.0' encoding='UTF-7'?><response><services/></response>",
         }) {
        XCTAssertTrue(rejectsReply(text), @"Expected rejection of %s", text);
    }
    std::string embeddedNul = "<response><services/></response>";
    embeddedNul.push_back('\0');
    XCTAssertTrue(rejectsReply(embeddedNul));
}

- (void)testServiceXMLByteAndAttributeLimits {
    std::string padded = "<response><services/></response>";
    padded.resize(limit, ' ');
    XCTAssertFalse(rejectsReply(padded));
    padded.push_back(' ');
    XCTAssertTrue(rejectsReply(padded));

    std::string prefix = "<response><services";
    for (int i = 0; i < 16; ++i)
        prefix += " a" + std::to_string(i) + "='a'";
    XCTAssertFalse(rejectsReply(prefix + "/></response>"));
    XCTAssertTrue(rejectsReply(prefix + " extra='b'/></response>"));
}

- (void)testServiceXMLItemLimit {
    std::string prefix = "<response><services>";
    const std::string item = "<item name='a' url='http://service.invalid/'/>";
    for (int i = 0; i < 4096; ++i)
        prefix += item;
    try {
        const auto doc = decodeReply(prefix + "</services></response>");
        XCTAssertEqual(doc.root.children.at(0).children.size(), 4096u);
    } catch (const std::exception &error) {
        XCTFail(@"Unexpected discovery item limit error %s", error.what());
    }
    XCTAssertTrue(rejectsReply(prefix + item + "</services></response>"));
}
@end
