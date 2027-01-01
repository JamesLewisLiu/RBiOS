#pragma once
#include "rb/Network.hpp"
#import <Foundation/Foundation.h>

namespace rb {
using ServiceCheckpoint = void (^)(NSString *);

// Returns the observed IPv4 bytes in wire order, or zero without a direct peer.
uint32_t directServicePeerIPv4(NSURL *endpoint, NSURLSessionTaskMetrics *metrics);

// Synchronous, worker-only discovery POST. Only protocolClasses are copied from
// an injected configuration so tests can intercept requests without live I/O.
std::shared_ptr<NetworkTransport>
appleServiceTransport(NSURLSessionConfiguration *configuration = nil,
                      ServiceCheckpoint checkpoint = nil);
} // namespace rb
