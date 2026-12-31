import Foundation
import UIKit
import XCTest
@testable import RBiOS

private final class ServiceURLProtocol: URLProtocol {
    override class func canInit(with request: URLRequest) -> Bool { true }
    override class func canonicalRequest(for request: URLRequest) -> URLRequest { request }
    override func stopLoading() {}
    override func startLoading() {
        let path = request.url!.path
        XCTAssertEqual(request.url?.host, "probe.invalid")
        XCTAssertEqual(request.httpMethod, "POST")
        XCTAssertEqual(request.value(forHTTPHeaderField: "Content-Type"), "application/octet-stream")
        XCTAssertNil(request.value(forHTTPHeaderField: "Authorization"))
        XCTAssertNil(request.value(forHTTPHeaderField: "Cookie"))
        var body = request.httpBody ?? Data()
        if let input = request.httpBodyStream {
            input.open()
            defer { input.close() }
            var buffer = [UInt8](repeating: 0, count: 512)
            while true {
                let n = input.read(&buffer, maxLength: 512)
                if n <= 0 { break }
                body.append(contentsOf: buffer.prefix(n))
            }
        }
        XCTAssertEqual(String(data: body, encoding: .utf8), """
        <?xml version="1.0" encoding="UTF-8"?>
        <call model="MBR:J:A:A:2019121100"><services method="get"/></call>
        """)
        if path == "/pending" { return }
        if path == "/timeout" {
            client?.urlProtocol(self, didFailWithError: URLError(.timedOut))
            return
        }
        let status = path == "/missing" ? 404 : path == "/redirect" ? 302 : 200
        let reply = HTTPURLResponse(url: request.url!, statusCode: status, httpVersion: "HTTP/1.1",
                                    headerFields: nil)!
        client?.urlProtocol(self, didReceive: reply, cacheStoragePolicy: .notAllowed)
        let data: Data
        switch path {
        case "/html": data = Data("<html>OK</html>".utf8)
        case "/empty": data = Data("<response><services status='0'/></response>".utf8)
        case "/rejected": data = Data("<response><services status='1002'/></response>".utf8)
        case "/large":
            client?.urlProtocol(self, didLoad: Data(repeating: 0, count: ServiceProbe.limit))
            data = Data([0])
        default:
            data = Data("<response><services status='0'><item name='test' url='http://example.invalid/test'/></services></response>".utf8)
        }
        client?.urlProtocol(self, didLoad: data)
        client?.urlProtocolDidFinishLoading(self)
    }
}

