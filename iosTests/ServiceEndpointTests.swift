import XCTest
@testable import RBiOS

final class ServiceEndpointTests: XCTestCase {
    func testDiscoveryAndCabinetParticipationHaveSeparateResults() {
        var report: [String: Any] = [
            "discoverySummary": "HTTP 200 / 22 services received.",
            "serviceBootCode": 2003, "gameInterfaceChecked": true,
            "gameNetworkReturned": false, "trackerSubmissionUnavailable": true
        ]
        let prior = ServiceViewController.startupSummary(report)
        XCTAssertTrue(prior.contains("HTTP 200 / 22 services"))
        XCTAssertTrue(prior.contains("Local IPv4 · unavailable"))
        XCTAssertTrue(prior.contains("EA3 2003"))
        XCTAssertTrue(prior.contains("No pcbtracker request was sent"))
        report["gameNetworkReturned"] = true
        let attached = ServiceViewController.startupSummary(report)
        XCTAssertTrue(attached.contains("Local IPv4 · available"))
        XCTAssertTrue(attached.contains("No pcbtracker request was sent"))
        report["trackerSummary"] = "The service list omitted pcbtracker."
        let missing = ServiceViewController.startupSummary(report)
        XCTAssertTrue(missing.contains("omitted pcbtracker"))
        XCTAssertFalse(missing.contains("registration is not implemented"))
        report["trackerSummary"] = "No resolved pcbtracker endpoint in the EA3 table."
        XCTAssertTrue(ServiceViewController.startupSummary(report).contains("No resolved pcbtracker"))
        report["trackerSubmissionUnavailable"] = false
        XCTAssertFalse(ServiceViewController.startupSummary(report).contains("No pcbtracker"))
        report["discoverySummary"] = "Service request failed (HTTP 503)."
        report["serviceBootCode"] = 2002
        XCTAssertTrue(ServiceViewController.startupSummary(report).contains("HTTP 503"))
        XCTAssertEqual(ServiceViewController.startupSummary([:]), "")
    }

    func testSavedReleaseAddressReachesDiscoveryAndExplicitOfflineWins() throws {
        let suite = UUID().uuidString
        let defaults = try XCTUnwrap(UserDefaults(suiteName: suite))
        defer { defaults.removePersistentDomain(forName: suite) }
        let settings = ServiceEndpoint(defaults: defaults)
        XCTAssertNil(settings.discoveryURL)
        defaults.set("10.9.0.19:18083", forKey: "remoteEndpoint")
        XCTAssertEqual(settings.discoveryURL?.absoluteString, ServiceEndpoint.suggested)
        defaults.set(0, forKey: "serverMode")
        XCTAssertNil(settings.discoveryURL)
        XCTAssertFalse(settings.useForDiscovery("bad host"))
        XCTAssertNil(settings.discoveryURL)
        XCTAssertTrue(settings.useForDiscovery("service.invalid/path"))
        XCTAssertEqual(settings.discoveryURL?.absoluteString, "http://service.invalid/path")
        XCTAssertTrue(settings.useForDiscovery(""))
        XCTAssertNil(settings.discoveryURL)
    }

    func testNormalizesHostAndSchemeAndPreservesBasePath() {
        XCTAssertEqual(ServiceEndpoint.suggested, "http://10.9.0.19:18083/")
        let cases = [
            (" 10.9.0.19:18083 ", ServiceEndpoint.suggested),
            ("localhost", "http://localhost/"),
            ("HTTP://localhost:1", "http://localhost:1/"),
            ("hTtPs://service.invalid", "https://service.invalid/"),
            ("api-2.service.invalid:65535/base/V1", "http://api-2.service.invalid:65535/base/V1"),
            ("https://service.invalid:443/a%20b/", "https://service.invalid:443/a%20b/")
        ]
        for (input, expected) in cases {
            XCTAssertEqual(ServiceEndpoint.parse(input)?.absoluteString, expected, input)
            XCTAssertEqual(ServiceEndpoint.parse(expected)?.absoluteString, expected, expected)
        }
    }

    func testBracketedIPv6Loopback() throws {
        let loopback = "[::1]"
        let bare = try XCTUnwrap(ServiceEndpoint.parse(loopback))
        XCTAssertEqual(bare.scheme, "http")
        XCTAssertNil(bare.port)
        XCTAssertEqual(bare.path, "/")
        let explicit = try XCTUnwrap(ServiceEndpoint.parse("https://\(loopback):80/base"))
        XCTAssertEqual(explicit.scheme, "https")
        XCTAssertEqual(explicit.port, 80)
        XCTAssertEqual(explicit.path, "/base")
    }

