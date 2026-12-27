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

    func testHTTPListenerServesCurrentLog() throws {
        let logs = StartupDiagnostics()
        let folder = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        defer { logs.stop(); try? FileManager.default.removeItem(at: folder) }
        let saved = expectation(description: "Log saved")
        logs.onChange = { saved.fulfill() }
        logs.begin(in: folder)
        wait(for: [saved], timeout: 5)
        logs.onChange = nil
        let served = expectation(description: "Read local HTTP log")
        logs.startLoopback { error in
            guard error == nil, let address = logs.address, let url = URL(string: address) else {
                XCTFail(error ?? "Missing log address")
                served.fulfill()
                return
            }
            let expected = Data(logs.snapshot.utf8)
            URLSession.shared.dataTask(with: url) { data, response, error in
                XCTAssertNil(error)
                XCTAssertEqual((response as? HTTPURLResponse)?.statusCode, 200)
                XCTAssertEqual(data, expected)
                served.fulfill()
            }.resume()
        }
        wait(for: [served], timeout: 25)
        logs.stop()
        XCTAssertFalse(logs.sharing)
        XCTAssertNil(logs.address)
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
