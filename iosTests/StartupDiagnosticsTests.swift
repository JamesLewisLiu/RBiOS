import XCTest
@testable import RBiOS

final class StartupDiagnosticsTests: XCTestCase {
    func testLogFileAndRedaction() throws {
        let log = StartupDiagnostics()
        let folder = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: folder) }
        let saved = expectation(description: "Both snapshots saved")
        saved.expectedFulfillmentCount = 2
        log.onChange = { saved.fulfill() }
        log.begin(in: folder)
        log.record("AVS \(folder.path) card_id=private abcdef0123456789")
        wait(for: [saved], timeout: 5)
        let file = try String(contentsOf: folder.appendingPathComponent("RBiOS.log"), encoding: .utf8)
        XCTAssertEqual(file, log.snapshot)
        XCTAssertTrue(file.contains(StartupDiagnostics.build))
        XCTAssertTrue(file.contains("AVS <game>"))
        XCTAssertFalse(file.contains("private"))
        XCTAssertFalse(file.contains("abcdef0123456789"))
        XCTAssertFalse(log.sharing)
    }

    func testLogOnlyRoute() {
        func reply(_ line: String) -> String {
            let data = Data((line + "\r\nHost: test\r\n\r\n").utf8)
            return String(decoding: StartupDiagnostics.response(data, path: "/secret", log: "trace"), as: UTF8.self)
        }
        XCTAssertTrue(reply("GET /secret HTTP/1.1").hasSuffix("\r\n\r\ntrace"))
        for line in ["GET / HTTP/1.1", "POST /secret HTTP/1.1", "GET /secret/../prop HTTP/1.1"] {
            XCTAssertTrue(reply(line).hasPrefix("HTTP/1.1 404"))
            XCTAssertFalse(reply(line).contains("trace"))
        }
    }
}