    func testRejectsInvalidHostsAndPorts() {
        let longLabel = String(repeating: "a", count: 64)
        let longName = String(repeating: String(longLabel.dropLast()) + ".", count: 4) + "invalid"
        for input in [
            "", "   ", "http://", "https:///base", ":80", "http://:80/", ".", ".invalid",
            "a..invalid", "-a.invalid", "a-.invalid", "a_b.invalid", "a b.invalid",
            "\(longLabel).invalid", longName, "%6cocalhost", "localhost%3A80",
            "10.9.0.256", "127.1", "10.9.00.19", "0x0a.9.0.19", "0x7f000001",
            "::1", "::1:80", "[::1", "[:::1]", "[localhost]", "[::1]localhost",
            "localhost:", "localhost:/base", "localhost:0", "localhost:65536",
            "localhost:-1", "localhost:+80", "localhost:80:90", "localhost:abc",
            "localhost:999999999999999999999999", "[::1]:", "[::1]:65536"
        ] {
            XCTAssertNil(ServiceEndpoint.parse(input), input)
        }
    }

    func testRejectsAmbiguousURLsAndNonBaseComponents() {
        for input in [
            "ftp://service.invalid/", "http:/localhost", "//localhost", "http://https://localhost",
            "http://@localhost", "https://:@localhost/", "localhost@service.invalid",
            "localhost?", "localhost/base?x=1", "localhost#", "https://localhost/base#part",
            "localhost\\base", "localhost/a b", "\tlocalhost", "localhost\n", "local\rhost",
            "localhost/\u{0}", "localhost/%0D%0a", "localhost/%E2%80%A8", "localhost/%5c", "localhost/a%2Fb",
            "localhost/%", "localhost/%xy", "localhost//base", "localhost/./base",
            "localhost/base/..", "localhost/%2e%2E/base"
        ] {
            XCTAssertNil(ServiceEndpoint.parse(input), input.debugDescription)
        }
    }

    func testReadsExistingSettingWithoutRewritingIt() throws {
        let suite = UUID().uuidString
        let defaults = try XCTUnwrap(UserDefaults(suiteName: suite))
        defer { defaults.removePersistentDomain(forName: suite) }
        let endpoint = ServiceEndpoint(defaults: defaults)
        XCTAssertNil(endpoint.url)
        XCTAssertNil(defaults.object(forKey: "remoteEndpoint"))
        defaults.set("localhost:80", forKey: "remoteEndpoint")
        XCTAssertEqual(endpoint.url?.absoluteString, "http://localhost:80/")
        XCTAssertEqual(defaults.string(forKey: "remoteEndpoint"), "localhost:80")
        defaults.set("localhost:0", forKey: "remoteEndpoint")
        XCTAssertNil(endpoint.url)
        XCTAssertEqual(defaults.string(forKey: "remoteEndpoint"), "localhost:0")
        XCTAssertNil(defaults.object(forKey: "serverMode"))
    }

    func testSavePersistsOnlyValidChangesAndClearRemovesTheKey() throws {
        let suite = UUID().uuidString
        let defaults = try XCTUnwrap(UserDefaults(suiteName: suite))
        defer { defaults.removePersistentDomain(forName: suite) }
        let endpoint = ServiceEndpoint(defaults: defaults)
        for (mode, empty) in [(0, ""), (1, "   ")] {
            defaults.set(mode, forKey: "serverMode")
            XCTAssertTrue(endpoint.save(" 10.9.0.19:18083 "))
            XCTAssertEqual(defaults.string(forKey: "remoteEndpoint"), ServiceEndpoint.suggested)
            XCTAssertEqual(ServiceEndpoint(defaults: defaults).url?.absoluteString, ServiceEndpoint.suggested)
            XCTAssertEqual(defaults.object(forKey: "serverMode") as? Int, mode)
            XCTAssertFalse(endpoint.save("localhost:65536"))
            XCTAssertFalse(endpoint.save("\n"))
            XCTAssertEqual(defaults.string(forKey: "remoteEndpoint"), ServiceEndpoint.suggested)
            XCTAssertEqual(endpoint.url?.absoluteString, ServiceEndpoint.suggested)
            XCTAssertEqual(defaults.object(forKey: "serverMode") as? Int, mode)
            XCTAssertTrue(endpoint.save(empty))
            XCTAssertNil(defaults.object(forKey: "remoteEndpoint"))
            XCTAssertNil(endpoint.url)
            XCTAssertEqual(defaults.object(forKey: "serverMode") as? Int, mode)
        }
    }
}
