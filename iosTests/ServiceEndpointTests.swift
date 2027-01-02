import XCTest
import UIKit
@testable import RBiOS

final class ServiceEndpointTests: XCTestCase {
    private func contents(of view: UIView) -> [UIView] {
        let children = (view as? UIStackView)?.arrangedSubviews ?? view.subviews
        return [view] + children.flatMap { contents(of: $0) }
    }

    func testCabinetReviewRequiresExplicitBindingAndUnchangedDiscoverySelection() throws {
        let suite = "RBiOS.ServiceEndpointTests.\(#function)"
        let defaults = try XCTUnwrap(UserDefaults(suiteName: suite))
        defer { defaults.removePersistentDomain(forName: suite) }
        let store = ServiceEndpoint(defaults: defaults)
        let editor = ServiceViewController(store: store)
        let controls = contents(of: editor.view)
        let review = try XCTUnwrap(controls.first { $0.accessibilityIdentifier == "service.cabinet" } as? UIButton)
        let url = try XCTUnwrap(controls.first { $0.accessibilityIdentifier == "service.url" } as? UITextField)
        XCTAssertNil(editor.startCabinetSession)
        XCTAssertTrue(review.isHidden)
        editor.startCabinetSession = { _, _ in XCTFail("Save must only enable discovery") }
        XCTAssertTrue(review.isHidden)
        let address = "https://service.invalid:443/a%20b/"
        url.text = address
        url.sendActions(for: .editingChanged)
        XCTAssertTrue(review.isHidden)
        XCTAssertFalse(editor.textFieldShouldReturn(url))
        XCTAssertEqual(store.discoveryURL?.absoluteString, address)

        let saved = ServiceViewController(store: store)
        let savedControls = contents(of: saved.view)
        let button = try XCTUnwrap(savedControls.first { $0.accessibilityIdentifier == "service.cabinet" } as? UIButton)
        let input = try XCTUnwrap(savedControls.first { $0.accessibilityIdentifier == "service.url" } as? UITextField)
        XCTAssertNil(saved.startCabinetSession)
        XCTAssertTrue(button.isHidden)
        saved.startCabinetSession = { _, _ in XCTFail("Editing must never start a session") }
        XCTAssertEqual(button.currentTitle, "Cabinet test session…")
        XCTAssertFalse(button.isHidden)
        for edit in [" " + address, address + "path", "https://service.invalid/a%20b/", ""] {
            input.text = edit
            input.sendActions(for: .editingChanged)
            XCTAssertTrue(button.isHidden)
        }
        input.text = address
        input.sendActions(for: .editingChanged)
        XCTAssertFalse(button.isHidden)
        saved.startCabinetSession = nil
        XCTAssertTrue(button.isHidden)
        saved.startCabinetSession = { _, _ in XCTFail("Offline mode must win") }
        defaults.set(0, forKey: "serverMode")
        button.sendActions(for: .touchUpInside)
        XCTAssertTrue(button.isHidden)
        XCTAssertNil(saved.presentedViewController)
        XCTAssertEqual(store.url?.absoluteString, address)
        XCTAssertNil(store.discoveryURL)
    }

    func testCabinetIdentifierGrammarRejectsInvalidBytesAndIncompleteHex() {
        for invalid in ["", " ", "\t", "\n", "\u{0}", "\u{7f}", "/", ":", "@", "+", "%", "\u{e9}", "\u{ff21}",
                        "................................................"] {
            XCTAssertFalse(CabinetSessionViewController.validIdentifier(invalid, pcb: false))
            XCTAssertFalse(CabinetSessionViewController.validIdentifier(invalid, pcb: true))
        }
        for invalid in ["A", "0a", "aF", "GG", "..", "__", "--", "0F0"] {
            XCTAssertFalse(CabinetSessionViewController.validIdentifier(invalid, pcb: true))
        }
        XCTAssertTrue(CabinetSessionViewController.validIdentifier("._-", pcb: false))
    }

