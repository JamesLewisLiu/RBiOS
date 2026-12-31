import Foundation
import Network
import Darwin

final class StartupDiagnostics {
    static let build: String = {
        let info = Bundle.main.infoDictionary ?? [:]
        let number = info["CFBundleVersion"] as? String ?? "?"
        let commit = info["RBiOSCommit"] as? String ?? "local"
        return "Build #\(number) | Git \(commit.prefix(7))"
    }()

    private let writer = DispatchQueue(label: "rb.startup.log", qos: .utility)
    private let logLock = NSLock()
    private var generation = UUID()
    private var contents = ""
    var snapshot: String {
        logLock.lock()
        defer { logLock.unlock() }
        return contents
    }
    private var directory: URL?
    private var listener: NWListener?
    private var clients = [ObjectIdentifier: NWConnection]()
    private let defaults: UserDefaults
    private static let portKey = "startupLogHTTPPort"

    init(defaults: UserDefaults = .standard) {
        self.defaults = defaults
    }

    var fixedPort: UInt16? {
        let value = defaults.integer(forKey: Self.portKey)
        return value >= 1024 ? UInt16(exactly: value) : nil
    }

    @discardableResult
    func setPort(_ input: String) -> Bool {
        guard !sharing else { return false }
        let value = input.trimmingCharacters(in: .whitespacesAndNewlines)
        if value.isEmpty {
            defaults.removeObject(forKey: Self.portKey)
            return true
        }
        guard let port = UInt16(value), port >= 1024 else { return false }
        defaults.set(Int(port), forKey: Self.portKey)
        return true
    }
    private(set) var address: String?
    private(set) var fileStatus = "Select a game directory to save logs."
    var onChange: (() -> Void)?
    var sharing: Bool { listener != nil }

    func begin(in folder: URL) {
        if directory != folder { stop() }
        logLock.lock()
        if directory != folder { contents = "" }
        directory = folder
        generation = UUID()
        logLock.unlock()
        record("Starting original startup")
    }

    func record(_ message: String) {
        fileStatus = directory == nil ? "Select a game directory to save logs." : "Saving RBiOS.log..."
        append(message, for: nil)
    }

    // Construct on the main queue, then pass this closure to the exact native
    // launch. A worker from an earlier launch cannot write to a new directory.
    func checkpointHandler() -> (String) -> Void {
        let launch = generation
        return { [weak self] message in self?.append(message, for: launch) }
    }

    private func append(_ message: String, for expected: UUID?) {
        // Keep snapshot updates and queue insertion in one order across the
        // AVS owner, EA3 worker and main thread. Never join the main queue here.
        logLock.lock()
        guard let folder = directory, expected == nil || expected == generation else {
            logLock.unlock()
            return
        }
        let launch = generation
        let stamp = ISO8601DateFormatter().string(from: Date())
        let safe = Self.redact(message, folder: folder)
        contents = String((contents + "[\(stamp)] \(Self.build)\n\(safe)\n\n").suffix(131072))
        let data = Data(contents.utf8)
        let saved = expected != nil && !Thread.isMainThread ? DispatchSemaphore(value: 0) : nil
        let scoped = folder.startAccessingSecurityScopedResource()
        writer.async { [weak self] in
            defer {
                if scoped { folder.stopAccessingSecurityScopedResource() }
                saved?.signal()
            }
            let status: String
            do {
                try data.write(to: folder.appendingPathComponent("RBiOS.log"), options: .atomic)
                status = "Saved RBiOS.log in the game directory."
            } catch {
                status = "Cannot save RBiOS.log. \(error.localizedDescription)"
            }
            DispatchQueue.main.async { [weak self] in
                guard let self = self, self.generation == launch else { return }
                self.fileStatus = status
                self.onChange?()
            }
        }
        logLock.unlock()
        // Bound a slow file provider without holding any locks. UI entries
        // stay asynchronous. Checkpoints normally reach disk before continuing.
        _ = saved?.wait(timeout: .now() + .milliseconds(250))
    }

