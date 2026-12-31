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
        wait(for: [saved], timeout: 25)
        let file = try String(contentsOf: folder.appendingPathComponent("RBiOS.log"), encoding: .utf8)
        XCTAssertEqual(file, log.snapshot)
        XCTAssertTrue(file.contains(StartupDiagnostics.build))
        XCTAssertTrue(file.contains("AVS <game>"))
        XCTAssertFalse(file.contains("private"))
        XCTAssertFalse(file.contains("abcdef0123456789"))
        XCTAssertFalse(log.sharing)
    }

    func testNativeCheckpointsAreSavedInOrderAndScopedToOneRun() throws {
        let folder = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: folder) }
        let logs = StartupDiagnostics()
        logs.begin(in: folder)
        let old = logs.checkpointHandler()
        logs.begin(in: folder)
        let current = logs.checkpointHandler()
        let saved = expectation(description: "Worker checkpoint written before boot completes")
        logs.onChange = {
            guard let file = try? String(contentsOf: folder.appendingPathComponent("RBiOS.log"), encoding: .utf8),
                  file.contains("Response received"), file == logs.snapshot else { return }
            logs.onChange = nil
            saved.fulfill()
        }
        DispatchQueue.global(qos: .userInitiated).async {
            old("Stale worker")
            current("Preparing CFNetwork")
            current("Response received token=private")
        }
        wait(for: [saved], timeout: 10)
        let file = try String(contentsOf: folder.appendingPathComponent("RBiOS.log"), encoding: .utf8)
        XCTAssertFalse(file.contains("Stale worker"))
        XCTAssertFalse(file.contains("private"))
        let first = try XCTUnwrap(file.range(of: "Preparing CFNetwork"))
        let second = try XCTUnwrap(file.range(of: "Response received"))
        XCTAssertTrue(first.upperBound < second.lowerBound)
        XCTAssertEqual(logs.snapshot, file)
    }

    func testHTTPListenerServesCurrentLog() throws {
        let logs = StartupDiagnostics()
        let folder = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        defer { logs.stop(); try? FileManager.default.removeItem(at: folder) }
        let saved = expectation(description: "Initial write finished before cleanup")
        logs.onChange = { [weak logs] in
            logs?.onChange = nil
            saved.fulfill()
        }
        // HTTP serves the in-memory snapshot. Exercise it even when the
        // utility queue has not yet finished the atomic file write.
        logs.begin(in: folder)
        XCTAssertTrue(logs.snapshot.contains(StartupDiagnostics.build))
        let expected = Data(logs.snapshot.utf8)
        let served = expectation(description: "Read local HTTP log")
        logs.startLoopback { error in
            guard error == nil, let address = logs.address, let url = URL(string: address) else {
                XCTFail(error ?? "Missing log address")
                served.fulfill()
                return
            }
            XCTAssertEqual(url.path, "/")
            URLSession.shared.dataTask(with: url) { data, response, error in
                XCTAssertNil(error)
                XCTAssertEqual((response as? HTTPURLResponse)?.statusCode, 200)
                XCTAssertEqual(data, expected)
                served.fulfill()
            }.resume()
        }
        wait(for: [served, saved], timeout: 25)
        logs.stop()
        XCTAssertFalse(logs.sharing)
        XCTAssertNil(logs.address)
    }

    func testFixedPortListener() throws {
        let key = UUID().uuidString
        let defaults = try XCTUnwrap(UserDefaults(suiteName: key))
        defer { defaults.removePersistentDomain(forName: key) }
        let logs = StartupDiagnostics(defaults: defaults)
        defer { logs.stop() }
        XCTAssertTrue(logs.setPort("18427"))
        let ready = expectation(description: "Fixed port listening")
        logs.startLoopback { error in
            XCTAssertNil(error)
            XCTAssertEqual(logs.address, "http://127.0.0.1:18427/")
            XCTAssertFalse(logs.setPort("8080"))
            ready.fulfill()
        }
        wait(for: [ready], timeout: 25)
    }

    func testFixedPortIsOptIn() throws {
        let key = UUID().uuidString
        let defaults = try XCTUnwrap(UserDefaults(suiteName: key))
        defer { defaults.removePersistentDomain(forName: key) }
        let logs = StartupDiagnostics(defaults: defaults)
        XCTAssertNil(logs.fixedPort)
        XCTAssertTrue(logs.setPort("8080"))
        for bad in ["0", "1023", "65536", "abc"] { XCTAssertFalse(logs.setPort(bad)) }
        let next = StartupDiagnostics(defaults: defaults)
        XCTAssertEqual(next.fixedPort, 8080)
        XCTAssertFalse(next.sharing)
        XCTAssertTrue(next.setPort(""))
        XCTAssertNil(logs.fixedPort)
    }

    func testLogOnlyRoute() {
        func reply(_ line: String) -> String {
            let data = Data((line + "\r\nHost: test\r\n\r\n").utf8)
            return String(decoding: StartupDiagnostics.response(data, log: "trace"), as: UTF8.self)
        }
        XCTAssertTrue(reply("GET / HTTP/1.1").hasSuffix("\r\n\r\ntrace"))
        for line in ["GET /secret HTTP/1.1", "POST / HTTP/1.1", "GET /secret/../prop HTTP/1.1"] {
            XCTAssertTrue(reply(line).hasPrefix("HTTP/1.1 404"))
            XCTAssertFalse(reply(line).contains("trace"))
        }
    }
}
