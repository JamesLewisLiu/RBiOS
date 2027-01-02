#import "../ios/RBServiceReply.hpp"
#include "rb/Ea3Response.hpp"
#import <XCTest/XCTest.h>
#include <string_view>

namespace {
rb::Bytes input(std::string_view xml) {
    return rb::Bytes(xml.begin(), xml.end());
}

rb::PropertyDocument decode(std::string_view xml) {
    return rb::decodeCabinetXML(input(xml));
}

bool rejects(std::string_view xml) {
    try {
        decode(xml);
        return false;
    } catch (const rb::Error &) {
        return true;
    }
}

template <size_t N> rb::Bytes terminated(const char (&text)[N]) {
    return rb::Bytes(text, text + N);
}
} // namespace

@interface RBCabinetReplyTests : XCTestCase
@end

@implementation RBCabinetReplyTests
- (void)testTrackerPreservesFieldsAndLeavesMethodMatchingToCaller {
    try {
        const auto doc = decode("\xef\xbb\xbf<?xml version='1.0' encoding='UTF-8'?>\n"
                                "<response status='0'><pcbtracker method='alive' status='00' "
                                "time='00042' limit='-1' ecenable='1' eclimit='5' expire='60' "
                                "extra=''/></response>");
        const auto &root = doc.root;
        XCTAssertTrue(rb::ea3response::element(root, "response"));
        XCTAssertTrue(root.attributes.at("status") == terminated("0"));
        XCTAssertEqual(root.children.size(), 1u);
        const auto &method = root.children.at(0);
        XCTAssertTrue(rb::ea3response::element(method, "pcbtracker"));
        XCTAssertTrue(method.children.empty());
        XCTAssertTrue(method.attributes.at("status") == terminated("00"));
        XCTAssertTrue(method.attributes.at("time") == terminated("00042"));
        XCTAssertTrue(method.attributes.at("limit") == terminated("-1"));
        XCTAssertTrue(method.attributes.at("ecenable") == terminated("1"));
        XCTAssertTrue(method.attributes.at("eclimit") == terminated("5"));
        XCTAssertTrue(method.attributes.at("extra") == terminated(""));
        const auto reply = rb::ea3response::inspect(root, "pcbtracker");
        XCTAssertEqual(reply.result, 0);
        XCTAssertEqual(reply.lifetime, 60u);
        XCTAssertEqual(rb::ea3response::inspect(root, "message").result, -10);
    } catch (const std::exception &) {
        XCTFail(@"Unexpected tracker decode failure");
    }
}

- (void)testMessageItemsStayInOrderAndEscapesDecodeOnce {
    try {
        const auto doc = decode("<response>\n<message method='get'>\n"
                                " <item name='first' start='-3' end='+10' "
                                "data='&lt;&quot;&apos;&gt;&amp;&#38;&#x26;&amp;lt;'/>\n"
                                " <item name='second' start='0' end='02'></item>\n"
                                "</message></response>");
        const auto &method = doc.root.children.at(0);
        XCTAssertTrue(rb::ea3response::element(method, "message"));
        XCTAssertTrue(method.attributes.at("method") == terminated("get"));
        XCTAssertEqual(method.children.size(), 2u);
        const auto &first = method.children.at(0);
        const auto &second = method.children.at(1);
        XCTAssertTrue(rb::ea3response::element(first, "item") && first.children.empty());
        XCTAssertTrue(first.attributes.at("name") == terminated("first"));
        XCTAssertTrue(first.attributes.at("start") == terminated("-3"));
        XCTAssertTrue(first.attributes.at("end") == terminated("+10"));
        XCTAssertTrue(first.attributes.at("data") == terminated("<\"'>&&&&lt;"));
        XCTAssertTrue(second.attributes.at("name") == terminated("second"));
        XCTAssertTrue(second.attributes.at("end") == terminated("02"));
        XCTAssertEqual(second.attributes.count("data"), 0u);
        XCTAssertEqual(rb::ea3response::inspect(doc.root, "message").result, 0);
    } catch (const std::exception &) {
        XCTFail(@"Unexpected message decode failure");
    }
    XCTAssertFalse(rejects("<response><message/></response>"));
    XCTAssertFalse(rejects("<response><pcbtracker/></response>"));
}

