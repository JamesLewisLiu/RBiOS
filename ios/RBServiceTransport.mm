#import "RBServiceTransport.hpp"
#include <algorithm>
#include <arpa/inet.h>
#include <cstring>
#include <pthread.h>
#import <dispatch/dispatch.h>
#include <string_view>
#include <utility>

namespace {
using Clock = std::chrono::steady_clock;
constexpr size_t responseLimit = 256 * 1024;

NSURL *serviceURL(const std::string &endpoint, bool cabinet) {
    // Validate the original authority before Foundation can repair the URL.
    const auto separator = endpoint.find("://");
    if (separator == std::string::npos)
        return nil;
    const auto rest = std::string_view(endpoint).substr(separator + 3);
    const auto authority = rest.substr(0, rest.find('/'));
    if (authority.empty() || authority.back() == ':' ||
        authority.find_first_of("%@") != std::string_view::npos)
        return nil;

    NSString *text = [[NSString alloc] initWithBytes:endpoint.data()
                                              length:endpoint.size()
                                            encoding:NSUTF8StringEncoding];
    if (!text.length || [text rangeOfCharacterFromSet:NSCharacterSet.controlCharacterSet].length ||
        [text rangeOfCharacterFromSet:NSCharacterSet.whitespaceAndNewlineCharacterSet].length ||
        [text containsString:@"\\"])
        return nil;

    NSURLComponents *parts = [NSURLComponents componentsWithString:text];
    NSString *scheme = parts.scheme.lowercaseString;
    if (!([scheme isEqualToString:@"http"] || [scheme isEqualToString:@"https"]) ||
        !parts.host.length || parts.user || parts.password || (!cabinet && parts.query) || parts.fragment ||
        (parts.port && (parts.port.integerValue < 1 || parts.port.integerValue > 65535)))
        return nil;

    NSURL *url = parts.URL;
    return [url.absoluteString isEqualToString:text] ? url : nil;
}
} // namespace

uint32_t rb::directServicePeerIPv4(NSURL *endpoint, NSURLSessionTaskMetrics *metrics) {
    // Only the final transaction can describe the delivered reply. Never fall
    // back to an earlier attempt if the final load lacks a direct address.
    NSURLSessionTaskTransactionMetrics *load = metrics.transactionMetrics.lastObject;
    if (!endpoint || !load || metrics.redirectCount ||
        load.resourceFetchType != NSURLSessionTaskMetricsResourceFetchTypeNetworkLoad ||
        load.isProxyConnection ||
        ![load.request.URL.absoluteString isEqualToString:endpoint.absoluteString] ||
        ![load.response.URL.absoluteString isEqualToString:endpoint.absoluteString])
        return 0;

    NSString *address = load.remoteAddress;
    const char *text = address.UTF8String;
    in_addr peer{};
    if (!text || std::strlen(text) != address.length || inet_pton(AF_INET, text, &peer) != 1)
        return 0;
    return peer.s_addr; // Keep the four octets in memory order.
}

// A session retains its delegate through invalidation. No callback borrows the
// worker's request, cancellation flag or stack, even after an early return.
@interface RBServiceReceiver : NSObject <NSURLSessionDataDelegate> {
  @public
    dispatch_semaphore_t completed;
    rb::NetworkResponse response;
    uint32_t observedPeerIPv4;
    NSError *error;
    BOOL invalidResponse;
    rb::ServiceCheckpoint checkpoint;
}
@end

@implementation RBServiceReceiver
- (instancetype)init {
    if ((self = [super init])) {
        completed = dispatch_semaphore_create(0);
        response.status = 0;
        response.body.reserve(responseLimit);
    }
    return self;
}

- (void)URLSession:(NSURLSession *)session
                   task:(NSURLSessionTask *)task
    didReceiveChallenge:(NSURLAuthenticationChallenge *)challenge
      completionHandler:(void (^)(NSURLSessionAuthChallengeDisposition, NSURLCredential *))finish {
    NSString *method = challenge.protectionSpace.authenticationMethod;
    finish([method isEqualToString:NSURLAuthenticationMethodServerTrust]
               ? NSURLSessionAuthChallengePerformDefaultHandling
               : NSURLSessionAuthChallengeRejectProtectionSpace,
           nil);
}

- (void)URLSession:(NSURLSession *)session
                          task:(NSURLSessionTask *)task
    willPerformHTTPRedirection:(NSHTTPURLResponse *)redirect
                    newRequest:(NSURLRequest *)request
             completionHandler:(void (^)(NSURLRequest *))finish {
    response.status = static_cast<int>(redirect.statusCode);
    finish(nil);
}

