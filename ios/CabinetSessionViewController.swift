import UIKit

private final class CabinetIDField: UITextField {
    let name: String

    init(_ name: String, key: String) {
        self.name = name
        super.init(frame: .zero)
        accessibilityIdentifier = "session." + key
        accessibilityLabel = name
        borderStyle = .roundedRect
        font = .preferredFont(forTextStyle: .body)
        adjustsFontForContentSizeCategory = true
        heightAnchor.constraint(greaterThanOrEqualToConstant: 44).isActive = true
        isSecureTextEntry = true
        textContentType = nil
        keyboardType = .asciiCapable
        autocapitalizationType = .none
        autocorrectionType = .no
        spellCheckingType = .no
        smartDashesType = .no
        smartQuotesType = .no
        inputAssistantItem.leadingBarButtonGroups = []
        inputAssistantItem.trailingBarButtonGroups = []
        returnKeyType = .done
        for interaction in interactions where interaction is UIDragInteraction || interaction is UIDropInteraction {
            removeInteraction(interaction)
        }
    }
    required init?(coder: NSCoder) { fatalError("Programmatic cabinet ID field") }

    // Keep the edit history and clipboard out of this session.
    override var undoManager: UndoManager? { nil }

    override func canPerformAction(_ action: Selector, withSender sender: Any?) -> Bool {
        false
    }
}

final class CabinetSessionViewController: UIViewController, UITextFieldDelegate {
    private let destination: URL
    private let notifications: NotificationCenter
    private var onConfirm: (([String]) -> Void)?
    private let scroll = UIScrollView()
    private let fields = [
        CabinetIDField("PCB ID", key: "pcb"),
        CabinetIDField("Hardware ID", key: "hardware"),
        CabinetIDField("Software ID", key: "software"),
        CabinetIDField("Cabinet account ID", key: "account")
    ]
    private let consent = UISwitch()
    private let send = UIButton(type: .system)
    private let errorLabel = UILabel()

    init(destination: URL, notifications: NotificationCenter = .default, onConfirm: @escaping ([String]) -> Void) {
        self.destination = destination
        self.notifications = notifications
        self.onConfirm = onConfirm
        super.init(nibName: nil, bundle: nil)
        modalPresentationStyle = .formSheet
        preferredContentSize = CGSize(width: 540, height: 760)
    }
    required init?(coder: NSCoder) { fatalError("Programmatic cabinet session sheet") }

    static func validIdentifier(_ text: String, pcb: Bool) -> Bool {
        let count = text.utf8.count
        guard (1...47).contains(count), !pcb || count.isMultiple(of: 2) else { return false }
        return text.unicodeScalars.allSatisfy { scalar in
            switch scalar {
            case "0"..."9", "A"..."F": return true
            case "G"..."Z", "a"..."z", ".", "_", "-": return !pcb
            default: return false
            }
        }
    }

