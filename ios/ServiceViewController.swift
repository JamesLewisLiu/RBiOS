import UIKit

// Service discovery is opt-in. No original file is modified by the URL editor.
final class ServiceViewController: UIViewController, UITextFieldDelegate {
    // Use the actual event-worker boundary, not HTTP status alone. Error
    // 2003 can also follow a failed tracker exchange on other clients.
    static func startupSummary(_ report: [String: Any]) -> String {
        guard let summary = report["discoverySummary"] as? String, !summary.isEmpty else { return "" }
        var lines = ["Discovery · " + summary]
        if report["gameInterfaceChecked"] as? Bool == true {
            let available = report["gameNetworkReturned"] as? Bool == true
            lines.append(available ? "Local IPv4 · available" : "Local IPv4 · unavailable")
        }
        let code = (report["serviceBootCode"] as? NSNumber)?.intValue ?? 0
        let label = code > 0 ? "EA3 \(code)" : "EA3"
        let unavailable = report["trackerSubmissionUnavailable"] as? Bool
        let tracker = report["trackerSummary"] as? String
        if unavailable == true {
            let reason = tracker ?? "Cabinet registration unavailable."
            lines.append(label + " · " + reason + " No pcbtracker request was sent.")
        } else if unavailable == false, let result = tracker, !result.isEmpty {
            lines.append(label + " · " + result)
        } else if code > 0 {
            lines.append("EA3 · status \(code)")
        }
        return lines.joined(separator: "\n")
    }

    private let store: ServiceEndpoint
    var restart: (() -> Void)?
    // The IDs are ordered PCB, hardware, software, cabinet account. Save never calls this.
    var startCabinetSession: ((URL, [String]) -> Void)? {
        didSet { if isViewLoaded { updateCabinetButton() } }
    }
    var lastDiscovery = "" {
        didSet {
            if isViewLoaded && !field.isEditing && !lastDiscovery.isEmpty &&
                field.text == (store.url?.absoluteString ?? ServiceEndpoint.suggested) {
                detail.text = lastDiscovery
            }
        }
    }
    private let field = UITextField()
    private let detail = UILabel()
    private let action = UIButton(type: .system)
    private let secondary = UIButton(type: .system)
    private let cabinet = UIButton(type: .system)
    private var settingsObserver: NSObjectProtocol?

    init(store: ServiceEndpoint = ServiceEndpoint()) {
        self.store = store
        super.init(nibName: nil, bundle: nil)
        modalPresentationStyle = .popover
        preferredContentSize = CGSize(width: 416, height: 416)
    }
    required init?(coder: NSCoder) { fatalError("Programmatic service panel") }
    deinit {
        if let observer = settingsObserver { NotificationCenter.default.removeObserver(observer) }
    }