final class ServiceProbeTests: XCTestCase {
    private func probe() -> ServiceProbe {
        let config = URLSessionConfiguration.ephemeral
        config.protocolClasses = [ServiceURLProtocol.self]
        return ServiceProbe(configuration: config)
    }
    private func find<T: UIView>(_ view: UIView, _ id: String) -> T? {
        if view.accessibilityIdentifier == id { return view as? T }
        for child in view.subviews {
            if let item: T = find(child, id) { return item }
        }
        return nil
    }
    func testAnonymousProbeRequiresValidServiceItems() throws {
        let cases: [(String, ServiceProbe.Outcome, Int?)] = [
            ("/services", .services(1), 200), ("/html", .invalidReply, 200),
            ("/empty", .empty, 200), ("/rejected", .rejected(1002), 200),
            ("/missing", .http, 404), ("/redirect", .http, 302),
            ("/large", .tooLarge, 200), ("/timeout", .network(URLError.timedOut.rawValue), nil)
        ]
        let client = probe()
        for (path, expected, status) in cases {
            let done = expectation(description: path)
            client.start(url: try XCTUnwrap(URL(string: "https://probe.invalid" + path))) { report in
                XCTAssertEqual(report.outcome, expected)
                XCTAssertEqual(report.http, status)
                XCTAssertGreaterThanOrEqual(report.elapsed, 0)
                XCTAssertFalse(report.summary.contains("invalid/"))
                XCTAssertFalse(report.summary.contains("probe.invalid"))
                done.fulfill()
            }
            wait(for: [done], timeout: 5)
        }
    }
    func testCancelledRunCannotCompleteReplacement() throws {
        let client = probe()
        var outcomes = [ServiceProbe.Outcome]()
        let done = expectation(description: "replacement")
        client.start(url: try XCTUnwrap(URL(string: "http://probe.invalid/pending"))) { outcomes.append($0.outcome) }
        client.cancel()
        client.cancel()
        client.start(url: try XCTUnwrap(URL(string: "http://probe.invalid/services"))) {
            outcomes.append($0.outcome)
            done.fulfill()
        }
        wait(for: [done], timeout: 5)
        XCTAssertEqual(outcomes, [.cancelled, .services(1)])
    }
    func testStartupExposesBothTopBarActions() throws {
        let nav = try XCTUnwrap((UIApplication.shared.delegate as? AppDelegate)?.window?.rootViewController as? UINavigationController)
        let screen = try XCTUnwrap(nav.viewControllers.first as? OriginalBootViewController)
        screen.loadViewIfNeeded()
        let settings = try XCTUnwrap(screen.navigationItem.leftBarButtonItems?.first { $0.accessibilityIdentifier == "service.settings" })
        let test = try XCTUnwrap(screen.navigationItem.rightBarButtonItems?.first { $0.accessibilityIdentifier == "service.test" })
        XCTAssertEqual(settings.title, "Service URL")
        XCTAssertEqual(test.title, "Test Service")
        XCTAssertTrue(settings.isEnabled && test.isEnabled)
        XCTAssertNotNil(settings.action)
        XCTAssertNotNil(test.action)
        XCTAssertTrue(screen.navigationItem.titleView?.accessibilityLabel?.contains(StartupDiagnostics.build) == true)
    }
    func testEditorIsPassiveAndTestIsExplicit() throws {
        let suite = UUID().uuidString
        let defaults = try XCTUnwrap(UserDefaults(suiteName: suite))
        defer { defaults.removePersistentDomain(forName: suite) }
        let store = ServiceEndpoint(defaults: defaults)
        let editor = ServiceViewController(test: false, store: store, probe: probe()) { _ in
            XCTFail("Saving must not start a request")
        }
        editor.loadViewIfNeeded()
        let field: UITextField = try XCTUnwrap(find(editor.view, "service.url"))
        let save: UIButton = try XCTUnwrap(find(editor.view, "service.action"))
        XCTAssertNil(store.url)
        XCTAssertEqual(field.text, ServiceEndpoint.suggested)
        field.text = "invalid host"
        field.sendActions(for: .editingChanged)
        XCTAssertFalse(save.isEnabled)
        field.text = "probe.invalid/services"
        field.sendActions(for: .editingChanged)
        XCTAssertTrue(save.isEnabled)
        save.sendActions(for: .touchUpInside)
        XCTAssertEqual(store.url?.absoluteString, "http://probe.invalid/services")
        let done = expectation(description: "service panel")
        let test = ServiceViewController(test: true, store: store, probe: probe()) { summary in
            XCTAssertTrue(summary.contains("HTTP 200"))
            XCTAssertTrue(summary.contains("Discovered 1 service."))
            done.fulfill()
        }
        test.loadViewIfNeeded()
        test.beginAppearanceTransition(true, animated: false)
        test.endAppearanceTransition()
        wait(for: [done], timeout: 5)
        let result: UILabel = try XCTUnwrap(find(test.view, "service.heading"))
        XCTAssertEqual(result.text, "Service list received")
        let retry: UIButton = try XCTUnwrap(find(test.view, "service.action"))
        XCTAssertEqual(retry.currentTitle, "Test again")
        test.beginAppearanceTransition(false, animated: false)
        test.endAppearanceTransition()
    }
}
