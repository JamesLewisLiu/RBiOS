#pragma once
#include "rb/AvsNetworkBootstrap.hpp"
#import <Foundation/Foundation.h>

struct ifaddrs;

namespace rb {
// A nil Service URL keeps offline startup independent of the device's interfaces.
AvsInterfaceTable appleGameInterface(NSURL *serviceURL);

// Select one IPv4 record from a borrowed snapshot without resolving the host.
AvsInterfaceTable projectGameInterface(const char *serviceHost, const ifaddrs *interfaces);
} // namespace rb
