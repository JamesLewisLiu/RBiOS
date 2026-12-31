import XCTest
import UIKit
@testable import RBiOS

final class OriginalStartupTests: XCTestCase {
    func testOriginalXmlFeedsBootImage() throws {
        let xml = """
        <?xml version="1.0" encoding="UTF-8"?>
        <config><desc><nr_desc __type="u16">2048</nr_desc></desc><fs><root><device __type="str">.</device><option __type="str">posix=0</option></root></fs></config>
        """
        let image = try RBOriginalStartup.configurationImage(xml: Data(xml.utf8))
        XCTAssertEqual(image.count, 2528)
        XCTAssertEqual(image[68], 0); XCTAssertEqual(image[69], 8)
        XCTAssertEqual(image[155], 46)
        XCTAssertEqual(image[418], 48)
    }
    func testShiftJisRoundTripPreservesOriginalBytes() throws {
        var input = Data("<?xml version=\"1.0\" encoding=\"Shift-JIS\"?><config><fs><root><device __type=\"str\">".utf8)
        input.append(contentsOf: [0x93, 0xfa, 0x96, 0x7b, 0x8c, 0xea])
        input.append(Data("</device></root></fs></config>".utf8))
        let image = try RBOriginalStartup.configurationImage(xml: input)
        XCTAssertEqual(Array(image[155..<162]), [0x93, 0xfa, 0x96, 0x7b, 0x8c, 0xea, 0])
    }
    func testMalformedAndUnrecoveredXmlFailWithoutBootImage() {
        for xml in ["<config>", "<other/>", "<config><x __type=\"double\">1</x></config>",
                    "<!DOCTYPE config [<!ENTITY x SYSTEM 'http://127.0.0.1:1/'>]><config>&x;</config>"] {
            XCTAssertThrowsError(try RBOriginalStartup.configurationImage(xml: Data(xml.utf8)))
        }
    }
    func testEntityAndCDATAFeedOriginalStringBytes() throws {
        let xml = "<config><fs><root><device __type=\"str\">a&amp;b<![CDATA[<c>]]></device></root></fs></config>"
        let image = try RBOriginalStartup.configurationImage(xml: Data(xml.utf8))
        XCTAssertEqual(Array(image[155..<162]), [97, 38, 98, 60, 99, 62, 0])
        var cp932 = Data("<?xml version=\"1.0\" encoding=\"Shift-JIS\"?><config><fs><root><device __type=\"str\"><![CDATA[".utf8)
        cp932.append(contentsOf: [0x93, 0xfa, 0x96, 0x7b, 0x8c, 0xea])
        cp932.append(Data("]]></device></root></fs></config>".utf8))
        let cdataImage = try RBOriginalStartup.configurationImage(xml: cp932)
        XCTAssertEqual(Array(cdataImage[155..<162]), [0x93, 0xfa, 0x96, 0x7b, 0x8c, 0xea, 0])
    }
    func testMissingOriginalDllDoesNotEnterHarness() {
        XCTAssertThrowsError(try RBOriginalStartup().start(at: URL(fileURLWithPath: "/rbios-no-fixture")))
    }
    func testLongShiftJisDeclarationDoesNotFallBackToUtf8() throws {
        var input = Data(("<?xml version=\"1.0\"" + String(repeating: " ", count: 1100) + "encoding=\"Shift-JIS\"?>\r\n<config><fs><root><device __type=\"str\">").utf8)
        input.append(contentsOf: [0x93, 0xfa, 0x96, 0x7b, 0x8c, 0xea])
        input.append(Data("</device></root></fs></config>\r\n".utf8))
        let image = try RBOriginalStartup.configurationImage(xml: input)
        XCTAssertEqual(Array(image[155..<162]), [0x93, 0xfa, 0x96, 0x7b, 0x8c, 0xea, 0])
    }
    func testOriginalLiteralLineEndingsSurviveXmlTokenization() throws {
        for content in ["a\r\nb\rc", "<![CDATA[a\r\nb\rc]]>"] {
            let xml = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\r\n<config>\r\n<fs><root><device __type=\"str\">\(content)</device></root></fs>\r\n</config>\r\n"
            let image = try RBOriginalStartup.configurationImage(xml: Data(xml.utf8))
            XCTAssertEqual(Array(image[155..<163]), [97, 13, 10, 98, 13, 99, 0, 0])
        }
    }
    func testBomHandlingAndUnsupportedDeclarations() throws {
        var utf8 = Data([0xef, 0xbb, 0xbf])
        utf8.append(Data("<?xml version=\"1.0\" encoding=\"UTF-8\"?><config/>".utf8))
        XCTAssertEqual(try RBOriginalStartup.configurationImage(xml: utf8).count, 2528)
        var conflict = Data([0xef, 0xbb, 0xbf])
        conflict.append(Data("<?xml version=\"1.0\" encoding=\"Shift-JIS\"?><config/>".utf8))
        XCTAssertThrowsError(try RBOriginalStartup.configurationImage(xml: conflict))
        let utf16 = try XCTUnwrap("<?xml version=\"1.0\" encoding=\"UTF-16\"?><config/>".data(using: .utf16))
        XCTAssertThrowsError(try RBOriginalStartup.configurationImage(xml: utf16))
        XCTAssertThrowsError(try RBOriginalStartup.configurationImage(xml: Data("<!DOCTYPE config><config/>".utf8)))
    }
    func testOriginalAttributeWhitespaceSurvivesXmlTokenization() throws {
        let literal = "<config><v id=\"a\tb\nc\rd\"/></config>"
        let references = "<config><v id=\"a&#9;b&#10;c&#13;d\"/></config>"
        let bytes = try RBOriginalStartup.propertyDocumentData(xml: Data(literal.utf8))
        XCTAssertEqual(bytes, try RBOriginalStartup.propertyDocumentData(xml: Data(references.utf8)))
        XCTAssertNotNil(bytes.range(of: Data([97, 9, 98, 10, 99, 13, 100, 0])))
    }
    func testCp932CdataDelimiterOverlapIsRejected() {
        var xml = Data("<?xml version=\"1.0\" encoding=\"Shift-JIS\"?><config><fs><root><device __type=\"str\"><![CDATA[".utf8)
        // 0x815d is a CP932 character whose trail byte equals ']'.
        xml.append(contentsOf: [0x81, 0x5d, 0x5d, 0x3e, 13])
        xml.append(Data("]]></device></root></fs></config>".utf8))
        // The original reader rejects this ambiguous byte sequence too.
        XCTAssertThrowsError(try RBOriginalStartup.configurationImage(xml: xml))
    }
    private func assertServiceReply(_ data: Data, _ state: String, count: Int = 0, status: Int = 0,
                                    file: StaticString = #filePath, line: UInt = #line) {
        let result = RBOriginalStartup.inspectServiceReply(data)
        XCTAssertEqual(Set(result.keys), ["state", "count", "status"], file: file, line: line)
        XCTAssertEqual(result["state"] as? String, state, file: file, line: line)
        XCTAssertEqual((result["count"] as? NSNumber)?.intValue, count, file: file, line: line)
        XCTAssertEqual((result["status"] as? NSNumber)?.intValue, status, file: file, line: line)
    }
    func testServiceReplyReturnsOnlySummaryForXmlAndBinary() throws {
        let xml = """
        <?xml version="1.0" encoding="UTF-8"?>
        <response><services status="0" expire="60">
          <item name="one" url="http://example.invalid:8080/a"/>
          <item name="two" url="https://example.invalid/b?x=1&amp;y=2"/>
        </services></response>
        """
        let data = Data(xml.utf8)
        assertServiceReply(data, "valid", count: 2)
        let binary = try RBOriginalStartup.propertyDocumentData(xml: data)
        XCTAssertEqual(binary.first, 0xa0)
        assertServiceReply(binary, "valid", count: 2)
        assertServiceReply(binary.dropLast(), "invalid")

        var embeddedNull = binary
        let name = try XCTUnwrap(embeddedNull.range(of: Data("one\0".utf8)))
        embeddedNull[name.lowerBound + 1] = 0
        assertServiceReply(embeddedNull, "invalid")
    }
    func testServiceReplyRejectsDuplicateBinaryStatus() throws {
        let xml = "<response><services shadow='8' status='0'/></response>"
        var binary = try RBOriginalStartup.propertyDocumentData(xml: Data(xml.utf8))
        // Both names have six characters. Copy the packed status name over
        // shadow without changing the section lengths or the two values.
        let marker = Data([0x2e, 6])
        let first = try XCTUnwrap(binary.range(of: marker))
        let second = try XCTUnwrap(binary.range(of: marker, options: .backwards))
        guard second.lowerBound == first.upperBound + 5, second.upperBound + 5 <= binary.endIndex else {
            return XCTFail("Unexpected packed attribute layout")
        }
        let status = binary[second.upperBound..<(second.upperBound + 5)]
        binary.replaceSubrange(first.upperBound..<second.lowerBound, with: status)
        assertServiceReply(binary, "invalid")
    }
    func testServiceReplyDistinguishesEmptyFromRejected() throws {
        assertServiceReply(Data("<response><services status='0'/></response>".utf8), "empty")
        let rejected = Data("""
        <response><services status="2015">
          <item name="one" url="https://example.invalid/"/>
        </services></response>
        """.utf8)
        assertServiceReply(rejected, "rejected", status: 2015)
        assertServiceReply(try RBOriginalStartup.propertyDocumentData(xml: rejected), "rejected", status: 2015)
        assertServiceReply(Data("<response status='9'><services status='0'/></response>".utf8), "rejected", status: 9)
    }
    func testServiceReplyRejectsWrongEnvelopeAndMalformedStatus() {
        for xml in ["", "OK", "<html><services status='0'/></html>", "<response/>",
                    "<response><services/></response>", "<response><services status='0'/>",
                    "<response><other><services status='0'/></other></response>",
                    "<response><services status='0'/><services status='0'/></response>",
                    "<response><services status='0'>unexpected</services></response>"] {
            assertServiceReply(Data(xml.utf8), "invalid")
        }
        for code in ["", " ", " 0", "-1", "+0", "0x0", "0x", "0.0", "4294967296"] {
            assertServiceReply(Data("<response><services status='\(code)'/></response>".utf8), "invalid")
        }
    }
    func testServiceReplyRejectsMalformedItemsEvenAlongsideValidOnes() throws {
        let item = "<item name='one' url='http://example.invalid/'/>"
        for bad in ["<item/>", "<item name='two'/>", "<item url='http://example.invalid/'/>",
                    "<item name=' ' url='http://example.invalid/'/>", "<item name='two' url=''/>",
                    "<item name='two' url='broken'/>", "<item name='two' url='https://'/>",
                    "<other>\(item)</other>", "<item name='two' url='http://example.invalid/'>text</item>"] {
            let data = Data("<response><services status='0'>\(item)\(bad)</services></response>".utf8)
            assertServiceReply(data, "invalid")
            assertServiceReply(try RBOriginalStartup.propertyDocumentData(xml: data), "invalid")
        }
    }
    func testServiceReplyBoundsAndEntityRejection() throws {
        let empty = "<response><services status='0'/></response>"
        let limit = 256 * 1024
        var data = Data(empty.utf8)
        data.append(Data(repeating: 0x20, count: limit - data.count))
        assertServiceReply(data, "empty")
        data.append(0x20)
        assertServiceReply(data, "invalid")
        let items = String(repeating: "<item name='n' url='http://example.invalid'/>", count: 4097)
        let excessive = Data("<response><services status='0'>\(items)</services></response>".utf8)
        let binary = try RBOriginalStartup.propertyDocumentData(xml: excessive)
        XCTAssertLessThan(excessive.count, limit)
        XCTAssertLessThan(binary.count, limit)
        assertServiceReply(excessive, "invalid")
        assertServiceReply(binary, "invalid")
        let attributes = (1...17).map { "a\($0)='x'" }.joined(separator: " ")
        for xml in ["<!DOCTYPE response>\(empty)",
                    "<!DOCTYPE response [<!ENTITY x SYSTEM 'urn:invalid'>]>\(empty)",
                    "<!DOCTYPE response [<!ENTITY x '0'>]><response><services status='&x;'/></response>",
                    "<response \(attributes)><services status='0'/></response>",
                    "<response><services status='0' __count='1'/></response>",
                    "<response><services status='0' __type='u32' __count='4194304'/></response>",
                    String(repeating: "<a>", count: 512) + String(repeating: "</a>", count: 512)] {
            assertServiceReply(Data(xml.utf8), "invalid")
        }
    }
    func testDefaultApplicationRootIsOriginalStartup() throws {
        let root = try XCTUnwrap((UIApplication.shared.delegate as? AppDelegate)?.window?.rootViewController as? UINavigationController)
        XCTAssertTrue(root.viewControllers.first is OriginalBootViewController)
    }
}
