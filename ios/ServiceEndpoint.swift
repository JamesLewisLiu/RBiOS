import Foundation
#if canImport(Darwin)
import Darwin
#elseif canImport(Glibc)
import Glibc
#endif

struct ServiceEndpoint {
    static let suggested = "http://10.9.0.19:18083/"
    private static let key = "remoteEndpoint"
    private static let padding = CharacterSet(charactersIn: " ")
    private let defaults: UserDefaults

    init(defaults: UserDefaults = .standard) {
        self.defaults = defaults
    }

    var url: URL? {
        (defaults.object(forKey: Self.key) as? String).flatMap(Self.parse)
    }

    // Release builds through #250 stored an explicit URL without a mode.
    // Preserve a deliberate Offline choice made in the component settings.
    var discoveryURL: URL? {
        if defaults.object(forKey: "serverMode") != nil && defaults.integer(forKey: "serverMode") != 1 {
            return nil
        }
        return url
    }

    @discardableResult
    func useForDiscovery(_ text: String) -> Bool {
        guard save(text) else { return false }
        defaults.set(url == nil ? 0 : 1, forKey: "serverMode")
        return true
    }

    @discardableResult
    func save(_ text: String) -> Bool {
        if text.trimmingCharacters(in: Self.padding).isEmpty {
            defaults.removeObject(forKey: Self.key)
            return true
        }
        guard let url = Self.parse(text) else { return false }
        defaults.set(url.absoluteString, forKey: Self.key)
        return true
    }

    static func parse(_ text: String) -> URL? {
        let input = text.trimmingCharacters(in: padding)
        guard !input.isEmpty, input.rangeOfCharacter(from: .controlCharacters) == nil,
              input.rangeOfCharacter(from: .whitespacesAndNewlines) == nil,
              input.rangeOfCharacter(from: CharacterSet(charactersIn: "\\?#")) == nil else { return nil }

        let scheme: String
        let remainder: Substring
        if let separator = input.range(of: "://") {
            scheme = input[..<separator.lowerBound].lowercased()
            guard scheme == "http" || scheme == "https" else { return nil }
            remainder = input[separator.upperBound...]
        } else {
            scheme = "http"
            remainder = input[...]
        }

        // Check the original authority before Foundation can repair or discard invalid syntax.
        let pathStart = remainder.firstIndex(of: "/") ?? remainder.endIndex
        let authority = remainder[..<pathStart]
        guard validAuthority(authority) else { return nil }
        let path = pathStart == remainder.endIndex ? "/" : String(remainder[pathStart...])
        guard !path.contains("//") else { return nil }
        // Decode only for validation so saving preserves the original path escapes.
        let forbidden = CharacterSet.controlCharacters.union(.newlines).union(CharacterSet(charactersIn: "/\\"))
        for segment in path.split(separator: "/") {
            guard let decoded = String(segment).removingPercentEncoding,
                  decoded != ".", decoded != "..", decoded.rangeOfCharacter(from: forbidden) == nil else { return nil }
        }

        let normalized = "\(scheme)://\(authority)\(path)"
        guard let url = URL(string: normalized), url.absoluteString == normalized else { return nil }
        return url
    }

    private static func validAuthority(_ authority: Substring) -> Bool {
        var host = authority
        if !authority.hasSuffix("]"), let colon = authority.lastIndex(of: ":") {
            let digits = authority[authority.index(after: colon)...]
            guard digits.allSatisfy({ $0.isASCII && $0.isNumber }),
                  let port = UInt16(digits), port > 0 else { return false }
            host = authority[..<colon]
        }

        if host.hasPrefix("["), host.hasSuffix("]") {
            var address = in6_addr()
            return inet_pton(AF_INET6, String(host.dropFirst().dropLast()), &address) == 1
        }

        let name = host.hasSuffix(".") ? host.dropLast() : host
        guard !name.isEmpty, name.utf8.count <= 253 else { return false }
        let labels = name.split(separator: ".", omittingEmptySubsequences: false)
        guard labels.allSatisfy({ label in
            (1...63).contains(label.utf8.count) && label.first != "-" && label.last != "-" &&
                label.allSatisfy { $0.isASCII && ($0.isLetter || $0.isNumber || $0 == "-") }
        }), let last = labels.last else { return false }

        // Avoid abbreviated, octal and hexadecimal spellings of IPv4 addresses.
        if last.allSatisfy(\.isNumber) {
            return name == host && labels.count == 4 && labels.allSatisfy {
                ($0.count == 1 || $0.first != "0") && UInt8($0) != nil
            }
        }
        return !(last.lowercased().hasPrefix("0x") && last.dropFirst(2).allSatisfy(\.isHexDigit))
    }
}