    override func viewDidLoad() {
        super.viewDidLoad()
        view.backgroundColor = .systemBackground
        let close = UIButton(type: .system)
        close.setTitle("Close", for: .normal)
        close.addTarget(self, action: #selector(closePanel), for: .touchUpInside)
        close.heightAnchor.constraint(equalToConstant: 44).isActive = true
        let heading = UILabel()
        heading.text = "Service URL"
        heading.font = .systemFont(ofSize: 20, weight: .semibold)
        heading.adjustsFontSizeToFitWidth = true
        heading.minimumScaleFactor = 0.75
        heading.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
        heading.accessibilityTraits = .header
        heading.accessibilityIdentifier = "service.heading"
        field.borderStyle = .roundedRect
        field.autocapitalizationType = .none
        field.autocorrectionType = .no
        field.keyboardType = .URL
        field.returnKeyType = .done
        field.spellCheckingType = .no
        field.smartQuotesType = .no
        field.smartDashesType = .no
        field.clearButtonMode = .whileEditing
        field.delegate = self
        field.accessibilityLabel = "Service URL"
        field.accessibilityIdentifier = "service.url"
        field.placeholder = ServiceEndpoint.suggested
        field.heightAnchor.constraint(equalToConstant: 44).isActive = true
        field.addTarget(self, action: #selector(validateAddress), for: .editingChanged)
        detail.numberOfLines = 0
        detail.font = .systemFont(ofSize: 15)
        detail.accessibilityIdentifier = "service.result"
        action.titleLabel?.font = .systemFont(ofSize: 17, weight: .semibold)
        action.backgroundColor = .systemBlue
        action.setTitleColor(.white, for: .normal)
        action.setTitleColor(.white.withAlphaComponent(0.55), for: .disabled)
        action.layer.cornerRadius = 10
        action.heightAnchor.constraint(equalToConstant: 46).isActive = true
        action.accessibilityIdentifier = "service.action"
        action.addTarget(self, action: #selector(saveAddress), for: .touchUpInside)
        secondary.addTarget(self, action: #selector(clearAddress), for: .touchUpInside)
        secondary.accessibilityIdentifier = "service.secondary"
        cabinet.setTitle("Cabinet test session…", for: .normal)
        cabinet.accessibilityIdentifier = "service.cabinet"
        cabinet.accessibilityHint = "Review the saved server and enter test cabinet IDs."
        cabinet.addTarget(self, action: #selector(reviewCabinetSession), for: .touchUpInside)
        for button in [secondary, cabinet] {
            let height = button.heightAnchor.constraint(equalToConstant: 44)
            height.priority = .defaultHigh
            height.isActive = true
        }

        let header = UIStackView(arrangedSubviews: [heading, close])
        header.spacing = 12
        let stack = UIStackView(arrangedSubviews: [header, field, detail, UIView(), action, cabinet, secondary])
        stack.axis = .vertical
        stack.spacing = 8
        stack.translatesAutoresizingMaskIntoConstraints = false
        view.addSubview(stack)
        let safe = view.safeAreaLayoutGuide
        NSLayoutConstraint.activate([
            stack.topAnchor.constraint(equalTo: safe.topAnchor, constant: 14),
            stack.leadingAnchor.constraint(equalTo: safe.leadingAnchor, constant: 20),
            stack.trailingAnchor.constraint(equalTo: safe.trailingAnchor, constant: -20),
            stack.bottomAnchor.constraint(equalTo: safe.bottomAnchor, constant: -12)
        ])
        field.text = store.url?.absoluteString ?? ServiceEndpoint.suggested
        action.setTitle(restart == nil ? "Save" : "Save and restart", for: .normal)
        secondary.isHidden = store.url == nil
        secondary.setTitle(restart == nil ? "Clear saved URL" : "Clear and restart offline", for: .normal)
        validateAddress()
        if !lastDiscovery.isEmpty {
            detail.text = lastDiscovery
        }
        settingsObserver = NotificationCenter.default.addObserver(
            forName: UserDefaults.didChangeNotification, object: nil, queue: .main
        ) { [weak self] _ in
            self?.updateCabinetButton()
        }
    }

    override func viewWillAppear(_ animated: Bool) {
        super.viewWillAppear(animated)
        updateCabinetButton()
    }

    private var cabinetDestination: URL? {
        guard startCabinetSession != nil, let url = store.discoveryURL,
              let text = field.text, text.utf8.elementsEqual(url.absoluteString.utf8) else { return nil }
        return url
    }

    private func updateCabinetButton() {
        let hidden = cabinetDestination == nil
        if cabinet.isHidden != hidden { cabinet.isHidden = hidden }
        let height: CGFloat = hidden ? 416 : 468
        if preferredContentSize.height != height { preferredContentSize.height = height }
        if hidden, let review = presentedViewController as? CabinetSessionViewController, !review.isBeingDismissed {
            review.dismiss(animated: false)
        }
    }

    @objc private func reviewCabinetSession() {
        updateCabinetButton()
        guard let url = cabinetDestination, presentedViewController == nil else { return }
        field.resignFirstResponder()
        let review = CabinetSessionViewController(destination: url) { [weak self] ids in
            guard let self = self, let presenter = self.presentingViewController else { return }
            // Dismiss both the review sheet and the URL popover before handing off.
            presenter.dismiss(animated: false) {
                guard UIApplication.shared.applicationState == .active,
                      let current = self.cabinetDestination,
                      current.absoluteString.utf8.elementsEqual(url.absoluteString.utf8) else { return }
                self.startCabinetSession?(url, ids)
            }
        }
        present(review, animated: true)
    }

    @objc private func validateAddress() {
        updateCabinetButton()
        let valid = ServiceEndpoint.parse(field.text ?? "") != nil
        action.isEnabled = valid
        action.backgroundColor = valid ? .systemBlue : .systemGray
        detail.textColor = valid ? .secondaryLabel : .systemRed
        detail.text = valid
            ? "Startup sends services.get to this URL without a card or login. Include the service path if your server requires one."
            : "Enter a valid host and port or HTTP or HTTPS URL without credentials, query or fragment."
    }

    func textFieldShouldReturn(_ textField: UITextField) -> Bool {
        if textField === field && action.isEnabled { saveAddress() }
        return false
    }

    @objc private func saveAddress() {
        guard let value = field.text, ServiceEndpoint.parse(value) != nil, store.useForDiscovery(value) else {
            validateAddress()
            return
        }
        applyChange()
    }

    @objc private func clearAddress() {
        store.useForDiscovery("")
        applyChange()
    }

    private func applyChange() {
        field.resignFirstResponder()
        dismiss(animated: true, completion: restart)
    }

    @objc private func closePanel() {
        field.resignFirstResponder()
        dismiss(animated: true)
    }
}