- (void)testFaultStatusAndExpiryPrecedence {
    using rb::ea3response::inspect;
    try {
        const auto fault = decode("<response fault='0007' status='1'/>");
        XCTAssertTrue(fault.root.children.empty());
        XCTAssertTrue(fault.root.attributes.at("fault") == terminated("0007"));
        for (const auto *name : {"message", "pcbtracker"}) {
            const auto reply = inspect(fault.root, name);
            XCTAssertEqual(reply.result, -17);
            XCTAssertEqual(reply.auxiliary, 7u);
        }
        const auto both = decode("<response fault='9'><message fault='2'/></response>");
        XCTAssertEqual(inspect(both.root, "message").auxiliary, 9u);
        const auto child = decode("<response><message fault='2' status='5'/></response>");
        const auto rejected = inspect(child.root, "message");
        XCTAssertEqual(rejected.result, -17);
        XCTAssertEqual(rejected.auxiliary, 2u);
        const auto status = decode("<response fault='0'><pcbtracker status='128' "
                                   "expire='invalid'/></response>");
        const auto reply = inspect(status.root, "pcbtracker");
        XCTAssertEqual(reply.result, -18);
        XCTAssertEqual(reply.status, 128u);
        XCTAssertEqual(reply.lifetime, 0u);
        const auto invalid = decode("<response><message status='0suffix'/></response>");
        XCTAssertEqual(inspect(invalid.root, "message").result, -10);
    } catch (const std::exception &) {
        XCTFail(@"Unexpected rejection of a structurally valid reply");
    }
}

- (void)testRejectsMissingMixedAndUnexpectedMethods {
    for (const auto *xml : {
             "<response/>",
             "<response status='128'/>",
             "<response fault='0'/>",
             "<response fault=''/>",
             "<response fault='1x'/>",
             "<response fault='4294967296'/>",
             "<response fault='1'><other/></response>",
             "<call><pcbtracker/></call>",
             "<response><services/></response>",
             "<response><Message/></response>",
             "<response><pcbtracker/><message/></response>",
             "<response><message/><pcbtracker/></response>",
             "<response><message/><message/></response>",
             "<response><pcbtracker/><pcbtracker/></response>",
             "<response><pcbtracker method='get'/></response>",
             "<response><message method='alive'/></response>",
             "<response><message><pcbtracker/></message></response>",
             "<response><pcbtracker><item name='a' start='0' end='1'/></pcbtracker></response>",
         })
        XCTAssertTrue(rejects(xml));
}

- (void)testRejectsMissingItemFieldsAndNestedContent {
    for (const auto *item : {
             "<item start='0' end='1'/>",
             "<item name='a' end='1'/>",
             "<item name='a' start='0'/>",
             "<item name='a' start='0' end='1'>text</item>",
             "<item name='a' start='0' end='1'><item name='b' start='0' end='1'/></item>",
             "<item name='a' start='0' end='1'/><other/>",
         })
        XCTAssertTrue(rejects(std::string("<response><message>") + item + "</message></response>"));
}

- (void)testRejectsMalformedMarkupDeclarationsAndUnsupportedBytes {
    for (const auto *xml : {
             "",
             "<response><message></response>",
             "<response><message/></response>trailing",
             "<response><message/></response><response fault='1'/>",
             "<response><pcbtracker status='0' status='1'/></response>",
             "<response xmlns='urn:test'><message/></response>",
             "<response xmlns:x='urn:test'><x:message/></response>",
             "<response><message __type='u8'/></response>",
             "<response><pcbtracker __count='1'/></response>",
             "<response><message>text</message></response>",
             "<response><!--comment--><message/></response>",
             "<response><message><![CDATA[text]]></message></response>",
             "<?xml version='1.0' encoding='UTF-7'?><response><message/></response>",
             "<?other instruction?><response><message/></response>",
             "<!DOCTYPE response SYSTEM 'urn:blocked'><response><message/></response>",
             "<!DOCTYPE response [<!ENTITY e 'text'>]><response><message a='&e;'/></response>",
             "<response><message a='&custom;'/></response>",
             "<response><message a='&#65;'/></response>",
             "<response><message a='\xc3\xa9'/></response>",
         })
        XCTAssertTrue(rejects(xml));
    std::string xml = "<response><message/></response>";
    xml.push_back('\0');
    XCTAssertTrue(rejects(xml));
}