    static func redact(_ text: String, folder: URL) -> String {
        text.replacingOccurrences(of: folder.path, with: "<game>")
            .replacingOccurrences(of: #"(?i)\b[0-9a-f]{16,}\b"#, with: "<redacted>", options: .regularExpression)
            .replacingOccurrences(of: #"(?i)(card[_ -]?id|token|password|refid)\s*[:=]\s*\S+"#,
                                  with: "<redacted>", options: .regularExpression)
    }

    private static func wifiAddress() -> String? {
        var head: UnsafeMutablePointer<ifaddrs>?
        guard getifaddrs(&head) == 0, let first = head else { return nil }
        defer { freeifaddrs(first) }
        var cursor = head
        while let item = cursor?.pointee {
            cursor = item.ifa_next
            guard String(cString: item.ifa_name) == "en0", let addr = item.ifa_addr,
                  addr.pointee.sa_family == UInt8(AF_INET) else { continue }
            var host = [CChar](repeating: 0, count: Int(NI_MAXHOST))
            if getnameinfo(addr, socklen_t(addr.pointee.sa_len), &host, socklen_t(host.count),
                           nil, 0, NI_NUMERICHOST) == 0 { return String(cString: host) }
        }
        return nil
    }

    func start(_ completion: @escaping (String?) -> Void) {
        guard !sharing, let ip = Self.wifiAddress() else {
            completion("Connect to Wi-Fi and try again.")
            return
        }
        listen(ip: ip, interface: .wifi, completion)
    }

    #if DEBUG
    func startLoopback(_ completion: @escaping (String?) -> Void) {
        listen(ip: "127.0.0.1", interface: .loopback, completion)
    }
    #endif

    private func listen(ip: String, interface: NWInterface.InterfaceType,
                        _ completion: @escaping (String?) -> Void) {
        do {
            let params = NWParameters.tcp
            // An explicitly selected port must never silently change.
            params.requiredInterfaceType = interface
            let port = fixedPort.flatMap { NWEndpoint.Port(rawValue: $0) } ?? .any
            let server = try NWListener(using: params, on: port)
            listener = server
            var pendingError: String?
            server.newConnectionHandler = { [weak self, weak server] client in
                guard let self = self, let server = server, self.listener === server,
                      self.clients.count < 4 else { client.cancel(); return }
                self.accept(client)
            }
            server.stateUpdateHandler = { [weak self, weak server] state in
                guard let self = self, let server = server, self.listener === server else { return }
                switch state {
                case .ready:
                    guard let port = server.port else { self.stop(); completion("No HTTP port available."); return }
                    self.address = "http://\(ip):\(port.rawValue)/"
                    completion(nil)
                case .waiting(.posix(.EADDRINUSE)), .failed(.posix(.EADDRINUSE)):
                    self.stop()
                    let message = "HTTP port is in use. Select another port or Automatic."
                    self.record(message)
                    completion(message)
                case .waiting(let error):
                    // Network.framework can wait while iPadOS prompts for
                    // local network permission. Allow the listener to recover.
                    self.address = nil
                    pendingError = String(reflecting: error)
                case .failed(let error):
                    self.stop()
                    let message = "Cannot share logs. \(String(reflecting: error))"
                    self.record(message)
                    completion(message)
                default: break
                }
            }
            server.start(queue: .main)
            DispatchQueue.main.asyncAfter(deadline: .now()+20) { [weak self, weak server] in
                guard let self = self, let server = server, self.listener === server,
                      self.address == nil else { return }
                self.stop()
                let message = "HTTP listener timed out. Check Wi-Fi and Local Network access in Settings. " + (pendingError ?? "")
                self.record(message)
                completion(message)
            }
        } catch {
            let message = "Cannot start HTTP listener. \(String(reflecting: error))"
            record(message)
            completion(message)
        }
    }

    static func response(_ request: Data, log: String) -> Data {
        let line = String(decoding: request.prefix(4096), as: UTF8.self).components(separatedBy: "\r\n").first
        let ok = line == "GET / HTTP/1.1" || line == "GET / HTTP/1.0"
        let body = Data((ok ? log : "Not found\n").utf8)
        let status = ok ? "200 OK" : "404 Not Found"
        let header = "HTTP/1.1 \(status)\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Length: \(body.count)\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n"
        return Data(header.utf8) + body
    }

    private func accept(_ client: NWConnection) {
        clients[ObjectIdentifier(client)] = client
        client.start(queue: .main)
        receive(client, Data())
        DispatchQueue.main.asyncAfter(deadline: .now()+10) { [weak self, weak client] in
            if let client = client { self?.close(client) }
        }
    }

    private func receive(_ client: NWConnection, _ partial: Data) {
        client.receive(minimumIncompleteLength: 1, maximumLength: 4096-partial.count) {
            [weak self, weak client] data, _, ended, error in
            guard let self = self, let client = client, self.clients[ObjectIdentifier(client)] != nil else { return }
            guard let data = data, !data.isEmpty, error == nil else { self.close(client); return }
            let bytes = partial + data
            if bytes.range(of: Data("\r\n\r\n".utf8)) != nil {
                let reply = Self.response(bytes, log: self.snapshot)
                client.send(content: reply, completion: .contentProcessed { [weak self, weak client] _ in
                    if let client = client { self?.close(client) }
                })
            } else if ended || bytes.count >= 4096 { self.close(client) }
            else { self.receive(client, bytes) }
        }
    }

    private func close(_ client: NWConnection) {
        clients.removeValue(forKey: ObjectIdentifier(client))
        client.cancel()
    }

    func stop() {
        listener?.cancel()
        listener = nil
        address = nil
        for client in clients.values { client.cancel() }
        clients.removeAll()
    }

    deinit { stop() }
}