    override func viewDidLoad() {
        super.viewDidLoad()
        view.backgroundColor = .systemBackground
        view.accessibilityViewIsModal = true
        let title = label("Cabinet test session", .title2)
        title.accessibilityTraits.insert(.header)
        let cancel = UIButton(type: .system)
        cancel.setTitle("Cancel", for: .normal)
        cancel.titleLabel?.font = .preferredFont(forTextStyle: .body)
        cancel.titleLabel?.adjustsFontForContentSizeCategory = true
        cancel.accessibilityIdentifier = "session.cancel"
        cancel.addTarget(self, action: #selector(cancelSession), for: .touchUpInside)
        cancel.heightAnchor.constraint(greaterThanOrEqualToConstant: 44).isActive = true
        cancel.setContentCompressionResistancePriority(.required, for: .horizontal)
        let header = UIStackView(arrangedSubviews: [title, cancel])
        header.alignment = .center
        header.spacing = 12
        header.translatesAutoresizingMaskIntoConstraints = false
        view.addSubview(header)

        scroll.keyboardDismissMode = .interactive
        scroll.translatesAutoresizingMaskIntoConstraints = false
        view.addSubview(scroll)
        let stack = UIStackView()
        stack.axis = .vertical
        stack.spacing = 12
        stack.translatesAutoresizingMaskIntoConstraints = false
        scroll.addSubview(stack)
        let safe = view.safeAreaLayoutGuide
        let content = scroll.contentLayoutGuide
        NSLayoutConstraint.activate([
            header.topAnchor.constraint(equalTo: safe.topAnchor, constant: 12),
            header.leadingAnchor.constraint(equalTo: safe.leadingAnchor, constant: 20),
            header.trailingAnchor.constraint(equalTo: safe.trailingAnchor, constant: -20),
            scroll.topAnchor.constraint(equalTo: header.bottomAnchor, constant: 8),
            scroll.leadingAnchor.constraint(equalTo: safe.leadingAnchor),
            scroll.trailingAnchor.constraint(equalTo: safe.trailingAnchor),
            scroll.bottomAnchor.constraint(equalTo: safe.bottomAnchor),
            stack.topAnchor.constraint(equalTo: content.topAnchor, constant: 8),
            stack.leadingAnchor.constraint(equalTo: content.leadingAnchor, constant: 20),
            stack.trailingAnchor.constraint(equalTo: content.trailingAnchor, constant: -20),
            stack.bottomAnchor.constraint(equalTo: content.bottomAnchor, constant: -24),
            stack.widthAnchor.constraint(equalTo: scroll.frameLayoutGuide.widthAnchor, constant: -40)
        ])

        let heading = label("Destination", .headline)
        heading.accessibilityTraits.insert(.header)
        stack.addArrangedSubview(heading)
        stack.setCustomSpacing(4, after: heading)
        let address = label(destination.absoluteString)
        address.lineBreakMode = .byCharWrapping
        address.accessibilityIdentifier = "session.destination"
        stack.addArrangedSubview(address)
        if destination.scheme?.lowercased() == "http" {
            let warning = label("Warning · Plain HTTP is unencrypted. Anyone monitoring the connection can read all four IDs.", .headline)
            warning.textColor = .systemRed
            warning.accessibilityIdentifier = "session.httpWarning"
            stack.addArrangedSubview(warning)
        }
        stack.addArrangedSubview(label(
            "Starting this session sends all four test cabinet IDs to this server for pcbtracker.alive. " +
            "It also sends the software model, request tag and applicable cabinet flags. " +
            "It allows read-only retrieval of EA3 messages and automatic retries to this server."))
        stack.addArrangedSubview(label(
            "The app keeps session data and permissions only until you stop or retry. No player login or scores. " +
            "Leaving the app clears this form."))
        addFields(to: stack)
        addConfirmation(to: stack)
        validateForm()

        for name in [UIApplication.willResignActiveNotification, UIApplication.didEnterBackgroundNotification,
                     UIScene.willDeactivateNotification, UIScene.didEnterBackgroundNotification] {
            notifications.addObserver(self, selector: #selector(clearForm), name: name, object: nil)
        }
        notifications.addObserver(self, selector: #selector(keyboardChanged(_:)),
                                  name: UIResponder.keyboardWillChangeFrameNotification, object: nil)
    }

    private func label(_ text: String, _ style: UIFont.TextStyle = .body) -> UILabel {
        let label = UILabel()
        label.text = text
        label.font = .preferredFont(forTextStyle: style)
        label.adjustsFontForContentSizeCategory = true
        label.numberOfLines = 0
        return label
    }

    private func addFields(to stack: UIStackView) {
        let pcbRule = "PCB ID requires an even number of uppercase hexadecimal digits (0–9, A–F)."
        let idRule = "Use 1–47 ASCII characters per ID (one byte each). Only letters, digits, periods, underscores and hyphens are allowed."
        stack.addArrangedSubview(label(idRule + " " + pcbRule, .subheadline))
        for (index, field) in fields.enumerated() {
            let caption = label(field.name, .headline)
            caption.isAccessibilityElement = false
            stack.addArrangedSubview(caption)
            stack.setCustomSpacing(4, after: caption)
            field.accessibilityHint = index == 0 ? pcbRule : idRule
            field.delegate = self
            field.addTarget(self, action: #selector(validateForm), for: .editingChanged)
            stack.addArrangedSubview(field)
        }
        errorLabel.numberOfLines = 0
        errorLabel.font = .preferredFont(forTextStyle: .subheadline)
        errorLabel.adjustsFontForContentSizeCategory = true
        errorLabel.textColor = .systemRed
        errorLabel.accessibilityIdentifier = "session.error"
        stack.addArrangedSubview(errorLabel)
    }

    private func addConfirmation(to stack: UIStackView) {
        let permission = "I’m authorized to send these test cabinet IDs to this server."
        let caption = label(permission)
        caption.isAccessibilityElement = false
        consent.accessibilityLabel = permission
        consent.accessibilityIdentifier = "session.consent"
        consent.addTarget(self, action: #selector(updateSendButton), for: .valueChanged)
        let row = UIStackView(arrangedSubviews: [caption, consent])
        row.spacing = 16
        row.alignment = .center
        stack.addArrangedSubview(row)
        send.setTitle("Send IDs and start session", for: .normal)
        send.setTitleColor(.white, for: .normal)
        send.titleLabel?.font = .preferredFont(forTextStyle: .headline)
        send.titleLabel?.adjustsFontForContentSizeCategory = true
        send.titleLabel?.numberOfLines = 0
        send.titleLabel?.textAlignment = .center
        send.layer.cornerRadius = 10
        send.heightAnchor.constraint(greaterThanOrEqualToConstant: 48).isActive = true
        send.accessibilityIdentifier = "session.send"
        send.addTarget(self, action: #selector(confirmSession), for: .touchUpInside)
        stack.addArrangedSubview(send)
    }

    private var validForm: Bool {
        fields.enumerated().allSatisfy { index, field in
            Self.validIdentifier(field.text ?? "", pcb: index == 0)
        }
    }

    @objc private func validateForm() {
        consent.isOn = false
        consent.isEnabled = validForm
        errorLabel.text = nil
        for (index, field) in fields.enumerated() {
            guard let text = field.text, !text.isEmpty, !Self.validIdentifier(text, pcb: index == 0) else { continue }
            errorLabel.text = index == 0
                ? "PCB ID needs 2–46 uppercase hexadecimal digits in pairs."
                : "\(field.name) needs 1–47 ASCII letters, digits, periods, underscores or hyphens."
            break
        }
        errorLabel.isHidden = errorLabel.text == nil
        updateSendButton()
    }

    @objc private func updateSendButton() {
        send.isEnabled = consent.isOn && validForm && onConfirm != nil
        send.backgroundColor = send.isEnabled ? .systemBlue : .systemGray
    }

    func textFieldShouldReturn(_ textField: UITextField) -> Bool {
        textField.resignFirstResponder()
        return false
    }

    @objc private func keyboardChanged(_ note: Notification) {
        guard let frame = note.userInfo?[UIResponder.keyboardFrameEndUserInfoKey] as? CGRect,
              let screen = view.window?.screen else { return }
        let overlap = scroll.convert(frame, from: screen.coordinateSpace).intersection(scroll.bounds)
        scroll.contentInset.bottom = overlap.isNull ? 0 : overlap.height
        scroll.verticalScrollIndicatorInsets.bottom = scroll.contentInset.bottom
        if let field = fields.first(where: { $0.isFirstResponder }) {
            scroll.scrollRectToVisible(field.convert(field.bounds, to: scroll).insetBy(dx: 0, dy: -12), animated: false)
        }
    }

    override func viewWillDisappear(_ animated: Bool) {
        super.viewWillDisappear(animated)
        clearForm()
    }

    @objc private func clearForm() {
        view.endEditing(true)
        for field in fields { field.text = nil }
        validateForm()
    }

    override func accessibilityPerformEscape() -> Bool {
        cancelSession()
        return true
    }

    @objc private func cancelSession() {
        onConfirm = nil
        clearForm()
        dismiss(animated: true)
    }

    @objc private func confirmSession() {
        guard send.isEnabled, consent.isOn, validForm, let confirm = onConfirm, !isBeingDismissed,
              view.window != nil, UIApplication.shared.applicationState == .active else { return }
        if let scene = view.window?.windowScene, scene.activationState != .foregroundActive { return }
        onConfirm = nil
        let ids = fields.map { $0.text ?? "" }
        clearForm()
        confirm(ids)
    }
}
