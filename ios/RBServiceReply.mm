#import "RBServiceReply.hpp"
#include "rb/Ea3Response.hpp"
#import <Foundation/Foundation.h>
#include <algorithm>
#include <cstring>
#include <string_view>
#include <utility>

namespace {
constexpr size_t maxBytes = 256 * 1024;
constexpr size_t maxItems = 4096;
constexpr size_t maxAttributes = 16;

bool allowedXML(std::string_view xml) {
    if (xml.substr(0, 3) == "\xef\xbb\xbf")
        xml.remove_prefix(3);
    // Never accept a DTD or a custom entity. XML service URLs legitimately
    // contain escaped query separators; Foundation decodes them exactly once.
    for (auto i = xml.find('&'); i != xml.npos; i = xml.find('&',i+1)) {
        const auto tail = xml.substr(i);
        if (tail.substr(0,5) != "&amp;" && tail.substr(0,5) != "&#38;" &&
            tail.substr(0,6) != "&#x26;" && tail.substr(0,6) != "&quot;" &&
            tail.substr(0,6) != "&apos;" && tail.substr(0,4) != "&lt;" && tail.substr(0,4) != "&gt;")
            return false;
    }
    // Only an optional XML prolog may precede the three-level property tree.
    if (xml.empty() || xml.find("<!") != xml.npos ||
        xml.find("<?", 1) != xml.npos || !std::all_of(xml.begin(), xml.end(), [](unsigned char c) {
            return (c >= 0x20 && c <= 0x7e) || c == '\t' || c == '\r' || c == '\n';
        }))
        return false;
    if (xml.substr(0, 2) != "<?")
        return true;
    const auto end = xml.find("?>");
    if (end == xml.npos || xml.substr(0, 5) != "<?xml" || xml.find_first_of(" \t\r\n", 5) != 5)
        return false;

    // An encoding that reinterprets ASCII could hide markup from the byte checks.
    const auto declaration = xml.substr(0, end);
    const auto key = declaration.find("encoding");
    if (key == xml.npos)
        return true;
    const auto quote = declaration.find_first_of("'\"", key + 8);
    if (quote == xml.npos)
        return false;
    const auto close = declaration.find(declaration[quote], quote + 1);
    if (close == xml.npos)
        return false;
    std::string encoding(declaration.substr(quote + 1, close - quote - 1));
    for (char &c : encoding)
        if (c >= 'A' && c <= 'Z')
            c += 'a' - 'A';
    return encoding == "utf-8" || encoding == "utf8" || encoding == "us-ascii" ||
           encoding == "ascii" || encoding == "shift_jis" || encoding == "shift-jis" ||
           encoding == "cp932";
}

bool cabinetAttribute(std::string_view node, std::string_view key, std::string_view value) {
    // Keep ordinary AVS attributes but never reinterpret a void node as typed data.
    if (key.empty() || key.size() > 63 || key.substr(0, 2) == "__" ||
        key.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_") !=
            key.npos)
        return false;
    if (key == "method")
        return (node == "pcbtracker" && value == "alive") || (node == "message" && value == "get");

    // EA3 10029A00, 1000ECC0, 1000EA00 and 10029E90 reserve one byte for the NUL.
    if (node == "pcbtracker" &&
        (key == "time" || key == "limit" || key == "ecenable" || key == "eclimit"))
        return value.size() < 16;
    if (key == "fault" || key == "status" || key == "expire" ||
        (node == "item" && (key == "name" || key == "start" || key == "end")))
        return value.size() < 32;
    // Item data has already been charged against the whole message bank.
    return (node == "item" && key == "data") || value.size() <= 255;
}

struct ServiceTree {
    rb::PropertyDocument document;
    size_t depth = 0;
    bool failed = false;
    bool cabinet = false;
    size_t messageBytesLeft = 4096 - 16;

    bool acceptsMethod(NSString *name) const {
        if (!cabinet)
            return [name isEqualToString:@"services"];
        return [name isEqualToString:@"pcbtracker"] || [name isEqualToString:@"message"];
    }

    bool acceptsItem(NSDictionary<NSString *, NSString *> *attributes) {
        if (!cabinet)
            return attributes[@"name"] && attributes[@"url"];
        if (document.root.children.front().name != "message" || !attributes[@"name"] ||
            !attributes[@"start"] || !attributes[@"end"])
            return false;

        // Ea3MessageBuffer has 4080 usable bytes. EA3 10026EE0 stores a 20-byte
        // record and two terminated strings, including an empty string for absent data.
        const size_t bytes = 20 + attributes[@"name"].length + 1 + attributes[@"data"].length + 1;
        if (bytes > messageBytesLeft)
            return false;
        messageBytesLeft -= bytes;
        return true;
    }

