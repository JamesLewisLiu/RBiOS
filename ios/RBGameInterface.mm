#import "RBGameInterface.hpp"
#include <arpa/inet.h>
#include <net/if.h>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <ifaddrs.h>
#include <memory>
#include <string_view>
#include <utility>

namespace rb {
namespace {
uint32_t ipv4Mask(const sockaddr *mask) {
    // BSD masks can omit trailing zero octets and inherit the address family.
    constexpr size_t offset = offsetof(sockaddr_in, sin_addr);
    if (!mask || mask->sa_len <= offset ||
        (mask->sa_family != AF_INET && mask->sa_family != AF_UNSPEC))
        return 0;
    uint32_t bits = 0;
    std::memcpy(&bits, reinterpret_cast<const uint8_t *>(mask) + offset,
                std::min(sizeof(bits), mask->sa_len - offset));
    return ntohl(bits);
}

bool usableAddress(uint32_t ip, uint32_t mask) {
    if (IN_ZERONET(ip) || IN_LOOPBACK(ip) || IN_LINKLOCAL(ip) || IN_MULTICAST(ip) ||
        IN_BADCLASS(ip))
        return false;
    // Require a contiguous prefix and a host distinct from both subnet endpoints.
    const uint32_t hosts = ~mask;
    return mask && !(hosts & (hosts + 1)) && (ip & hosts) && (ip & hosts) != hosts;
}
} // namespace

AvsInterfaceTable projectGameInterface(const char *serviceHost, const ifaddrs *interfaces) {
    if (!serviceHost || !*serviceHost)
        return {};
    in_addr endpoint{};
    const bool numeric = inet_pton(AF_INET, serviceHost, &endpoint) == 1;
    AvsInterfaceTable table{};
    std::pair<bool, bool> best{};
    for (auto *item = interfaces; item; item = item->ifa_next) {
        constexpr unsigned active = IFF_UP | IFF_RUNNING;
        const auto *address = item->ifa_addr;
        if ((item->ifa_flags & active) != active ||
            (item->ifa_flags & (IFF_LOOPBACK | IFF_POINTOPOINT)) || !item->ifa_name || !address ||
            address->sa_len < sizeof(sockaddr_in) || address->sa_family != AF_INET)
            continue;
        const std::string_view name(item->ifa_name, strnlen(item->ifa_name, IFNAMSIZ));
        if (name.size() <= 2 || name.size() == IFNAMSIZ || name.substr(0, 2) != "en" ||
            name.find_first_not_of("0123456789", 2) != std::string_view::npos)
            continue;
        const uint32_t ip = ntohl(reinterpret_cast<const sockaddr_in *>(address)->sin_addr.s_addr);
        const uint32_t mask = ipv4Mask(item->ifa_netmask);
        if (!usableAddress(ip, mask))
            continue;

        const bool sameSubnet = numeric && (ip & mask) == (ntohl(endpoint.s_addr) & mask);
        const std::pair rank{sameSubnet, name == "en0"};
        if (table.count && rank <= best)
            continue;
        best = rank;
        // AVS selectors 0, 2 and 3 read the IP, directed broadcast and mask at +8/+12/+16.
        table.records[0][0] = 1; // 10026150 marks a nonzero IPv4 address present.
        const uint32_t fields[] = {htonl(ip), htonl(ip | ~mask), htonl(mask)};
        std::memcpy(table.records[0].data() + 8, fields, sizeof(fields));
        table.count = 1;
    }
    return table;
}

AvsInterfaceTable appleGameInterface(NSURL *serviceURL) {
    NSString *host = serviceURL.host;
    if (!host.length)
        return {};
    ifaddrs *list = nullptr;
    if (getifaddrs(&list) != 0)
        return {};
    const std::unique_ptr<ifaddrs, decltype(&freeifaddrs)> snapshot(list, freeifaddrs);
    return projectGameInterface(host.UTF8String, snapshot.get());
}
} // namespace rb