- (void)testErrorsNeverIncludeBodyOrAttributeData {
    for (const auto *xml : {
             "<response><message note='private-attribute'>private-body</message></response>",
             "<response><message note='private-attribute'>&private-entity;</message></response>",
             "<response><message note='private-attribute'></private-tag></response>",
         }) {
        try {
            decode(xml);
            XCTFail(@"Expected a cabinet XML error");
        } catch (const rb::Error &error) {
            const std::string_view reason = error.what();
            XCTAssertTrue(reason == "Invalid EA3 cabinet XML input" ||
                          reason == "Malformed EA3 cabinet XML response");
        }
    }
}

- (void)testDocumentAndAttributeLimits {
    std::string padded = "<response><pcbtracker/></response>";
    padded.resize(256 * 1024, ' ');
    XCTAssertFalse(rejects(padded));
    padded.push_back(' ');
    XCTAssertTrue(rejects(padded));

    std::string prefix = "<response><message";
    for (int i = 0; i < 16; ++i)
        prefix += " a" + std::to_string(i) + "='x'";
    XCTAssertFalse(rejects(prefix + "/></response>"));
    XCTAssertTrue(rejects(prefix + " more='x'/></response>"));

    const auto field = [](const std::string &key, size_t length) {
        return "<response><pcbtracker " + key + "='" + std::string(length, '0') + "'/></response>";
    };
    XCTAssertFalse(rejects(field(std::string(63, 'a'), 255)));
    XCTAssertTrue(rejects(field(std::string(64, 'a'), 1)));
    XCTAssertTrue(rejects(field("extra", 256)));
    XCTAssertFalse(rejects(field("time", 15)));
    XCTAssertTrue(rejects(field("time", 16)));
    XCTAssertFalse(rejects(field("expire", 31)));
    XCTAssertTrue(rejects(field("expire", 32)));
}

- (void)testMessageFieldAndAggregateBankLimits {
    const auto item = [](size_t name, size_t data) {
        return "<response><message><item name='" + std::string(name, 'a') +
               "' start='0' end='1' data='" + std::string(data, 'x') + "'/></message></response>";
    };
    XCTAssertFalse(rejects(item(31, 0)));
    XCTAssertTrue(rejects(item(32, 0)));
    XCTAssertFalse(rejects(item(1, 4057)));
    XCTAssertTrue(rejects(item(1, 4058)));

    std::string prefix = "<response><message>";
    const std::string minimal = "<item name='' start='' end=''/>";
    for (int i = 0; i < 185; ++i)
        prefix += minimal;
    XCTAssertFalse(rejects(prefix + "</message></response>"));
    XCTAssertTrue(rejects(prefix + minimal + "</message></response>"));
}

- (void)testDiscoveryStillRequiresServices {
    for (const auto *xml : {"<response><message/></response>", "<response fault='1'/>",
                            "<response><pcbtracker/></response>"}) {
        try {
            rb::decodeServiceXML(input(xml));
            XCTFail(@"Discovery accepted a cabinet reply");
        } catch (const rb::Error &) {
        }
    }
    try {
        const auto doc = rb::decodeServiceXML(input(
            "<response><services status='17'><item name='a' url='b'/></services></response>"));
        XCTAssertTrue(doc.root.children.at(0).attributes.at("status") == terminated("17"));
    } catch (const std::exception &) {
        XCTFail(@"Discovery rejected its existing XML shape");
    }
}
@end