- (void)URLSession:(NSURLSession *)session
              dataTask:(NSURLSessionDataTask *)task
    didReceiveResponse:(NSURLResponse *)reply
     completionHandler:(void (^)(NSURLSessionResponseDisposition))finish {
    NSHTTPURLResponse *http = [reply isKindOfClass:NSHTTPURLResponse.class]
        ? (NSHTTPURLResponse *)reply : nil;
    const auto declared = [http valueForHTTPHeaderField:@"Content-Length"].longLongValue;
    if (!http || declared > static_cast<int64_t>(responseLimit) ||
        reply.expectedContentLength > static_cast<int64_t>(responseLimit)) {
        invalidResponse = YES;
        finish(NSURLSessionResponseCancel);
        // A protocol handler may never deliver EOF after a rejected header.
        // Complete on this serial delegate queue without waiting for teardown.
        [task cancel];
        dispatch_semaphore_signal(completed);
        return;
    }
    response.status = static_cast<int>(http.statusCode);
    finish(NSURLSessionResponseAllow);
}

- (void)URLSession:(NSURLSession *)session
          dataTask:(NSURLSessionDataTask *)task
    didReceiveData:(NSData *)data {
    if (invalidResponse || !data.length)
        return;
    if (data.length > responseLimit - response.body.size()) {
        invalidResponse = YES;
        [task cancel];
        dispatch_semaphore_signal(completed);
        return;
    }
    const auto *bytes = static_cast<const uint8_t *>(data.bytes);
    response.body.insert(response.body.end(), bytes, bytes + data.length);
}

- (void)URLSession:(NSURLSession *)session taskIsWaitingForConnectivity:(NSURLSessionTask *)task {
    if (checkpoint) checkpoint(@"EA3 waiting for connectivity. Check Wi-Fi and Local Network access.");
}

- (void)URLSession:(NSURLSession *)session
                          task:(NSURLSessionTask *)task
    didFinishCollectingMetrics:(NSURLSessionTaskMetrics *)metrics {
    if (!invalidResponse)
        observedPeerIPv4 = rb::directServicePeerIPv4(task.originalRequest.URL, metrics);
}

- (void)URLSession:(NSURLSession *)session
                    task:(NSURLSessionTask *)task
    didCompleteWithError:(NSError *)failure {
    if (invalidResponse) return;
    error = failure;
    // A refused redirect can leave the metrics redirect count at zero.
    if (!failure && (response.status < 300 || response.status >= 400))
        response.directPeerIPv4 = observedPeerIPv4;
    dispatch_semaphore_signal(completed);
}
@end

namespace rb {
namespace {
void checkRequest(const NetworkRequest &request, const std::atomic_bool &cancelled) {
    if (cancelled.load())
        throw NetworkError(NetworkFailure::cancelled, "Service request cancelled");
    if (Clock::now() >= request.deadline)
        throw NetworkError(NetworkFailure::timeout, "Service request timed out");
}

class AppleServiceTransport final : public NetworkTransport {
    NSArray<Class> *protocolClasses_;
    ServiceCheckpoint checkpoint_;

