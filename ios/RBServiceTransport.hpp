#pragma once
#include "rb/Network.hpp"
#import <Foundation/Foundation.h>

namespace rb {
using ServiceCheckpoint = void (^)(NSString *);
// Synchronous, worker-only discovery POST. Only protocolClasses are copied from
// an injected configuration so tests can intercept requests without live I/O.
std::shared_ptr<NetworkTransport>
appleServiceTransport(NSURLSessionConfiguration *configuration = nil,
                      ServiceCheckpoint checkpoint = nil);
} // namespace rb