    bool begin(NSString *name, NSDictionary<NSString *, NSString *> *attributes) {
        if (attributes.count > maxAttributes)
            return false;
        auto &root = document.root;
        rb::Property *node;
        if (depth == 0 && root.name.empty() && [name isEqualToString:@"response"]) {
            node = &root;
        } else if (depth == 1 && root.children.empty() && acceptsMethod(name)) {
            node = &root.children.emplace_back();
        } else if (depth == 2 && [name isEqualToString:@"item"] && acceptsItem(attributes)) {
            auto &items = root.children.front().children;
            if (items.size() >= maxItems)
                return false;
            node = &items.emplace_back();
        } else {
            return false;
        }
        node->name = name.UTF8String;
        for (NSString *key in attributes) {
            if ([key isEqualToString:@"xmlns"] || [key containsString:@":"])
                return false;
            NSString *value = attributes[key];
            const char *raw = value.UTF8String;
            if (!raw || std::strlen(raw) != value.length)
                return false;
            if (cabinet && !cabinetAttribute(node->name, key.UTF8String, {raw, value.length}))
                return false;
            node->attributes.emplace(key.UTF8String, rb::Bytes(raw, raw + value.length + 1));
        }
        ++depth;
        return true;
    }
};
} // namespace

@interface RBServiceXMLDelegate : NSObject <NSXMLParserDelegate> {
  @public
    ServiceTree tree;
}
@end

@implementation RBServiceXMLDelegate
- (void)reject:(NSXMLParser *)parser {
    tree.failed = true;
    [parser abortParsing];
}

- (void)parser:(NSXMLParser *)parser
    didStartElement:(NSString *)name
       namespaceURI:(NSString *)uri
      qualifiedName:(NSString *)qualified
         attributes:(NSDictionary<NSString *, NSString *> *)attributes {
    try {
        if (!tree.failed && !uri.length && tree.begin(name, attributes))
            return;
    } catch (const std::exception &) {
        // Do not unwind a C++ exception through Foundation's parser callbacks.
    }
    [self reject:parser];
}

- (void)parser:(NSXMLParser *)parser
    didStartMappingPrefix:(NSString *)prefix
                    toURI:(NSString *)uri {
    [self reject:parser];
}

- (void)parser:(NSXMLParser *)parser foundCharacters:(NSString *)text {
    if ([text rangeOfCharacterFromSet:NSCharacterSet.whitespaceAndNewlineCharacterSet.invertedSet]
            .length)
        [self reject:parser];
}

- (void)parser:(NSXMLParser *)parser
    didEndElement:(NSString *)name
     namespaceURI:(NSString *)uri
    qualifiedName:(NSString *)qualified {
    if (tree.depth == 0)
        [self reject:parser];
    else
        --tree.depth;
}

- (void)parser:(NSXMLParser *)parser parseErrorOccurred:(NSError *)error {
    tree.failed = true;
}
@end

namespace rb {
PropertyDocument decodeServiceXML(const Bytes &bytes) {
    if (bytes.empty() || bytes.size() > maxBytes ||
        !allowedXML({reinterpret_cast<const char *>(bytes.data()), bytes.size()}))
        throw Error("Invalid services.get XML input");

    PropertyDocument result;
    @autoreleasepool {
        auto *delegate = [RBServiceXMLDelegate new];
        auto *data = [NSData dataWithBytes:bytes.data() length:bytes.size()];
        auto *parser = [[NSXMLParser alloc] initWithData:data];
        parser.delegate = delegate;
        parser.shouldResolveExternalEntities = NO;
        parser.externalEntityResolvingPolicy = NSXMLParserResolveExternalEntitiesNever;
        parser.shouldProcessNamespaces = YES;
        parser.shouldReportNamespacePrefixes = YES;
        if ([parser parse] && !parser.parserError && !delegate->tree.failed &&
            delegate->tree.depth == 0 && delegate->tree.document.root.children.size() == 1)
            result = std::move(delegate->tree.document);
    }
    if (result.root.name.empty())
        throw Error("Malformed services.get XML response");
    return result;
}

PropertyDocument decodeCabinetXML(const Bytes &bytes) {
    if (bytes.empty() || bytes.size() > maxBytes ||
        !allowedXML({reinterpret_cast<const char *>(bytes.data()), bytes.size()}))
        throw Error("Invalid EA3 cabinet XML input");

    PropertyDocument result;
    @autoreleasepool {
        auto *delegate = [RBServiceXMLDelegate new];
        delegate->tree.cabinet = true;
        auto *data = [NSData dataWithBytes:bytes.data() length:bytes.size()];
        auto *parser = [[NSXMLParser alloc] initWithData:data];
        parser.delegate = delegate;
        parser.shouldResolveExternalEntities = NO;
        parser.externalEntityResolvingPolicy = NSXMLParserResolveExternalEntitiesNever;
        parser.shouldProcessNamespaces = YES;
        parser.shouldReportNamespacePrefixes = YES;
        if ([parser parse] && !parser.parserError && !delegate->tree.failed &&
            delegate->tree.depth == 0)
            result = std::move(delegate->tree.document);
    }
    // 1000ECC0 checks a nonzero envelope fault before looking for the method.
    if (result.root.name.empty() ||
        (result.root.children.empty() && ea3response::inspect(result.root, {}).result != -17))
        throw Error("Malformed EA3 cabinet XML response");
    return result;
}
} // namespace rb