    RBServiceReceiver *post(const NetworkRequest &request, const std::atomic_bool &cancelled) {
        const bool cabinet=!request.cabinetHeader.empty();
        NSURL *url = serviceURL(request.endpoint,cabinet);
        if (!url)
            return nil;

        if (checkpoint_) {
            const auto bytes = pthread_get_stacksize_np(pthread_self());
            checkpoint_([NSString stringWithFormat:@"EA3 request preparing CFNetwork on a %zu KiB worker stack",
                         bytes / 1024]);
        }
        auto *config = NSURLSessionConfiguration.ephemeralSessionConfiguration;
        if (protocolClasses_)
            config.protocolClasses = protocolClasses_;
        // Local Network consent may be pending on the first request.
        // The monotonic request deadline still bounds this wait.
        config.waitsForConnectivity = YES;
        config.URLCache = nil;
        config.URLCredentialStorage = nil;
        config.HTTPCookieStorage = nil;
        config.HTTPShouldSetCookies = NO;
        config.HTTPCookieAcceptPolicy = NSHTTPCookieAcceptPolicyNever;

        auto *message = [NSMutableURLRequest requestWithURL:url];
        message.HTTPMethod = @"POST";
        message.HTTPShouldHandleCookies = NO;
        message.cachePolicy = NSURLRequestReloadIgnoringLocalCacheData;
        [message setValue:@"application/octet-stream" forHTTPHeaderField:@"Content-Type"];
        if (cabinet) {
            const auto idBytes=request.cabinetHeader;
            if (idBytes.size()>47 || (idBytes.size()&1) ||
                idBytes.find_first_not_of("0123456789ABCDEF")!=std::string_view::npos) return nil;
            NSString *value=[[NSString alloc] initWithBytes:idBytes.data() length:idBytes.size()
                                                  encoding:NSASCIIStringEncoding];
            if (!value) return nil;
            [message setValue:value forHTTPHeaderField:@"X-PCB-ID"];
            [message setValue:@"none" forHTTPHeaderField:@"X-Compress"];
        }
        message.HTTPBody = [NSData dataWithBytes:request.body.data() length:request.body.size()];
        const auto now = Clock::now();
        if (cancelled.load() || now >= request.deadline)
            return nil;
        message.timeoutInterval = std::chrono::duration<double>(request.deadline - now).count();
        config.timeoutIntervalForResource = message.timeoutInterval;

        auto *receiver = [[RBServiceReceiver alloc] init];
        receiver->checkpoint = checkpoint_;
        // A nil delegate queue gives this one task its own serial callback queue.
        auto *session = [NSURLSession sessionWithConfiguration:config
                                                      delegate:receiver
                                                 delegateQueue:nil];
        auto *task = [session dataTaskWithRequest:message];
        if (!cancelled.load() && Clock::now() < request.deadline) {
            [task resume];
            if (checkpoint_) checkpoint_(@"EA3 request task started");
        }
        // URLSession's inactivity timeout alone cannot bound a trickling reply.
        while (!cancelled.load()) {
            const auto current = Clock::now();
            if (current >= request.deadline)
                break;
            const auto slice = std::min<Clock::duration>(request.deadline - current,
                                                         std::chrono::milliseconds(10));
            const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(slice).count();
            if (!dispatch_semaphore_wait(receiver->completed,
                                         dispatch_time(DISPATCH_TIME_NOW, ns))) {
                if (receiver->invalidResponse) [session invalidateAndCancel];
                else [session finishTasksAndInvalidate];
                return receiver;
            }
        }
        [session invalidateAndCancel];
        return nil;
    }

  public:
    AppleServiceTransport(NSURLSessionConfiguration *configuration, ServiceCheckpoint checkpoint)
        : protocolClasses_([configuration.protocolClasses copy]), checkpoint_([checkpoint copy]) {}

    NetworkResponse send(const NetworkRequest &request,
                         const std::atomic_bool &cancelled) override {
        checkRequest(request, cancelled);
        if (NSThread.isMainThread)
            throw NetworkError(NetworkFailure::unavailable, "Service request requires a worker");
        RBServiceReceiver *receiver;
        @autoreleasepool {
            receiver = post(request, cancelled);
            if (checkpoint_ && !cancelled.load()) {
                if (!receiver) {
                    checkpoint_(Clock::now() >= request.deadline
                        ? @"EA3 request timed out. Check Wi-Fi and Local Network access."
                        : @"EA3 service endpoint unavailable");
                } else if (receiver->invalidResponse) {
                    checkpoint_(@"EA3 request rejected an invalid or oversized HTTP response");
                } else if (receiver->error) {
                    // Never include the failing URL, headers or body in shared logs.
                    checkpoint_([NSString stringWithFormat:@"EA3 transport error %ld. Check the server and Local Network access.",
                                 (long)receiver->error.code]);
                } else {
                    checkpoint_([NSString stringWithFormat:@"EA3 HTTP %d, %zu bytes received",
                                 receiver->response.status, receiver->response.body.size()]);
                }
            }
        }
        checkRequest(request, cancelled);
        if (!receiver)
            throw NetworkError(NetworkFailure::protocol, "Invalid service endpoint");
        if (receiver->invalidResponse)
            throw NetworkError(NetworkFailure::protocol, "Invalid or oversized service response");
        NSError *error = receiver->error;
        if (error) {
            if ([error.domain isEqualToString:NSURLErrorDomain]) {
                if (error.code == NSURLErrorTimedOut)
                    throw NetworkError(NetworkFailure::timeout, "Service request timed out");
                if (error.code == NSURLErrorCancelled)
                    throw NetworkError(NetworkFailure::cancelled, "Service request cancelled");
            }
            throw NetworkError(NetworkFailure::unavailable, "Service request failed");
        }
        if (!receiver->response.status)
            throw NetworkError(NetworkFailure::protocol, "Missing HTTP response");
        return std::move(receiver->response);
    }
};
} // namespace

std::shared_ptr<NetworkTransport> appleServiceTransport(NSURLSessionConfiguration *configuration,
                                                       ServiceCheckpoint checkpoint) {
    return std::make_shared<AppleServiceTransport>(configuration,checkpoint);
}
} // namespace rb