    func testCabinetReviewIsBlankSecureAndRejectsInvalidSubmissionAndReturn() throws {
        let endpoint = try XCTUnwrap(ServiceEndpoint.parse("http://service.invalid:8080/a%20b/"))
        let sheet = CabinetSessionViewController(destination: endpoint) { _ in XCTFail("Unexpected submission") }
        let controls = contents(of: sheet.view)
        let fields = controls.compactMap { $0 as? UITextField }
        let address = try XCTUnwrap(controls.first { $0.accessibilityIdentifier == "session.destination" } as? UILabel)
        let warning = try XCTUnwrap(controls.first { $0.accessibilityIdentifier == "session.httpWarning" } as? UILabel)
        let consent = try XCTUnwrap(controls.first { $0.accessibilityIdentifier == "session.consent" } as? UISwitch)
        let send = try XCTUnwrap(controls.first { $0.accessibilityIdentifier == "session.send" } as? UIButton)
        XCTAssertEqual(address.text, endpoint.absoluteString)
        XCTAssertTrue(warning.text?.contains("Plain HTTP") == true)
        let explanation = controls.compactMap { ($0 as? UILabel)?.text }.joined(separator: " ")
        for phrase in ["pcbtracker.alive", "read-only retrieval of EA3 messages", "automatic retries",
                       "software model, request tag", "stop or retry", "No player login or scores"] {
            XCTAssertTrue(explanation.contains(phrase), "Missing consent disclosure for \(phrase)")
        }
        XCTAssertTrue(controls.contains { $0 is UIScrollView })
        XCTAssertEqual(fields.compactMap { $0.accessibilityLabel },
                       ["PCB ID", "Hardware ID", "Software ID", "Cabinet account ID"])
        XCTAssertEqual(fields.count, 4)
        XCTAssertFalse(consent.isOn)
        XCTAssertFalse(send.isEnabled)
        for field in fields {
            XCTAssertTrue(field.isSecureTextEntry)
            XCTAssertTrue((field.text ?? "").isEmpty)
            XCTAssertNil(field.placeholder)
            XCTAssertTrue((field.textContentType?.rawValue ?? "").isEmpty)
            XCTAssertNil(field.undoManager)
            XCTAssertFalse(field.canPerformAction(#selector(UIResponderStandardEditActions.paste(_:)), withSender: nil))
            XCTAssertFalse(field.canPerformAction(#selector(UIResponderStandardEditActions.copy(_:)), withSender: nil))
            consent.isOn = true
            field.text = "!"
            field.sendActions(for: .editingChanged)
            XCTAssertFalse(consent.isOn)
            XCTAssertFalse(sheet.textFieldShouldReturn(field))
        }
        consent.isOn = true
        consent.sendActions(for: .valueChanged)
        XCTAssertFalse(send.isEnabled)
        send.sendActions(for: .touchUpInside)
        let error = try XCTUnwrap(controls.first { $0.accessibilityIdentifier == "session.error" } as? UILabel)
        XCTAssertFalse(error.isHidden)
        XCTAssertFalse(error.text?.contains("!") == true)
    }

    func testCabinetReviewClearsOnInactivityBackgroundAndCancel() throws {
        let notifications = NotificationCenter()
        let endpoint = try XCTUnwrap(ServiceEndpoint.parse("https://service.invalid/base"))
        let sheet = CabinetSessionViewController(destination: endpoint, notifications: notifications) { _ in
            XCTFail("Clearing a form must never submit it")
        }
        let controls = contents(of: sheet.view)
        XCTAssertFalse(controls.contains { $0.accessibilityIdentifier == "session.httpWarning" })
        let fields = controls.compactMap { $0 as? UITextField }
        let consent = try XCTUnwrap(controls.first { $0.accessibilityIdentifier == "session.consent" } as? UISwitch)
        let send = try XCTUnwrap(controls.first { $0.accessibilityIdentifier == "session.send" } as? UIButton)
        let cancel = try XCTUnwrap(controls.first { $0.accessibilityIdentifier == "session.cancel" } as? UIButton)
        func checkReset(_ clear: () -> Void) {
            for field in fields {
                field.text = "!"
                field.sendActions(for: .editingChanged)
            }
            consent.isOn = true
            clear()
            XCTAssertTrue(fields.allSatisfy { ($0.text ?? "").isEmpty })
            XCTAssertFalse(consent.isOn)
            XCTAssertFalse(send.isEnabled)
        }
        checkReset { notifications.post(name: UIApplication.willResignActiveNotification, object: nil) }
        checkReset { notifications.post(name: UIApplication.didEnterBackgroundNotification, object: nil) }
        checkReset { notifications.post(name: UIScene.willDeactivateNotification, object: nil) }
        checkReset { notifications.post(name: UIScene.didEnterBackgroundNotification, object: nil) }
        checkReset { cancel.sendActions(for: .touchUpInside) }
    }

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
        report["trackerSummary"] = "Cabinet registration declined."
        let declined = ServiceViewController.startupSummary(report)
        XCTAssertTrue(declined.contains("EA3 2003 · Cabinet registration declined."))
        XCTAssertFalse(declined.contains("No pcbtracker request was sent"))
        report["serviceBootCode"] = 0
        report["trackerSummary"] = "Cabinet registration accepted."
        let accepted = ServiceViewController.startupSummary(report)
        XCTAssertTrue(accepted.contains("EA3 · Cabinet registration accepted."))
        XCTAssertFalse(accepted.contains("No pcbtracker request was sent"))
        report["trackerSummary"] = ""
        report["discoverySummary"] = "Service request failed (HTTP 503)."
        report["serviceBootCode"] = 2002
        XCTAssertTrue(ServiceViewController.startupSummary(report).contains("HTTP 503"))
        XCTAssertTrue(ServiceViewController.startupSummary(report).contains("EA3 · status 2002"))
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
