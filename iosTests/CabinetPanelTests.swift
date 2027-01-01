import XCTest
import UIKit
@testable import RBiOS

final class CabinetPanelTests: XCTestCase {
    private let notifications = NotificationCenter()

    private final class Sink: CabinetInputSink {
        var active = true
        var acceptsInput = true
        var cardRequested = false
        var held = Set<Int>()
        var attempts = 0
        var edges = 0
        var releases = 0
        var inserts = 0
        func send(_ key: RBCabinetKey, down: Bool) -> Bool {
            attempts += 1
            guard active, acceptsInput else { return false }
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
        let panel = CabinetPanel(sink: sink, notifications: notifications)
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
    func testDragReentryEndsWithItsTouchAndLeavesOtherKeysHeld() throws {
        let sink = Sink()
        let view = panel(sink)
        let service = try XCTUnwrap(find(view, "cabinet.service") as? UIButton)
        let left = try XCTUnwrap(find(view, "cabinet.left") as? UIButton)
        service.sendActions(for: .touchDown)
        left.sendActions(for: .touchDragEnter)
        XCTAssertEqual(sink.attempts, 1)
        for end in [UIControl.Event.touchUpInside, .touchUpOutside, .touchCancel] {
            let baseline = sink.attempts
            left.sendActions(for: .touchDown)
            left.sendActions(for: .touchDragOutside)
            XCTAssertEqual(sink.held, [RBCabinetKey.service.rawValue])
            left.sendActions(for: .touchDragExit)
            left.sendActions(for: .touchDragEnter)
            XCTAssertEqual(sink.held, [RBCabinetKey.service.rawValue, RBCabinetKey.left.rawValue])
            left.sendActions(for: .touchDragExit)
            left.sendActions(for: end)
            left.sendActions(for: .touchDragEnter)
            XCTAssertEqual(sink.attempts, baseline + 4)
            XCTAssertEqual(sink.held, [RBCabinetKey.service.rawValue])
            XCTAssertNil(left.accessibilityValue)
        }
        left.sendActions(for: .touchDown)
        left.endTracking(nil, with: nil)
        XCTAssertEqual(sink.held, [RBCabinetKey.service.rawValue])
        XCTAssertEqual(sink.releases, 0)
        let beforeCancel = sink.attempts
        service.cancelTracking(with: nil)
        XCTAssertTrue(sink.held.isEmpty)
        service.sendActions(for: .touchCancel)
        XCTAssertEqual(sink.attempts, beforeCancel + 1)
        view.dismissPanel()
    }
    func testRejectedPressAndInactiveLeaseDoNotProduceExtraEdges() throws {
        let sink = Sink()
        let view = panel(sink)
        let key = try XCTUnwrap(find(view, "cabinet.enter") as? UIButton)
        sink.acceptsInput = false
        XCTAssertFalse(key.accessibilityActivate())
        key.sendActions(for: .touchDown)
        sink.acceptsInput = true
        key.sendActions(for: .touchDragEnter)
        key.sendActions(for: .touchUpInside)
        XCTAssertEqual(sink.attempts, 2)
        XCTAssertEqual(sink.edges, 0)

        key.sendActions(for: .touchDown)
        XCTAssertEqual(key.accessibilityValue, "Held")
        XCTAssertFalse(key.accessibilityActivate())
        key.isEnabled = false
        XCTAssertTrue(sink.held.isEmpty)
        key.isEnabled = true
        key.sendActions(for: .touchDown)
        sink.active = false
        key.sendActions(for: .touchCancel)
        key.sendActions(for: .touchDown)
        XCTAssertFalse(key.accessibilityActivate())
        XCTAssertNil(key.accessibilityValue)
        view.dismissPanel()
        XCTAssertEqual(sink.attempts, 5)
        XCTAssertEqual(sink.edges, 3)
        XCTAssertTrue(sink.held.isEmpty)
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
        notifications.post(name: UIApplication.willResignActiveNotification, object: nil)
        XCTAssertTrue(view.isHidden)
        XCTAssertTrue(sink.held.isEmpty)
        XCTAssertTrue((entry.text ?? "").isEmpty)
        XCTAssertEqual(sink.releases, 1)
        XCTAssertEqual(sink.inserts, 2)
    }
    func testBackgroundOrActivationAloneRetiresAllTouchesOnce() throws {
        for name in [UIApplication.didEnterBackgroundNotification, UIApplication.willEnterForegroundNotification,
                     UIApplication.didBecomeActiveNotification] {
            let sink = Sink()
            let view = panel(sink)
            let test = try XCTUnwrap(find(view, "cabinet.test") as? UIButton)
            let up = try XCTUnwrap(find(view, "cabinet.up") as? UIButton)
            var dismissals = 0
            view.onDismiss = { dismissals += 1 }
            test.sendActions(for: .touchDown)
            up.sendActions(for: .touchDown)
            notifications.post(name: name, object: nil)
            XCTAssertTrue(sink.held.isEmpty)
            XCTAssertEqual(sink.edges, 4)
            XCTAssertNil(test.accessibilityValue)
            XCTAssertNil(up.accessibilityValue)
            notifications.post(name: UIApplication.didBecomeActiveNotification, object: nil)
            test.sendActions(for: .touchDragEnter)
            up.sendActions(for: .touchUpInside)
            view.dismissPanel()
            XCTAssertEqual(sink.attempts, 4)
            XCTAssertEqual(sink.releases, 1)
            XCTAssertEqual(dismissals, 1)
        }
    }
    func testDetachedPanelCannotAffectReopenedPanelOnSameSink() throws {
        let sink = Sink()
        let old = panel(sink)
        let parent = UIView(frame: old.bounds)
        parent.addSubview(old)
        let oldKey = try XCTUnwrap(find(old, "cabinet.test") as? UIButton)
        let entry = try XCTUnwrap(find(old, "cabinet.identifier") as? UITextField)
        var dismissals = 0
        old.onDismiss = { dismissals += 1 }
        entry.text = "unfinished"
        oldKey.sendActions(for: .touchDown)
        old.removeFromSuperview()
        XCTAssertEqual(dismissals, 1)
        XCTAssertTrue(sink.held.isEmpty)
        XCTAssertTrue((entry.text ?? "").isEmpty)
        XCTAssertFalse(oldKey.isEnabled)

        let current = panel(sink)
        parent.addSubview(current)
        let currentKey = try XCTUnwrap(find(current, "cabinet.test") as? UIButton)
        currentKey.sendActions(for: .touchDown)
        let baseline = sink.attempts
        oldKey.isEnabled = true
        oldKey.sendActions(for: .touchDown)
        oldKey.sendActions(for: .touchUpInside)
        XCTAssertFalse(oldKey.accessibilityActivate())
        old.dismissPanel()
        XCTAssertEqual(sink.attempts, baseline)
        XCTAssertEqual(sink.held, [RBCabinetKey.test.rawValue])
        XCTAssertEqual(sink.releases, 1)
        XCTAssertEqual(dismissals, 1)
        current.dismissPanel()
    }
    func testAncestorWindowDetachDoesNotRestoreStalePanel() throws {
        let sink = Sink()
        let view = panel(sink)
        let window = UIWindow(frame: view.bounds)
        let parent = UIView(frame: view.bounds)
        window.addSubview(parent)
        parent.addSubview(view)
        XCTAssertTrue(view.window === window)
        let key = try XCTUnwrap(find(view, "cabinet.coin") as? UIButton)
        key.sendActions(for: .touchDown)
        parent.removeFromSuperview()
        XCTAssertEqual(sink.releases, 1)
        XCTAssertTrue(sink.held.isEmpty)
        window.addSubview(parent)
        XCTAssertTrue(view.isHidden)
        XCTAssertFalse(key.accessibilityActivate())
        view.removeFromSuperview()
        XCTAssertEqual(sink.releases, 1)
    }
    func testTopBarSwitchesTrackIndependentDownAndUpEvents() throws {
        let sink = Sink()
        let bar = CabinetBarControls()
        let test = try XCTUnwrap(bar.items.first { $0.accessibilityIdentifier == "cabinet.bar.test" }?.customView as? UIButton)
        let service = try XCTUnwrap(bar.items.first { $0.accessibilityIdentifier == "cabinet.bar.service" }?.customView as? UIButton)
        XCTAssertEqual(test.currentTitle, "TEST")
        XCTAssertEqual(service.currentTitle, "SERVICE")
        XCTAssertFalse(test.isEnabled || service.isEnabled)
        XCTAssertFalse(test.accessibilityActivate())
        bar.bind(sink)
        XCTAssertTrue(test.isEnabled && service.isEnabled)
        XCTAssertFalse(test.isExclusiveTouch || service.isExclusiveTouch)
        test.sendActions(for: .touchDown)
        test.sendActions(for: .touchDown)
        service.sendActions(for: .touchDown)
        XCTAssertEqual(sink.edges, 2)
        XCTAssertEqual(sink.held, [RBCabinetKey.test.rawValue, RBCabinetKey.service.rawValue])
        test.sendActions(for: .touchDragExit)
        XCTAssertEqual(sink.held, [RBCabinetKey.service.rawValue])
        test.sendActions(for: .touchDragEnter)
        service.sendActions(for: .touchUpInside)
        XCTAssertEqual(sink.held, [RBCabinetKey.test.rawValue])
        test.sendActions(for: .touchCancel)
        XCTAssertTrue(sink.held.isEmpty)
        XCTAssertEqual(sink.edges, 6)
        XCTAssertTrue(test.accessibilityActivate())
        XCTAssertTrue(service.accessibilityActivate())
        XCTAssertEqual(sink.edges, 10)
        XCTAssertEqual(sink.releases, 0)
        XCTAssertEqual(sink.inserts, 0)
    }

    func testTopBarReleaseAndLeaseReplacement() throws {
        let old = Sink(), new = Sink()
        let bar = CabinetBarControls()
        let keys = bar.items.compactMap { $0.customView as? UIButton }
        XCTAssertEqual(keys.count, 2)
        bar.bind(old)
        keys.forEach { $0.sendActions(for: .touchDown) }
        bar.bind(new)
        XCTAssertTrue(old.held.isEmpty && new.held.isEmpty)
        keys.forEach { $0.sendActions(for: .touchUpInside) }
        XCTAssertEqual(new.edges, 0)
        keys.forEach { $0.sendActions(for: .touchDown) }
        bar.releaseKeys()
        XCTAssertTrue(new.held.isEmpty)
        XCTAssertEqual(new.edges, 4)
        keys.forEach { $0.sendActions(for: .touchDown) }
        bar.bind(nil)
        XCTAssertTrue(new.held.isEmpty)
        XCTAssertTrue(keys.allSatisfy { !$0.isEnabled && !$0.accessibilityActivate() })
        XCTAssertEqual(new.releases, 0)
        XCTAssertEqual(new.edges, 8)
    }

    func testTopBarServiceEditorSelectsDiscoveryAndCanReturnOffline() throws {
        let suite = UUID().uuidString
        let defaults = try XCTUnwrap(UserDefaults(suiteName: suite))
        defer { defaults.removePersistentDomain(forName: suite) }
        let endpoint = ServiceEndpoint(defaults: defaults)
        let controller = ServiceViewController(store: endpoint)
        controller.loadViewIfNeeded()
        let field = try XCTUnwrap(find(controller.view, "service.url") as? UITextField)
        let save = try XCTUnwrap(find(controller.view, "service.action") as? UIButton)
        XCTAssertNil(endpoint.url)
        XCTAssertEqual(field.text, ServiceEndpoint.suggested)
        field.text = "invalid host"
        field.sendActions(for: .editingChanged)
        XCTAssertFalse(save.isEnabled)
        field.text = "server.invalid:18083/base"
        field.sendActions(for: .editingChanged)
        XCTAssertTrue(save.isEnabled)
        save.sendActions(for: .touchUpInside)
        XCTAssertEqual(endpoint.discoveryURL?.absoluteString, "http://server.invalid:18083/base")
        XCTAssertEqual(defaults.integer(forKey: "serverMode"), 1)
        let restored = ServiceViewController(store: endpoint)
        restored.loadViewIfNeeded()
        let detail = try XCTUnwrap(find(restored.view, "service.result") as? UILabel)
        let input = try XCTUnwrap(find(restored.view, "service.url") as? UITextField)
        restored.lastDiscovery = "HTTP 200 / 22 services received."
        XCTAssertEqual(detail.text, restored.lastDiscovery)
        input.text = "invalid host"
        input.sendActions(for: .editingChanged)
        let validation = detail.text
        restored.lastDiscovery = "Service request failed (HTTP 503)."
        XCTAssertEqual(detail.text, validation)
        let clear = try XCTUnwrap(find(restored.view, "service.secondary") as? UIButton)
        XCTAssertFalse(clear.isHidden)
        clear.sendActions(for: .touchUpInside)
        XCTAssertNil(endpoint.url)
        XCTAssertNil(endpoint.discoveryURL)
        XCTAssertEqual(defaults.integer(forKey: "serverMode"), 0)
    }

    func testStartupUsesHiddenRightEdgeControls() throws {
        let nav = try XCTUnwrap((UIApplication.shared.delegate as? AppDelegate)?.window?.rootViewController as? UINavigationController)
        let controller = try XCTUnwrap(nav.viewControllers.first as? OriginalBootViewController)
        controller.loadViewIfNeeded()
        let edge = try XCTUnwrap(controller.view.gestureRecognizers?.compactMap { $0 as? UIScreenEdgePanGestureRecognizer }.first)
        XCTAssertEqual(edge.edges, .right)
        XCTAssertEqual(edge.maximumNumberOfTouches, 1)
        XCTAssertNil(find(controller.view, "cabinet.panel"))
        let left = try XCTUnwrap(controller.navigationItem.leftBarButtonItems)
        let right = try XCTUnwrap(controller.navigationItem.rightBarButtonItems)
        let editor = try XCTUnwrap(left.first { $0.accessibilityIdentifier == "service.settings" })
        XCTAssertEqual(editor.title,"Service URL")
        XCTAssertNotNil(editor.action)
        XCTAssertEqual(right.compactMap { ($0.customView as? UIButton)?.currentTitle },["SERVICE","TEST"])
        XCTAssertFalse((left + right).contains { $0.title == "Test Service" })
        XCTAssertTrue(controller.navigationItem.titleView?.accessibilityLabel?.contains(StartupDiagnostics.build) == true)
    }
}
