#import "../ios/RBGameInterface.hpp"
#import <XCTest/XCTest.h>
#include <arpa/inet.h>
#include <net/if.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <ifaddrs.h>
#include <iterator>

namespace {
struct Interface {
    ifaddrs entry{};
    char name[IFNAMSIZ]{};
    sockaddr_in address{}, mask{};

    Interface(const char *device = "en0", const char *ip = "192.0.2.17",
              const char *netmask = "255.255.255.0") {
        strlcpy(name, device, sizeof(name));
        address.sin_len = mask.sin_len = sizeof(sockaddr_in);
        address.sin_family = mask.sin_family = AF_INET;
        inet_pton(AF_INET, ip, &address.sin_addr);
        inet_pton(AF_INET, netmask, &mask.sin_addr);
        entry.ifa_name = name;
        entry.ifa_flags = IFF_UP | IFF_RUNNING | IFF_BROADCAST;
        entry.ifa_addr = reinterpret_cast<sockaddr *>(&address);
        entry.ifa_netmask = reinterpret_cast<sockaddr *>(&mask);
    }

    rb::AvsInterfaceTable project(const char *host = "service.invalid") const {
        return rb::projectGameInterface(host, &entry);
    }
};
} // namespace

@interface RBGameInterfaceTests : XCTestCase
@end

@implementation RBGameInterfaceTests
- (void)testOfflineAndEmptySnapshot {
    XCTAssertEqual(rb::appleGameInterface(nil).count, 0u);
    XCTAssertEqual(rb::projectGameInterface("192.0.2.1", nullptr).count, 0u);
    Interface wifi;
    XCTAssertEqual(wifi.project(nullptr).count, 0u);
    XCTAssertEqual(wifi.project("").count, 0u);
}

- (void)testSelectorByteOrderAndBounds {
    Interface wifi("en0", "192.0.2.165", "255.255.255.192");
    const auto table = wifi.project();
    decltype(table.records) expected{};
    expected[0] = {
        1,   0,   0,   0,   0, 0, 0, 0, // Present, no hardware identifier
        192, 0,   2,   165,             // IP
        192, 0,   2,   191,             // Directed broadcast
        255, 255, 255, 192,             // Mask
    };
    XCTAssertEqual(table.count, 1u);
    XCTAssertTrue(table.records == expected);

    const unsigned selectors[] = {0, 2, 3};
    for (size_t i = 0; i < std::size(selectors); ++i) {
        std::array<uint8_t, 5> bytes{};
        bytes.fill(0x5a);
        const auto untouched = bytes;
        XCTAssertLessThan(table.read(selectors[i], {bytes.data(), 3}), 0);
        XCTAssertTrue(bytes == untouched);
        XCTAssertEqual(table.read(selectors[i], {bytes.data(), 4}), 4);
        XCTAssertTrue(
            std::equal(bytes.begin(), bytes.begin() + 4, expected[0].begin() + 8 + 4 * i));
        XCTAssertEqual(bytes.back(), 0x5a);
    }
}

- (void)testSubnetBeatsEn0InEitherOrder {
    Interface wifi;
    Interface wired("en12", "198.51.100.74", "255.255.255.192");
    const auto wifiOnly = wifi.project();
    const auto wiredOnly = wired.project();
    XCTAssertEqual(wiredOnly.count, 1u);
    XCTAssertTrue(wifiOnly.records != wiredOnly.records);
    wifi.entry.ifa_next = &wired.entry;
    XCTAssertTrue(wifi.project("198.51.100.95").records == wiredOnly.records);
    XCTAssertTrue(wifi.project("198.51.100.62").records == wifiOnly.records);
    wifi.entry.ifa_next = nullptr;
    wired.entry.ifa_next = &wifi.entry;
    XCTAssertTrue(wired.project("198.51.100.95").records == wiredOnly.records);
    XCTAssertTrue(wired.project().records == wifiOnly.records);
    XCTAssertTrue(wired.project("2001:db8::1").records == wifiOnly.records);
}

- (void)testScansPastTableCapacityAndPublishesOnlyOneRecord {
    Interface rows[6];
    for (size_t i = 0; i + 1 < std::size(rows); ++i) {
        rows[i].name[2] = char('1' + i);
        rows[i].entry.ifa_next = &rows[i + 1].entry;
    }
    inet_pton(AF_INET, "203.0.113.9", &rows[5].address.sin_addr);
    const auto table = rows[0].project();
    XCTAssertEqual(table.count, 1u);
    XCTAssertTrue(table.records == rows[5].project().records);
    rows[5].entry.ifa_flags &= ~IFF_RUNNING;
    XCTAssertEqual(rows[0].project().records[0][8], 192);
}

- (void)testOnlyActiveEthernetAndWifi {
    for (const char *name : {"lo0", "pdp_ip0", "utun0", "awdl0", "en", "en1x"}) {
        Interface row(name);
        XCTAssertEqual(row.project().count, 0u);
    }
    Interface row;
    const unsigned active = IFF_UP | IFF_RUNNING | IFF_BROADCAST;
    for (unsigned flags : {active & ~IFF_UP, active & ~IFF_RUNNING, active | IFF_LOOPBACK,
                           active | IFF_POINTOPOINT}) {
        row.entry.ifa_flags = flags;
        XCTAssertEqual(row.project().count, 0u);
    }
    row.entry.ifa_flags = active;
    std::memset(row.name + 2, '0', sizeof(row.name) - 2);
    XCTAssertEqual(row.project().count, 0u);
    row.entry.ifa_name = nullptr;
    XCTAssertEqual(row.project().count, 0u);
}

- (void)testRequiresUsableUnicastAndContiguousMask {
    for (const char *ip : {"0.0.0.0", "127.0.0.1", "169.254.1.2", "224.0.0.1", "255.255.255.255",
                           "192.0.2.0", "192.0.2.255"}) {
        Interface row("en0", ip);
        XCTAssertEqual(row.project().count, 0u);
    }
    for (const char *mask : {"0.0.0.0", "255.0.255.0", "255.255.255.254", "255.255.255.255"}) {
        Interface row("en0", "192.0.2.17", mask);
        XCTAssertEqual(row.project().count, 0u);
    }
}

- (void)testAddressAndMaskLengthsAndFamilies {
    Interface row;
    const auto full = row.project();
    row.mask.sin_family = AF_UNSPEC;
    row.mask.sin_len = offsetof(sockaddr_in, sin_addr) + 3;
    row.mask.sin_addr.s_addr = htonl(0xffffffff);
    XCTAssertTrue(row.project().records == full.records);
    row.mask.sin_len = offsetof(sockaddr_in, sin_addr);
    XCTAssertEqual(row.project().count, 0u);
    row.mask.sin_len = sizeof(sockaddr_in);
    row.mask.sin_addr.s_addr = htonl(0xffffff00);
    row.mask.sin_family = AF_INET6;
    XCTAssertEqual(row.project().count, 0u);
    row.entry.ifa_netmask = nullptr;
    XCTAssertEqual(row.project().count, 0u);

    Interface other;
    other.address.sin_family = AF_INET6;
    XCTAssertEqual(other.project().count, 0u);
    other.address.sin_family = AF_INET;
    other.address.sin_len = offsetof(sockaddr_in, sin_addr) + 3;
    XCTAssertEqual(other.project().count, 0u);
    other.entry.ifa_addr = nullptr;
    XCTAssertEqual(other.project().count, 0u);
}
@end
