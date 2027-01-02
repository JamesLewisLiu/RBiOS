import UIKit

// Input and a read-only preview of TEST requests for this display lease.
protocol CabinetInputSink: AnyObject {
    var active: Bool { get }
    var cardRequested: Bool { get }
    var lampPreview: Data { get }
    func send(_ key: RBCabinetKey, down: Bool) -> Bool
    func releaseAll()
    func insertCard(_ identifier: String) -> Bool
    func ejectCard() -> Bool
}
extension RBCabinetControls: CabinetInputSink {}

private final class CabinetKeyButton: UIButton {
    private let key: RBCabinetKey
    private let color: UIColor
    private let base: UIColor
    private let bar: Bool
    private weak var sink: CabinetInputSink?
    // Only a drag out of an accepted press can arm a drag back in.
    private enum TouchState { case idle, held, outside }
    private var touchState = TouchState.idle

    init(_ key: RBCabinetKey, label: String, symbol: String? = nil,
         color: UIColor = .white, sink: CabinetInputSink?, bar: Bool = false) {
        self.bar = bar
        base = bar ? .clear : UIColor(white: 0.175, alpha: 1)
        self.key = key
        self.color = color
        self.sink = sink
        super.init(frame: .zero)
        isExclusiveTouch = false
        accessibilityIdentifier = (bar ? "cabinet.bar." : "cabinet.") + label.lowercased()
        accessibilityLabel = label
        layer.cornerRadius = 12
        layer.cornerCurve = .continuous
        titleLabel?.font = .systemFont(ofSize: bar ? 15 : 14, weight: bar ? .semibold : .bold)
        if bar {
            setTitleColor(.tertiaryLabel, for: .disabled)
            accessibilityHint = "Hold to keep the cabinet key pressed."
            widthAnchor.constraint(equalToConstant: key == .test ? 48 : 76).isActive = true
            heightAnchor.constraint(equalToConstant: 44).isActive = true
        }
        if let symbol = symbol {
            let config = UIImage.SymbolConfiguration(pointSize: 17, weight: .semibold)
            setImage(UIImage(systemName: symbol, withConfiguration: config), for: .normal)
        } else {
            setTitle(label, for: .normal)
        }
        paint()
        addTarget(self, action: #selector(down), for: .touchDown)
        addTarget(self, action: #selector(dragEnter), for: .touchDragEnter)
        addTarget(self, action: #selector(dragExit), for: [.touchDragExit, .touchDragOutside])
        addTarget(self, action: #selector(endTouch), for: [.touchUpInside, .touchUpOutside, .touchCancel])
    }
    required init?(coder: NSCoder) { fatalError("Programmatic control") }

    private func paint() {
        let pressed = touchState == .held
        backgroundColor = pressed ? color : base
        tintColor = pressed ? (bar ? .white : .black) : color
        setTitleColor(tintColor, for: .normal)
        accessibilityValue = pressed ? "Held" : nil
    }
    private func press() -> Bool {
        guard isEnabled, touchState == .idle, let sink = sink, sink.active,
              sink.send(key, down: true) else { return false }
        touchState = .held
        paint()
        return true
    }
    private func releaseKey() -> Bool {
        let held = touchState == .held
        touchState = .idle
        guard held else { return false }
        paint()
        guard let sink = sink, sink.active else { return false }
        return sink.send(key, down: false)
    }
    @objc private func down() {
        if touchState == .outside { touchState = .idle }
        _ = press()
    }
    @objc private func dragEnter() {
        if touchState == .outside { down() }
    }
    @objc private func dragExit() {
        if touchState == .held, releaseKey() { touchState = .outside }
    }
    @objc private func endTouch() { _ = releaseKey() }
    override func endTracking(_ touch: UITouch?, with event: UIEvent?) {
        endTouch()
        super.endTracking(touch, with: event)
    }
    override func cancelTracking(with event: UIEvent?) {
        endTouch()
        super.cancelTracking(with: event)
    }
    override var isEnabled: Bool {
        didSet { if !isEnabled { endTouch() } }
    }
    func bind(_ port: CabinetInputSink?) {
        // Release against the old lease before publishing a new one.
        if sink !== port { endTouch() }
        sink = port
        isEnabled = port != nil
    }
    override func willMove(toWindow newWindow: UIWindow?) {
        if window != nil && newWindow !== window { endTouch() }
        super.willMove(toWindow: newWindow)
    }
    func retire() { bind(nil) }
    override func accessibilityActivate() -> Bool {
        press() && releaseKey()
    }
}

// Reuse the panel's down, drag, up and cancellation behavior. These items
// belong to the navigation bar, so the original scene remains visible.
final class CabinetBarControls {
    private let test = CabinetKeyButton(.test, label: "TEST", color: .systemBlue, sink: nil, bar: true)
    private let service = CabinetKeyButton(.service, label: "SERVICE", color: .systemBlue, sink: nil, bar: true)
    let items: [UIBarButtonItem]

    init() {
        // The first right bar item appears at the trailing edge.
        items = [service, test].map { button in
            let item = UIBarButtonItem(customView: button)
            item.accessibilityIdentifier = button.accessibilityIdentifier
            return item
        }
        bind(nil)
    }

    func bind(_ sink: CabinetInputSink?) {
        let enabled = sink?.active == true
        test.bind(enabled ? sink : nil)
        service.bind(enabled ? sink : nil)
        for item in items { item.isEnabled = enabled }
    }

    func releaseKeys() {
        test.cancelTracking(with: nil)
        service.cancelTracking(with: nil)
    }
}

final class CabinetPanel: UIView {
    private let sink: CabinetInputSink
    private let notifications: NotificationCenter
    private let sheet = UIView()
    private let scroll = UIScrollView()
    private let contents = UIStackView()
    private let closeButton = UIButton(type: .system)
    private let entry = UITextField()
    private let cardAction = UIButton(type: .system)
    private let cardNote = UILabel()
    private var inputSummary: UILabel?
    private var lamps: [UIView] = []
    private var displayedLamps = Data()
    private var keys: [CabinetKeyButton] = []
    private var dismissed = false
    private let mint = UIColor(red: 0.44, green: 0.93, blue: 0.82, alpha: 1)
    private let amber = UIColor(red: 1, green: 0.77, blue: 0.41, alpha: 1)
    private let secondary = UIColor(white: 0.76, alpha: 1)
    var onDismiss: (() -> Void)?

    init(sink: CabinetInputSink, notifications: NotificationCenter = .default) {
        self.sink = sink
        self.notifications = notifications
        super.init(frame: .zero)
        accessibilityIdentifier = "cabinet.panel"
        accessibilityViewIsModal = true
        overrideUserInterfaceStyle = .dark
        let scrim = UIButton(type: .custom)
        scrim.backgroundColor = UIColor.black.withAlphaComponent(0.32)
        scrim.addTarget(self, action: #selector(dismissPanel), for: .touchUpInside)
        scrim.isAccessibilityElement = false
        addSubview(scrim)
        scrim.frame = bounds
        scrim.autoresizingMask = [.flexibleWidth, .flexibleHeight]

        sheet.layer.cornerRadius = 22
        sheet.layer.cornerCurve = .continuous
        sheet.layer.borderColor = UIColor(white: 1, alpha: 0.14).cgColor
        sheet.layer.borderWidth = 1
        sheet.backgroundColor = UIColor(white: 0.095, alpha: 1)
        sheet.clipsToBounds = true
        addSubview(sheet)
        sheet.addSubview(scroll)
        scroll.addSubview(contents)
        scroll.delaysContentTouches = false
        scroll.keyboardDismissMode = .interactive
        scroll.contentInsetAdjustmentBehavior = .never
        contents.axis = .vertical
        contents.spacing = 12
        for v in [sheet, scroll, contents] { v.translatesAutoresizingMaskIntoConstraints = false }
        let safe = safeAreaLayoutGuide
        let width = sheet.widthAnchor.constraint(equalToConstant: 348)
        let height = sheet.heightAnchor.constraint(equalTo: contents.heightAnchor, constant: 36)
        width.priority = .defaultHigh
        height.priority = .defaultHigh
        NSLayoutConstraint.activate([
            width, height,
            sheet.widthAnchor.constraint(lessThanOrEqualTo: safe.widthAnchor, constant: -24),
            sheet.trailingAnchor.constraint(equalTo: safe.trailingAnchor, constant: -12),
            sheet.centerYAnchor.constraint(equalTo: safe.centerYAnchor),
            sheet.heightAnchor.constraint(lessThanOrEqualTo: safe.heightAnchor, constant: -24),
            scroll.topAnchor.constraint(equalTo: sheet.topAnchor),
            scroll.leadingAnchor.constraint(equalTo: sheet.leadingAnchor),
            scroll.bottomAnchor.constraint(equalTo: sheet.bottomAnchor),
            scroll.trailingAnchor.constraint(equalTo: sheet.trailingAnchor),
            contents.leadingAnchor.constraint(equalTo: scroll.contentLayoutGuide.leadingAnchor, constant: 18),
            contents.trailingAnchor.constraint(equalTo: scroll.contentLayoutGuide.trailingAnchor, constant: -18),
            contents.topAnchor.constraint(equalTo: scroll.contentLayoutGuide.topAnchor, constant: 14),
            contents.bottomAnchor.constraint(equalTo: scroll.contentLayoutGuide.bottomAnchor, constant: -22),
            contents.widthAnchor.constraint(equalTo: scroll.frameLayoutGuide.widthAnchor, constant: -36)
        ])
        let header = text("Cabinet controls", size: 21, weight: .bold, color: .white)
        header.accessibilityTraits = .header
        closeButton.accessibilityIdentifier = "cabinet.close"
        closeButton.accessibilityLabel = "Close cabinet controls"
        closeButton.tintColor = secondary
        closeButton.setImage(UIImage(systemName: "xmark.circle.fill", withConfiguration:
            UIImage.SymbolConfiguration(pointSize: 24)), for: .normal)
        closeButton.addTarget(self, action: #selector(dismissPanel), for: .touchUpInside)
        closeButton.widthAnchor.constraint(equalToConstant: 44).isActive = true
        let top = row([header, closeButton], height: 44, equal: false)
        contents.addArrangedSubview(top)
        contents.setCustomSpacing(0, after: top)
        if sink is RBCabinetControls {
            let summary = text("", size: 13, weight: .semibold, color: mint)
            summary.accessibilityIdentifier = "cabinet.io"
            inputSummary = summary
            contents.addArrangedSubview(summary)
        }
        contents.addArrangedSubview(text("Physical USB I/O unavailable", size: 14, weight: .semibold, color: amber))
        let note = text("Buttons send input only. They cannot authorize a device, add credit or sign in.")
        contents.addArrangedSubview(note)
        contents.setCustomSpacing(18, after: note)
        contents.addArrangedSubview(row([key(.test, "TEST", color: mint), key(.service, "SERVICE", color: mint),
                                        key(.coin, "COIN", color: amber)], height: 52))
        separator()
        contents.addArrangedSubview(text("Menu input", size: 15, weight: .semibold, color: .white))
        let pad = UIStackView(arrangedSubviews: [
            row([UIView(), key(.up, "Up", symbol: "chevron.up"), UIView()], height: 48),
            row([key(.left, "Left", symbol: "chevron.left"), key(.enter, "ENTER", color: mint),
                 key(.right, "Right", symbol: "chevron.right")], height: 48),
            row([UIView(), key(.down, "Down", symbol: "chevron.down"), UIView()], height: 48)
        ])
        pad.axis = .vertical
        pad.spacing = 8
        contents.addArrangedSubview(pad)
        separator()
        addLampPreview()
        separator()
        contents.addArrangedSubview(text("Session card", size: 15, weight: .semibold, color: .white))
        entry.accessibilityIdentifier = "cabinet.identifier"
        entry.accessibilityLabel = "Test card identifier, 16 hexadecimal digits"
        entry.isSecureTextEntry = true
        entry.keyboardType = .asciiCapable
        entry.autocorrectionType = .no
        entry.spellCheckingType = .no
        entry.smartDashesType = .no
        entry.smartQuotesType = .no
        entry.returnKeyType = .done
        entry.font = .monospacedSystemFont(ofSize: 15, weight: .regular)
        entry.backgroundColor = UIColor(white: 0.16, alpha: 1)
        entry.layer.cornerRadius = 10
        entry.leftView = UIView(frame: CGRect(x: 0, y: 0, width: 10, height: 1))
        entry.leftViewMode = .always
        entry.addTarget(self, action: #selector(endEntry), for: .editingDidEndOnExit)
        cardAction.accessibilityIdentifier = "cabinet.card"
        cardAction.tintColor = mint
        cardAction.titleLabel?.font = .systemFont(ofSize: 16, weight: .semibold)
        cardAction.addTarget(self, action: #selector(changeCard), for: .touchUpInside)
        cardAction.widthAnchor.constraint(equalToConstant: 74).isActive = true
        contents.addArrangedSubview(row([entry, cardAction], height: 46, equal: false))
        cardNote.accessibilityIdentifier = "cabinet.card.note"
        cardNote.numberOfLines = 0
        cardNote.font = .systemFont(ofSize: 13)
        contents.addArrangedSubview(cardNote)
        refreshCard()
        refreshIndicators()
        inputTimer = Timer.scheduledTimer(withTimeInterval: 0.1, repeats: true) { [weak self] timer in
            guard let self = self else { timer.invalidate(); return }
            self.refreshIndicators()
        }
        // A panel that missed suspension must not carry a touch into the next activation.
        for name in [UIApplication.willResignActiveNotification, UIApplication.didEnterBackgroundNotification,
                     UIApplication.willEnterForegroundNotification, UIApplication.didBecomeActiveNotification] {
            notifications.addObserver(self, selector: #selector(lifecycleChanged(_:)), name: name, object: nil)
        }
        notifications.addObserver(self, selector: #selector(keyboard(_:)), name: UIResponder.keyboardWillChangeFrameNotification, object: nil)
    }
    required init?(coder: NSCoder) { fatalError("Programmatic panel") }

    private func text(_ value: String, size: CGFloat = 14, weight: UIFont.Weight = .regular,
                      color: UIColor? = nil) -> UILabel {
        let label = UILabel()
        label.text = value
        label.numberOfLines = 0
        label.font = .systemFont(ofSize: size, weight: weight)
        label.textColor = color ?? secondary
        return label
    }
    private func row(_ items: [UIView], height: CGFloat, equal: Bool = true) -> UIStackView {
        let stack = UIStackView(arrangedSubviews: items)
        stack.spacing = 8
        stack.distribution = equal ? .fillEqually : .fill
        stack.heightAnchor.constraint(equalToConstant: height).isActive = true
        return stack
    }
    private func separator() {
        let line = UIView()
        line.backgroundColor = UIColor.white.withAlphaComponent(0.13)
        line.heightAnchor.constraint(equalToConstant: 1).isActive = true
        contents.addArrangedSubview(line)
    }
    private func addLampPreview() {
        func swatch(_ id: String, _ name: String) -> UIView {
            let view = UIView()
            view.layer.cornerRadius = 4
            view.layer.borderWidth = 1
            view.layer.borderColor = UIColor(white: 0.5, alpha: 1).cgColor
            view.isAccessibilityElement = true
            view.accessibilityTraits = .image
            view.accessibilityIdentifier = id
            view.accessibilityLabel = name
            lamps.append(view)
            return view
        }
        let title = text("TEST lamp preview", size: 15, weight: .semibold, color: .white)
        title.accessibilityTraits = .header
        title.setContentHuggingPriority(.defaultHigh, for: .horizontal)
        let range = text("Poles 1–18", size: 13)
        range.textAlignment = .right
        let heading = UIStackView(arrangedSubviews: [title, range])
        heading.alignment = .firstBaseline
        let poles = row((1...18).map { swatch("cabinet.pole.\($0)", "Pole \($0)") }, height: 20)
        poles.spacing = 3
        // Group order in the request differs from the menu's row order.
        let names = ["Woofer", "Escutcheon", "Title", "Title up"]
        let labels = names.map { name -> UILabel in
            let label = text(name, size: 13, weight: .medium)
            label.textAlignment = .center
            label.numberOfLines = 1
            label.adjustsFontSizeToFitWidth = true
            label.isAccessibilityElement = false
            return label
        }
        let groups = row(names.enumerated().map { index, name in
            swatch("cabinet.lamp.\(index + 1)", "\(name) lamp")
        }, height: 18)
        let note = text("Physical LEDs unavailable", size: 13, color: amber)
        note.accessibilityIdentifier = "cabinet.lamp.note"
        let preview = UIStackView(arrangedSubviews: [heading, poles, row(labels, height: 17), groups, note])
        preview.axis = .vertical
        preview.spacing = 6
        preview.semanticContentAttribute = .forceLeftToRight
        contents.addArrangedSubview(preview)
    }
    func refreshIndicators() {
        guard !dismissed else { return }
        inputSummary?.text = (sink as? RBCabinetControls)?.inputSummary
        showLamps(sink.active ? sink.lampPreview : Data())
    }
    private func showLamps(_ data: Data) {
        let count = lamps.count * 3
        let colors = data.count == count ? data : Data(repeating: 0, count: count)
        guard colors != displayedLamps else { return }
        displayedLamps = colors
        for (index, lamp) in lamps.enumerated() {
            let offset = colors.startIndex + index * 3
            let r = colors[offset], g = colors[offset + 1], b = colors[offset + 2]
            lamp.backgroundColor = UIColor(red: CGFloat(r) / 127, green: CGFloat(g) / 127,
                                           blue: CGFloat(b) / 127, alpha: 1)
            switch (r, g, b) {
            case (0, 0, 0): lamp.accessibilityValue = "Off"
            case (127, 0, 0): lamp.accessibilityValue = "Red"
            case (0, 127, 0): lamp.accessibilityValue = "Green"
            case (0, 0, 127): lamp.accessibilityValue = "Blue"
            case (127, 127, 127): lamp.accessibilityValue = "White"
            default: lamp.accessibilityValue = "Red \(r), green \(g), blue \(b)"
            }
        }
    }
    private func key(_ key: RBCabinetKey, _ label: String, symbol: String? = nil,
                     color: UIColor = .white) -> UIButton {
        let button = CabinetKeyButton(key, label: label, symbol: symbol, color: color, sink: sink)
        keys.append(button)
        return button
    }
    @objc private func keyboard(_ note: Notification) {
        guard let frame = note.userInfo?[UIResponder.keyboardFrameEndUserInfoKey] as? CGRect,
              let screen = window?.screen else { return }
        let overlap = scroll.convert(frame, from: screen.coordinateSpace).intersection(scroll.bounds)
        scroll.contentInset.bottom = overlap.isNull ? 0 : overlap.height
        if entry.isFirstResponder { scroll.scrollRectToVisible(entry.convert(entry.bounds, to: scroll).insetBy(dx: 0, dy: -10), animated: false) }
    }
    @objc private func endEntry() { entry.resignFirstResponder() }
    @objc private func lifecycleChanged(_ note: Notification) { dismissPanel() }
    private func refreshCard() {
        let present = sink.cardRequested
        entry.isEnabled = !present
        entry.placeholder = present ? "Held in memory" : "16 hex digits"
        cardAction.setTitle(present ? "Eject" : "Insert", for: .normal)
        cardNote.textColor = secondary
        cardNote.text = present ? "Physical reader unavailable. Eject or restart to clear the session card." :
            "Physical reader unavailable. Use an authorized test ID for this session only."
    }
    @objc private func changeCard() {
        guard !dismissed, sink.active else { dismissPanel(); return }
        let accepted = sink.cardRequested ? sink.ejectCard() : sink.insertCard(entry.text ?? "")
        entry.text = nil
        endEntry()
        refreshCard()
        if !accepted {
            cardNote.text = "Physical reader unavailable. Enter 16 hex digits with at least one nonzero digit."
            cardNote.textColor = amber
        }
    }
    private var inputTimer: Timer?
    private func finishDismissal(remove: Bool) {
        guard !dismissed else { return }
        dismissed = true
        notifications.removeObserver(self)
        inputTimer?.invalidate()
        inputTimer = nil
        showLamps(Data())
        for button in keys { button.retire() }
        sink.releaseAll()
        endEntry()
        entry.text = nil
        // An ancestor can leave the window and later bring this subtree back.
        isHidden = true
        if remove { removeFromSuperview() }
        let callback = onDismiss
        onDismiss = nil
        callback?()
    }
    @objc func dismissPanel() { finishDismissal(remove: true) }
    override func willMove(toSuperview newSuperview: UIView?) {
        if newSuperview == nil && superview != nil { finishDismissal(remove: false) }
        super.willMove(toSuperview: newSuperview)
    }
    override func willMove(toWindow newWindow: UIWindow?) {
        if window != nil && newWindow !== window { finishDismissal(remove: false) }
        super.willMove(toWindow: newWindow)
    }
    override func accessibilityPerformEscape() -> Bool { dismissPanel(); return true }
}
