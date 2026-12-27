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
    private(set) var snapshot = ""
    private var directory: URL?
    private var listener: NWListener?
    private var clients = [ObjectIdentifier: NWConnection]()
    private var path = ""
    private(set) var address: String?
    private(set) var fileStatus = "Select a game directory to save logs."
    var onChange: (() -> Void)?
    var sharing: Bool { listener != nil }

    func begin(in folder: URL) {
        if directory != folder {
            stop()
            snapshot = ""
        }
        directory = folder
        record("Starting original startup")
    }

    func record(_ message: String) {
        guard let folder = directory else { return }
        let stamp = ISO8601DateFormatter().string(from: Date())
        let safe = Self.redact(message, folder: folder)
        snapshot = String((snapshot + "[\(stamp)] \(Self.build)\n\(safe)\n\n").suffix(131072))
        let data = Data(snapshot.utf8)
        fileStatus = "Saving RBiOS.log..."
        // A pending write may outlive the current folder selection.
        let scoped = folder.startAccessingSecurityScopedResource()
        writer.async { [weak self] in
            defer { if scoped { folder.stopAccessingSecurityScopedResource() } }
            let status: String
            do {
                try data.write(to: folder.appendingPathComponent("RBiOS.log"), options: .atomic)
                status = "Saved RBiOS.log in the game directory."
            } catch {
                status = "Cannot save RBiOS.log. \(error.localizedDescription)"
            }
            DispatchQueue.main.async { [weak self] in
                guard let self = self, self.directory == folder else { return }
                self.fileStatus = status
                self.onChange?()
            }
        }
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
            // Let the listener choose its own local endpoint and dynamic
            // port. Keep the interface constraint for the entire session.
            params.requiredInterfaceType = interface
            let server = try NWListener(using: params, on: .any)
            listener = server
            var pendingError: String?
            path = "/" + UUID().uuidString.replacingOccurrences(of: "-", with: "").prefix(16).lowercased()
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
                    self.address = "http://\(ip):\(port.rawValue)\(self.path)"
                    completion(nil)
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

    static func response(_ request: Data, path: String, log: String) -> Data {
        let line = String(decoding: request.prefix(4096), as: UTF8.self).components(separatedBy: "\r\n").first
        let ok = !path.isEmpty && (line == "GET \(path) HTTP/1.1" || line == "GET \(path) HTTP/1.0")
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
                let reply = Self.response(bytes, path: self.path, log: self.snapshot)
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
        path = ""
        for client in clients.values { client.cancel() }
        clients.removeAll()
    }

    deinit { stop() }
}
