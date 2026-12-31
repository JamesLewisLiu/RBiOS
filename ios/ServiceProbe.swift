import Foundation

// One user-initiated diagnostic. No EA3 session, device identifiers, cookies,
// credentials, bookmarked files or player state participate in this request.
final class ServiceProbe: NSObject, URLSessionDataDelegate {
    static let limit = 256 * 1024
    private static let message = Data("""
    <?xml version="1.0" encoding="UTF-8"?>
    <call model="MBR:J:A:A:2019121100"><services method="get"/></call>
    """.utf8)

    enum Outcome: Equatable {
        case services(Int), empty, rejected(Int), invalidReply, http, tooLarge
        case network(Int), cancelled
    }

    struct Report {
        let outcome: Outcome
        let http: Int?
        let elapsed: Int

        var title: String {
            switch outcome {
            case .services: return "Service list received"
            case .empty: return "Empty service list"
            case .rejected: return "Service request rejected"
            case .invalidReply: return http == nil ? "Invalid HTTP response" : "Unexpected service reply"
            case .http: return "HTTP request failed"
            case .tooLarge: return "Response too large"
            case .network: return "Connection failed"
            case .cancelled: return "Test cancelled"
            }
        }
        var detail: String {
            switch outcome {
            case .services(let count): return "Discovered \(count) service\(count == 1 ? "" : "s"). No login attempted."
            case .empty: return "The server returned no service entries."
            case .rejected(let status): return "EA3 status \(status). The test sends no identity."
            case .invalidReply: return "Expected a services.get reply. Check the service path."
            case .http:
                if let code = http, (300..<400).contains(code) { return "Redirects are disabled. Use the final URL." }
                return "Check the service path and server configuration."
            case .tooLarge: return "Stopped at the 256 KiB response limit."
            case .cancelled: return "No further requests will be made."
            case .network(let code):
                switch URLError.Code(rawValue: code) {
                case .timedOut: return "The server did not respond in time."
                case .cannotFindHost, .dnsLookupFailed: return "Cannot resolve the server name."
                case .cannotConnectToHost: return "Check the server address and port."
                case .notConnectedToInternet, .networkConnectionLost:
                    return "Check Wi-Fi and Local Network access in Settings."
                case .appTransportSecurityRequiresSecureConnection: return "Use HTTPS for this server."
                case .secureConnectionFailed, .serverCertificateUntrusted, .serverCertificateHasBadDate,
                     .serverCertificateNotYetValid, .serverCertificateHasUnknownRoot:
                    return "Check the server certificate and device clock."
                default: return "Check the server and network settings."
                }
            }
        }
        var summary: String {
            var fields = ["Test Service", title]
            if let status = http { fields.append("HTTP \(status)") }
            if case let .network(code) = outcome { fields.append("Network error \(code)") }
            fields.append("\(elapsed) ms")
            return fields.joined(separator: " · ") + "\n" + detail
        }
    }

    private let configuration: URLSessionConfiguration
    private var session: URLSession?
    private var response = Data()
    private var status: Int?
    private var started: TimeInterval = 0
    private var completion: ((Report) -> Void)?

    init(configuration: URLSessionConfiguration = .ephemeral) {
        self.configuration = configuration
    }

    // All delegate callbacks share the main queue with the controller. Each
    // session owns one request. Late callbacks cannot replace a newer result.
    func start(url: URL, completion: @escaping (Report) -> Void) {
        precondition(Thread.isMainThread)
        cancel()
        started = ProcessInfo.processInfo.systemUptime
        response = Data()
        status = nil
        self.completion = completion
        guard let endpoint = ServiceEndpoint.parse(url.absoluteString) else {
            finish(.network(URLError.badURL.rawValue))
            return
        }
        configuration.urlCache = nil
        configuration.httpCookieStorage = nil
        configuration.httpShouldSetCookies = false
        configuration.urlCredentialStorage = nil
        configuration.timeoutIntervalForResource = 10
        configuration.waitsForConnectivity = false
        let client = URLSession(configuration: configuration, delegate: self, delegateQueue: .main)
        session = client
        var request = RemoteTransport.post(to: endpoint, body: Self.message, timeout: 8)
        request.cachePolicy = .reloadIgnoringLocalCacheData
        request.httpShouldHandleCookies = false
        request.setValue("identity", forHTTPHeaderField: "Accept-Encoding")
        client.dataTask(with: request).resume()
    }

    func cancel() { finish(.cancelled) }

    private func finish(_ outcome: Outcome) {
        guard let callback = completion else { return }
        completion = nil
        let result = Report(outcome: outcome, http: status,
                            elapsed: Int((ProcessInfo.processInfo.systemUptime - started) * 1000))
        session?.invalidateAndCancel()
        session = nil
        response.removeAll()
        callback(result)
    }

    func urlSession(_ session: URLSession, task: URLSessionTask,
                    willPerformHTTPRedirection response: HTTPURLResponse, newRequest request: URLRequest,
                    completionHandler: @escaping (URLRequest?) -> Void) {
        completionHandler(nil)
    }

    func urlSession(_ session: URLSession, dataTask: URLSessionDataTask, didReceive response: URLResponse,
                    completionHandler: @escaping (URLSession.ResponseDisposition) -> Void) {
        guard session === self.session else { completionHandler(.cancel); return }
        guard let http = response as? HTTPURLResponse else {
            completionHandler(.cancel)
            finish(.invalidReply)
            return
        }
        status = http.statusCode
        guard (200..<300).contains(http.statusCode) else {
            completionHandler(.cancel)
            finish(.http)
            return
        }
        guard http.expectedContentLength <= Int64(Self.limit) else {
            completionHandler(.cancel)
            finish(.tooLarge)
            return
        }
        completionHandler(.allow)
    }

    func urlSession(_ session: URLSession, dataTask: URLSessionDataTask, didReceive data: Data) {
        guard session === self.session else { return }
        guard data.count <= Self.limit - response.count else { finish(.tooLarge); return }
        response.append(data)
    }

    func urlSession(_ session: URLSession, task: URLSessionTask, didCompleteWithError error: Error?) {
        guard session === self.session else { return }
        if let error = error { finish(.network((error as NSError).code)); return }
        guard status != nil, !response.isEmpty else { finish(.invalidReply); return }
        let body = response
        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            let result = RBOriginalStartup.inspectServiceReply(body)
            let outcome: Outcome
            switch result["state"] as? String {
            case "valid":
                let count = (result["count"] as? NSNumber)?.intValue ?? 0
                outcome = count > 0 ? .services(count) : .invalidReply
            case "empty": outcome = .empty
            case "rejected": outcome = .rejected((result["status"] as? NSNumber)?.intValue ?? -1)
            default: outcome = .invalidReply
            }
            DispatchQueue.main.async {
                guard let self = self, session === self.session else { return }
                self.finish(outcome)
            }
        }
    }
}
