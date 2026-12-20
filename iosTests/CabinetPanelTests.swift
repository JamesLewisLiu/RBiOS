import XCTest
import UIKit
@testable import RBiOS

final class CabinetPanelTests: XCTestCase {
    private final class Sink: CabinetInputSink {
        var active = true
        var cardRequested = false
        var held = Set<Int>()
        var edges = 0
        var releases = 0
        var inserts = 0
        func send(_ key: RBCabinetKey, down: Bool) -> Bool {
            guard active else { return false }
            if down { held.insert(key.rawValue) } else { held.remove(key.rawValue) }
            edges += 1
            return true
        }
        func releaseAll() { releases += 1; held.removeAll() }
        func insertCard(_ identifier: String) -> Bool {
            inserts += 1
            cardRequested = identifier.count == 16
            return cardRequested
        }
        func ejectCard() -> Bool { cardRequested = false; return true }
    }
    private func find(_ view: UIView, _ id: String) -> UIView? {
        if view.accessibilityIdentifier == id { return view }
        for child in view.subviews {
            if let match = find(child, id) { return match }
        }
        return nil
    }
    private func panel(_ sink: Sink) -> CabinetPanel {
        let panel = CabinetPanel(sink: sink)
        panel.frame = CGRect(x: 0, y: 0, width: 768, height: 1024)
        panel.setNeedsLayout()
        panel.layoutIfNeeded()
        return panel
    }
    func testButtonEdgesAndSimultaneousRelease() throws {
        let sink = Sink()
        let view = panel(sink)
        for id in ["test", "service", "coin", "up", "down", "left", "right", "enter"] {
            let button = try XCTUnwrap(find(view, "cabinet." + id) as? UIButton)
            XCTAssertGreaterThanOrEqual(button.bounds.width, 44)
            XCTAssertGreaterThanOrEqual(button.bounds.height, 44)
            XCTAssertTrue(view.bounds.contains(button.convert(button.bounds, to: view)))
            let baseline = sink.edges
            button.sendActions(for: .touchDown)
            button.sendActions(for: .touchDragEnter)
            XCTAssertEqual(sink.edges, baseline + 1)
            button.sendActions(for: .touchDragExit)
            XCTAssertTrue(sink.held.isEmpty)
            button.sendActions(for: .touchDragEnter)
            button.sendActions(for: .touchCancel)
            XCTAssertEqual(sink.edges, baseline + 4)
            XCTAssertTrue(button.accessibilityActivate())
            XCTAssertEqual(sink.edges, baseline + 6)
            button.sendActions(for: .touchDown)
            button.sendActions(for: .touchUpOutside)
            XCTAssertTrue(sink.held.isEmpty)
        }
        let test = try XCTUnwrap(find(view, "cabinet.test") as? UIButton)
        let service = try XCTUnwrap(find(view, "cabinet.service") as? UIButton)
        test.sendActions(for: .touchDown)
        service.sendActions(for: .touchDown)
        XCTAssertEqual(sink.held, Set([RBCabinetKey.test.rawValue, RBCabinetKey.service.rawValue]))
        try XCTUnwrap(find(view, "cabinet.close") as? UIButton).sendActions(for: .touchUpInside)
        XCTAssertTrue(sink.held.isEmpty)
        XCTAssertEqual(sink.releases, 1)
        XCTAssertFalse(test.accessibilityActivate())
        view.dismissPanel()
        XCTAssertEqual(sink.releases, 1)
    }
    func testPrivateEntryAndBackgroundRelease() throws {
        let sink = Sink()
        let view = panel(sink)
        let entry = try XCTUnwrap(find(view, "cabinet.identifier") as? UITextField)
        let action = try XCTUnwrap(find(view, "cabinet.card") as? UIButton)
        XCTAssertTrue(entry.isSecureTextEntry)
        XCTAssertEqual(sink.inserts, 0)
        entry.text = "invalid"
        action.sendActions(for: .touchUpInside)
        XCTAssertTrue((entry.text ?? "").isEmpty)
        XCTAssertFalse(sink.cardRequested)
        // This sink checks length only. No test identity reaches a reader.
        entry.text = String(repeating: "x", count: 16)
        action.sendActions(for: .touchUpInside)
        XCTAssertTrue(sink.cardRequested)
        XCTAssertFalse(entry.isEnabled)
        XCTAssertEqual(action.title(for: .normal), "Eject")
        XCTAssertTrue((entry.text ?? "").isEmpty)
        action.sendActions(for: .touchUpInside)
        XCTAssertFalse(sink.cardRequested)
        XCTAssertTrue(entry.isEnabled)
        entry.text = "unfinished"
        try XCTUnwrap(find(view, "cabinet.down") as? UIButton).sendActions(for: .touchDown)
        NotificationCenter.default.post(name: UIApplication.willResignActiveNotification, object: nil)
        XCTAssertTrue(sink.held.isEmpty)
        XCTAssertTrue((entry.text ?? "").isEmpty)
        XCTAssertEqual(sink.releases, 1)
        XCTAssertEqual(sink.inserts, 2)
    }
    func testStartupUsesHiddenRightEdgeControls() throws {
        let nav = try XCTUnwrap((UIApplication.shared.delegate as? AppDelegate)?.window?.rootViewController as? UINavigationController)
        let controller = try XCTUnwrap(nav.viewControllers.first as? OriginalBootViewController)
        controller.loadViewIfNeeded()
        let edge = try XCTUnwrap(controller.view.gestureRecognizers?.compactMap { $0 as? UIScreenEdgePanGestureRecognizer }.first)
        XCTAssertEqual(edge.edges, .right)
        XCTAssertEqual(edge.maximumNumberOfTouches, 1)
        XCTAssertNil(find(controller.view, "cabinet.panel"))
    }
}
